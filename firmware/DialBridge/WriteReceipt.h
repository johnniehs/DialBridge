#pragma once

// 仅用于单个蓝牙工作任务。回调可能晚于超时或断线，所以不能持有调用栈上的地址。
namespace receipt {
struct Ack {
  // 每次写入的唯一票号，用于排除超时后才返回的旧应答。
  uintptr_t ticket;
  // 协议栈分配的连接句柄，断开后可能被另一条连接复用。
  uint16_t connection;
  // 记录回调返回的协议栈状态，不代表车机已经执行操作。
  int status;
};

// 两个固定槽位，允许一条迟到应答和当前应答同时到达。队列随固件常驻。
// 队列自身的管理信息，与下面实际存放应答的空间分开。
static StaticQueue_t queueControl;
// 按应答结构的对齐要求预留两个槽位，避免从堆上反复申请。
alignas(Ack) static uint8_t storage[2 * sizeof(Ack)];
// 首次写入时创建的队列句柄，由发送任务与应答回调共享。
static QueueHandle_t queue;
// 编号只由发送任务推进，重连后也不归零，防止复用连接句柄时接收旧应答。
static uintptr_t sequence;
// 与协议正文的空闲期限一致，避免协议栈默认等待约三十秒。
constexpr uint32_t timeoutMs = 2500;

// 在首次提交前初始化。回调只投递状态，不持有特征、连接对象或任务指针。
static int received(uint16_t connection, const ble_gatt_error *error, ble_gatt_attr *, void *arg) {
  const Ack ack{reinterpret_cast<uintptr_t>(arg), connection, error ? int(error->status) : BLE_HS_EUNKNOWN};
  // 队列满时不能覆盖其他应答。没有匹配结果时发送端会超时并重连。
  xQueueSend(queue, &ack, 0);
  return 0;
}

// 一次只提交一行。提交成功仅表示协议栈已接收，仍须确认写入和后续协议响应。
static int write(uint16_t connection, uint16_t handle, uint16_t mtu, bool response,
                 const char *bytes, size_t length, bool &submitted) {
  submitted = false;
  if (mtu < 23 || !length || length > 512) return BLE_HS_EINVAL;
  if (!queue) queue = xQueueCreateStatic(2, sizeof(Ack), storage, &queueControl);
  if (!queue) return BLE_HS_ENOMEM;
  // 清除前一次遗留的应答，重置后仍可能有迟到回调，因此还要核对票号。
  xQueueReset(queue);
  // 零对应空指针，计数器回绕后跳过零，避免与未设置的回调参数混淆。
  if (++sequence == 0) ++sequence;
  void *arg = reinterpret_cast<void *>(sequence);
  const uint32_t start = millis();
  int rc;
  // 普通写入需要留出三个字节给操作码和句柄，剩余空间不足时改用长写。
  if (length > size_t(mtu - 3)) {
    // 长写的缓冲区所有权交给协议栈，失败也不能截短后再次提交。
    auto *payload = ble_hs_mbuf_from_flat(bytes, length);
    if (!payload) return BLE_HS_ENOMEM;
    rc = ble_gattc_write_long(connection, handle, 0, payload, received, arg);
  } else if (response) {
    rc = ble_gattc_write_flat(connection, handle, bytes, length, received, arg);
  } else {
    // 无应答写入只能确认已经提交，实际结果仍需由后续接口响应确认。
    rc = ble_gattc_write_no_rsp_flat(connection, handle, bytes, length);
    submitted = rc == 0;
    return rc;
  }
  if (rc) return rc;
  submitted = true;
  for (;;) {
    // 每轮从同一个起点计算剩余时间，旧应答不会延长等待期限。
    const uint32_t elapsed = millis() - start;
    if (elapsed >= timeoutMs) return BLE_HS_ETIMEOUT;
    Ack ack{};
    if (xQueueReceive(queue, &ack, pdMS_TO_TICKS(timeoutMs - elapsed)) != pdTRUE)
      return BLE_HS_ETIMEOUT;
    // 连接句柄和票号都匹配才接收，超时后不自动重发。
    if (ack.ticket != sequence || ack.connection != connection) continue;
    return ack.status == BLE_HS_EDONE ? 0 : ack.status;
  }
}
}
