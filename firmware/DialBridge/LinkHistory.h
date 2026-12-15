#pragma once
#include <Preferences.h>

namespace linkHistory {
// 只保存最近三次异常断开。无地址、请求参数或车辆数据，重启后仍可用串口查询。
struct Event {
  // uptime 是本次开机后的毫秒数，connection 标识连接轮次，drops 是本轮丢包数，elapsed 是失败请求耗时。
  uint32_t uptime, connection, drops, elapsed;
  // reason 是断开原因，writeCode 是蓝牙写入结果，http 是接口状态码，三者属于不同阶段。
  int32_t reason, writeCode, http;
  // 分别记录最后执行的操作和失败原因，固定长度避免断线时临时申请内存。
  char stage[16], failure[16];
};
struct History {
  // 累计保存次数，用来确定下一个写入位置，不等于数组中现存的记录数。
  uint32_t count;
  // 循环使用三个位置，第四次保存时覆盖最旧的一条。
  Event events[3];
};
// 下列状态只由通信任务修改。界面查询只读取已落盘的完整副本。
// 正在跟踪的连接现场，连接编号为零表示无需记录。
static Event active{};
// 上次尝试写入闪存的毫秒数，即使写入失败也要限制重试频率。
static uint32_t lastSave;
// 区分尚未写入与上次写入时刻恰好为零，首次异常允许立即保存。
static bool saved;

// 新会话不继承上次错误，主动关闭时将编号清零以忽略随后到达的回调。
static void begin(uint32_t connection) {
  active = {};
  active.connection = connection;
  strcpy(active.stage, "link");
}

// 只读取完整且版本匹配的记录，空记录表示尚未捕获异常。
static History read(Preferences &store) {
  History history{};
  // 先核对整个结构的长度，再一次性读取，旧格式和短读都按无历史处理。
  if (store.getBytesLength("events1") == sizeof(history) &&
      store.getBytes("events1", &history, sizeof(history)) != sizeof(history))
    return {};
  return history;
}

// 在通信任务确认断开之后写入，避开蓝牙回调。频繁重连时每分钟至多写一次。
static void finish(int reason, uint32_t drops) {
  if (!active.connection) return;
  const uint32_t now = millis();
  // 无符号减法允许毫秒计数器回绕，避免长时间运行后限频失效。
  if (!saved || uint32_t(now - lastSave) >= 60000) {
    lastSave = now;
    saved = true;
    active.uptime = now;
    active.reason = reason;
    active.drops = drops;
    Preferences store;
    bool ok = store.begin("ble-history", false);
    if (ok) {
      History history = read(store);
      history.events[history.count++ % 3] = active;
      ok = store.putBytes("events1", &history, sizeof(history)) == sizeof(history);
      store.end();
    }
    if (!ok) Serial.println("BLE history save failed");
  }
  begin(0);
}

// 按时间倒序输出，历史记录不计入本轮压测的实时错误。
static void report() {
  Preferences store;
  if (!store.begin("ble-history", true)) return;
  const History history = read(store);
  store.end();
  for (uint32_t i = 0; i < 3 && i < history.count; ++i) {
    // 累计次数指向下一次写入位置，所以先减一，再按倒序查找。
    const Event &e = history.events[(history.count - 1 - i) % 3];
    Serial.printf("BLE history n=%u uptime=%u link=%u rc=%d stage=%.15s http=%d failure=%.15s write=%d ms=%u drops=%u\n",
                  history.count - i, e.uptime, e.connection, e.reason, e.stage, e.http,
                  e.failure, e.writeCode, e.elapsed, e.drops);
  }
}
}
