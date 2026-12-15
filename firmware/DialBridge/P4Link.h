// 负责屏板与车机之间的蓝牙连接、接口请求和遥测发布。
// 通知回调只复制数据；后台任务再组包、解析并处理控制请求。
// 本地排队、接口接受、实际状态读回是三个不同阶段，不能混为成功。
// 读数缺失或过期时保留未知状态，不能用零值伪装正常数据。
#pragma once
#include <atomic>
#include <BLEDevice.h>
#include <freertos/idf_additions.h>
#ifndef P4_BLE_CONNECT_TIMEOUT_FIXED
#error "Use the project-local P4BLE library via build-arduino.ps1 (NimBLE timeout fix required)."
#endif
#include <Preferences.h>
#include <cJSON.h>
#include "TrustedPeers.h"
#include "TripStats.h"
#include "VehicleEnergy.h"
#include "VehicleSignals.h"
#include "ExtendedRetry.h"
#include "DiagnosticBoundary.h"
#include "RequestMetrics.h"
#include "LinkHistory.h"
namespace linkp4 {
// 热点启动和蓝牙遥测共用无线电。用静态互斥量隔开热点初始化和整次只读请求。
// 不能持有自旋锁等待无线驱动，也不能把控制命令延后到另一个会话执行。
class RadioWindow {
  // 所有请求共用同一个互斥量。静态存储只初始化一次，不随连接反复创建。
  static SemaphoreHandle_t mutex() {
    static StaticSemaphore_t storage;
    static SemaphoreHandle_t handle = xSemaphoreCreateMutexStatic(&storage);
    return handle;
  }
  // 记录当前对象是否拿到锁，防止等待超时后释放别人的锁。
  bool held;
public:
  // 只读请求和热点启动需要互斥。传入等待上限，避免无线电忙时一直阻塞。
  explicit RadioWindow(uint32_t waitMs, bool needed = true)
      : held(needed && xSemaphoreTake(mutex(), pdMS_TO_TICKS(waitMs)) == pdTRUE) {}
  // 离开作用域自动归还锁，提前返回也走同一条释放路径。
  ~RadioWindow() { if (held) xSemaphoreGive(mutex()); }
  // 禁止复制，避免两个对象同时负责释放同一把锁。
  RadioWindow(const RadioWindow &) = delete;
  RadioWindow &operator=(const RadioWindow &) = delete;
  // 调用者在启动热点或发送读请求之前检查是否拿到锁。
  bool acquired() const { return held; }
};
// serviceId：P4 BLE 服务 UUID，用于扫描过滤。
// 必须与对端协议一致。
const char *serviceId = "5043414e-0001-4e00-8000-00805f9b34fb";
// client：BLE 工作任务独占的客户端。
// 关闭蓝牙后保留对象以避免反复分配。
BLEClient *client;
// 仅通信任务访问。链路协商是异步过程，订阅结束后稍等再读实际参数。
static uint32_t radioStart;
static bool radioPending;

// 每次连接只采样一次，避免在高频通知回调中查询控制器。
static void reportRadio() {
  if (!radioPending || uint32_t(millis() - radioStart) < 1200) return;
  radioPending = false;
  const uint16_t handle = client->getConnId();
  ble_gap_conn_desc link{};
  uint8_t tx = 0, rx = 0;
  if (ble_gap_conn_find(handle, &link) == 0 && ble_gap_read_le_phy(handle, &tx, &rx) == 0)
    Serial.printf("P4 radio interval=%u tx=%u rx=%u\n", unsigned(link.conn_itvl), unsigned(tx), unsigned(rx));
}
// command：当前连接的命令写入特征，借用客户端服务对象。
// 重连必须重新取得。
BLERemoteCharacteristic *command;
struct Packet {
  uint16_t size;
  char data[481];
};
// inbox：BLE 通知输入队列，回调写入、工作任务读取，容量在 begin 中固定。
QueueHandle_t inbox;
// peer：本轮选定的 P4 MAC 地址。
// 重置时清空以允许重新发现。
String peer;
// sequence：递增的 API 请求编号，用于匹配响应，不能当作车辆数据。
unsigned sequence;
// droppedPackets：通知过大或队列满造成的累计丢包数。
// 跨任务使用原子变量。
static std::atomic<unsigned> droppedPackets{0};
// synchronizedDrops：建立新订阅时的丢包基线，用于检测当前响应流是否缺包。
static unsigned synchronizedDrops = 0;
// enabled：UI 请求的蓝牙开关。
// resetPeer：工作任务需重置连接的一次性标志。
static std::atomic<bool> enabled(false), resetPeer(false);
// transportFailed：当前响应流已不可信。
// 普通请求需断连重建后才能继续。
static bool transportFailed = false;
// 只由蓝牙任务读写。每个请求开始时清零，不能跨请求复用上一次的结束标志。
static bool statsProbeNeeded = false;
// 仅用于记录截断时是否仍收到结束标记，绝不单独据此判定恢复。
static bool statsEndSeen = false;
// capabilityProbe：串口请求一次只读能力探测，由工作任务消费并清除。
static std::atomic<bool> capabilityProbe{false};
// optionsVisible：扩展选项页是否可见。
// UI 写入，工作任务决定是否读取大响应。
static std::atomic<bool> optionsVisible{false};

// 接收 BLE 通知并复制到有界队列。
// 约定：在 BLE 回调上下文运行。
// 不解析 JSON、不阻塞等待队列。
void receive(BLERemoteCharacteristic *, uint8_t *data, size_t len, bool) {
  // 通知尺寸超过固定包容量就拒收并计数，不允许 memcpy 写出数组边界。
  if (len > 480) {
    ++droppedPackets;
    return;
  }
  Packet packet;
  packet.size = len;
  memcpy(packet.data, data, len);
  packet.data[len] = 0;
  if (xQueueSend(inbox, &packet, 0) != pdTRUE)
    ++droppedPackets;
}
#include "WriteReceipt.h"
// 写入结果不确定时，即使可选接口允许跳过残包，也必须先重建连接。
static bool writeFailed;
// 向 P4 命令特征发送一行协议文本。
// 约定：只由 BLE 工作任务调用。
// 调用方保证 command 已绑定。
bool sendLine(String line) {
  const uint32_t started = millis();
  writeFailed = true;
  if (!client->isConnected() || !line.length() || !line.concat('\n')) return false;
  bool submitted = false;
  const int rc = receipt::write(client->getConnId(), command->getHandle(), client->getMTU(),
                                command->canWrite(), line.c_str(), line.length(), submitted);
  if (!rc) {
    writeFailed = false;
    return true;
  }
  // 只记录错误码与耗时，不打印请求内容。结果不确定的控制指令不能自动重发。
  linkHistory::active.writeCode = rc;
  linkHistory::active.elapsed = millis() - started;
  strcpy(linkHistory::active.failure, "write");
  Serial.printf("P4 write rc=%d submitted=%u connected=%u ms=%u at=%u\n",
                rc, unsigned(submitted),
                unsigned(client->isConnected()), unsigned(millis()-started), unsigned(started));
  return false;
}
// 发送编号 API 请求并收集完整响应。
// 约定：返回 HTTP 状态或 0。
// body 仅在完整响应时可作为成功结果。
// 普通接口沿用字符串缓冲，诊断接口使用固定容量的外部内存缓冲。
template<class ResponseBuffer>
int request(const char *path, ResponseBuffer &body, bool post = false, const String &payload = "",
            uint32_t deadlineMs = 8000, bool strictProbe = false) {
  statsProbeNeeded = false;
  if (!enabled || resetPeer || transportFailed || !client || !client->isConnected())
    return 0;
  // 大响应前给前一批通知留出发送完成的时间，只让通信任务等待，不阻塞界面。
  // 不改变接收超时和完整性判定，也不延迟普通遥测或写入操作。
  const bool largeRead = !post && (!strcmp(path, "/api/feifan/status") || !strcmp(path, "/api/system/stats"));
  if (largeRead) {
    delay(50);
    if (!enabled || resetPeer || !client->isConnected() || droppedPackets != synchronizedDrops)
      return 0;
  }
  // 响应不完整即视为当前流不可信，直到建立新订阅。
  // 等待期间蓝牙状态可能变化，获取锁后再次检查连接，防止向旧会话发送请求。
  linkp4::RadioWindow window(1500, !post);
  if (!post && (!window.acquired() || !enabled || resetPeer || !client->isConnected()))
    return 0;
  // 先把流标记为失败，只有匹配编号、长度和结束符全通过才恢复健康状态。
  // 先假定响应流不可用，只有收到可确认的完整结果才解除失败标记。
  // 中途返回时保持失败，防止下一条命令接着消费上一条残留数据。
  transportFailed = true;
  RequestResult result(path);
  linkHistory::begin(linkHistory::active.connection);
  // 每条请求使用新的编号，响应必须匹配这个编号才属于本次调用。
  // 路径相同也不能复用旧响应，因为两次请求的车辆状态可能已经变化。
  unsigned id = ++sequence;
  String prefix = String(id);
  String line = "api " + prefix + (post ? " POST " : " GET ") + path;
  if (payload.length())
    line += " " + String(payload.length());
  if (!sendLine(line))
    return 0;
  if (payload.length() && !sendLine("apib " + prefix + " " + payload))
    return 0;
  // 已发完请求。此后的提前退出属于响应处理失败，明确的退出原因在下方单独记录。
  result.failure = RequestFailure::Response;
  String header = "j " + prefix + " ";
  int code = 0, expected = -1;
  body.clear();
  unsigned start = millis();
  unsigned lastPacket = start;
  unsigned packetsSeen = 0, lastSize = 0;
  const bool statsRead = !post && !strcmp(path, "/api/system/stats");
  bool lastWasEnd = false;
  // 循环同时受开关、连接状态、丢包计数、空闲超时及总期限约束。
  // 任何一项失效都会结束等待；收到部分正文不算一次成功请求。
  while (enabled && !resetPeer && droppedPackets == synchronizedDrops && client->isConnected() &&
         millis() - lastPacket < 2500 && millis() - start < deadlineMs) {
    Packet p;
    if (!xQueueReceive(inbox, &p, pdMS_TO_TICKS(50)))
      continue;
    lastPacket = millis();
    ++packetsSeen;
    lastSize = p.size;
    lastWasEnd = false;
    // 校验请求的第一条通知必须是本次响应头，不能跳过迟到的旧通知。
    if (strictProbe && expected < 0 &&
        (p.size <= header.length() || memcmp(p.data, header.c_str(), header.length()))) return 0;
    // 收到响应头之后按声明字节数收集正文，不能把正文里的协议样式文字当作下一条头部。
    if (expected >= 0 && body.length() < (unsigned)expected) {
      // 正文里也可能含有类似结束行的文字，仍按原规则拼接并等待后续通知。
      if (statsRead && code == 200)
        lastWasEnd = p4transport::statsEnd(p.data, p.size, header.c_str(), expected - body.length());
      if (body.length() + p.size > (unsigned)expected || !body.concat(p.data, p.size))
        return 0;
    } else {
      // 控制行直接在通知缓冲区内比较，正文仍按字节拼接。每包省去临时字符串分配。
      size_t size = p.size;
      while (size && (p.data[size - 1] == '\r' || p.data[size - 1] == '\n')) --size;
      // 只有正文尚未开始时才解释错误行，正常正文可能恰好包含同样的文字。
      if (expected < 0 && size >= 4 && !memcmp(p.data, "err ", 4)) {
        result.failure = RequestFailure::Rejected;
        Serial.printf("P4 rejected %s\n", path);
        transportFailed = false;
        return 400;
      }
      // 先比较长度再检查编号，避免短包导致越界读取或减法下溢。
      const size_t prefixSize = header.length();
      const bool matches = size >= prefixSize && !memcmp(p.data, header.c_str(), prefixSize);
      if (expected >= 0) {
        // 收满正文后只允许本次结束行。错误编号、额外字节或重复响应头都不能算成功。
        if (matches && size == prefixSize + 3 && !memcmp(p.data + prefixSize, "end", 3) &&
            body.length() == unsigned(expected)) {
          result.complete = true;
          transportFailed = false;
          return code;
        }
        Serial.printf("P4 incomplete %s code=%d bytes=%u/%d drops=%u reason=unexpected-end\n",
                      path, code, unsigned(body.length()), expected, droppedPackets.load() - synchronizedDrops);
        return 0;
      }
      // 普通读取可跳过迟到的旧通知。校验请求不允许跳过任何通知。
      if (!matches) {
        if (strictProbe) return 0;
        continue;
      }
      // 长度验证通过后才预留内存，格式错误或内存不足一律不交给业务层解析。
      if (!p4transport::responseFields(p.data + prefixSize, size - prefixSize, strictProbe, code, expected) ||
          (expected && !body.reserve(expected)))
        return 0;
    }
  }
  const char *reason = !enabled                              ? "disabled"
                       : resetPeer                           ? "reset"
                       : droppedPackets != synchronizedDrops ? "drops"
                       : !client->isConnected()              ? "disconnected"
                       : millis() - start >= deadlineMs      ? "deadline"
                                                             : "idle";
  // 复用上面判定的结果，避免重复查询连接时状态已经改变。
  result.failure = !strcmp(reason, "disabled") ? RequestFailure::Disabled
                 : !strcmp(reason, "reset") ? RequestFailure::Reset
                 : !strcmp(reason, "drops") ? RequestFailure::Drops
                 : !strcmp(reason, "disconnected") ? RequestFailure::Disconnected
                 : !strcmp(reason, "deadline") ? RequestFailure::Deadline
                 : RequestFailure::Idle;
  snprintf(linkHistory::active.failure, sizeof(linkHistory::active.failure), "%s", reason);
  linkHistory::active.elapsed = millis() - start;
  Serial.printf("P4 incomplete %s code=%d bytes=%u/%d drops=%u reason=%s\n", path, code,
                unsigned(body.length()), expected, droppedPackets.load() - synchronizedDrops, reason);
  if (largeRead)
    Serial.printf("P4 partial id=%u packets=%u last=%u span=%u\n", id, packetsSeen, lastSize, lastPacket - start);
  statsEndSeen = lastWasEnd;
  statsProbeNeeded = statsRead && code == 200 && expected > 0 && body.length() > 0 &&
                     body.length() < unsigned(expected) && !strcmp(reason, "idle");
  return 0;
}
// 从原来的键读取两个名额。读取失败或内容损坏时禁止写入，避免覆盖已有授权。
static bool loadPeers(Preferences &store, trust::Peers &peers) {
  char raw[36]{};
  if (!store.isKey("control-peer"))
    return true;
  return store.getString("control-peer", raw, sizeof(raw)) && peers.decode(raw);
}

// 每次扫描只读取一次名单，避免对每条广播都访问闪存。
static trust::Peers readPeers() {
  Preferences store;
  trust::Peers peers{};
  if (store.begin("round-config", true))
    loadPeers(store, peers);
  return peers;
}

// 扫描匹配服务并建立通知订阅。
// 约定：多个未绑定设备时不猜选。
// 返回 true 表示命令和通知通道均已建立。
bool discover() {
  BLEScan *scan = BLEDevice::getScan();
  scan->setActiveScan(true);
  uint32_t stageAt = millis();
  auto results = scan->start(3, false);
  bool ready = false;
  const auto known = readPeers();
  trust::Scan candidates;
  for (unsigned i = 0; results && i < results->getCount(); i++) {
    auto dev = results->getDevice(i);
    if (!dev.isAdvertisingService(BLEUUID(serviceId)))
      continue;
    String candidate = dev.getAddress().toString();
    candidates.count(peer.equalsIgnoreCase(candidate), known.contains(candidate.c_str()));
  }
  Serial.printf("P4 phase stage=scan ms=%u ok=%d\n", uint32_t(millis() - stageAt), candidates.matches > 0);
  for (unsigned i = 0; results && i < results->getCount(); i++) {
    auto dev = results->getDevice(i);
    if (!dev.isAdvertisingService(BLEUUID(serviceId)))
      continue;
    String addr = dev.getAddress().toString();
    Serial.println("P4 service at " + addr);
    // 优先重连上一台，其次选择唯一已授权设备。冷启动看到两台已授权设备时不猜选。
    if (!candidates.select(peer.equalsIgnoreCase(addr), known.contains(addr.c_str())))
      continue;
    stageAt = millis();
    bool connected = client->connectTimeout(&dev, 5000);
    Serial.printf("P4 phase stage=connect ms=%u ok=%d\n", uint32_t(millis() - stageAt), connected);
    if (!connected)
      continue;
    stageAt = millis();
    auto service = client->getService(serviceId);
    command = service ? service->getCharacteristic("5043414e-0002-4e00-8000-00805f9b34fb") : nullptr;
    auto reply = service ? service->getCharacteristic("5043414e-0003-4e00-8000-00805f9b34fb") : nullptr;
    Serial.printf("P4 phase stage=services ms=%u ok=%d\n", uint32_t(millis() - stageAt),
                  command && reply && reply->canNotify());
    if (command && reply && reply->canNotify()) {
      // 请求每 7.5 毫秒一个连接事件，缩短两次接收机会之间的等待。
      // 若协商请求被拒绝，继续使用原来的参数，不中断可用连接。
      if (!client->updateConnParams(6, 6, 0, 400))
        client->updateConnParams(6, 12, 0, 400);
      xQueueReset(inbox);
      synchronizedDrops = droppedPackets.load();
      transportFailed = false;
      stageAt = millis();
      reply->registerForNotify(receive);
      Serial.printf("P4 phase stage=subscribe ms=%u ok=%d\n", uint32_t(millis() - stageAt),
                    client->isConnected());
      Serial.printf("P4 transport mtu=%u\n", client->getMTU());
      // 优先尝试双向 2M。兼容只支持 1M 的模块，最终以读取结果为准。
      if (client->isConnected()) {
        ble_gap_set_prefered_le_phy(client->getConnId(), BLE_GAP_LE_PHY_2M_MASK, BLE_GAP_LE_PHY_2M_MASK, 0);
        radioStart = millis();
        radioPending = true;
      }
      ready = true;
      peer = addr;
    } else
      client->disconnect();
    break;
  }
  // 扫描结果由库持有。
  // 每轮结束释放结果列表，避免连续扫描累积对象。
  scan->clearResults();
  return ready;
}
// 按区分大小写的名称读取 JSON 子字段。
// 约定：返回借用指针。
// 调用方不得单独释放，生命周期属于根节点。
cJSON *field(cJSON *obj, const char *key) {
  return cJSON_GetObjectItemCaseSensitive(obj, key);
}
struct Action {
  int index;
  bool desired;
  uint32_t at, optionId;
  // session：点击时的连接会话，蓝牙关闭重开后旧命令不得进入新连接。
  uint32_t session;
  // pageGeneration：第一页点击所属的页面代次，防止离页再返回后重放旧点击。
  uint32_t pageGeneration;
  // 从点击时显示的快照取得编号，不能在出队时补成新的连接编号。
  uint32_t connection;
};
struct Login {
  char password[160];
  // 登录只发给输入密码时正在显示的车机，重连后需要重新输入。
  uint32_t connection, session, created;
};
// updates：最新遥测单项队列。
// actions：开关命令单项队列
// logins：登录参数单项队列。
static QueueHandle_t updates, actions, logins;
// 仅蓝牙任务写入名单。界面传递当时看到的设备、替换对象和连接编号。
struct Approval {
  char address[18], replaced[18];
  uint32_t session, connection, created;
};
// 只允许一个待处理的确认，重复点击不会覆盖前一次请求。
static QueueHandle_t approvals;

// 把明确点击送给后台，返回成功仅表示入队，页面仍等待后台读回。
static bool trustAddress(const char *address) {
  const auto &t = quick::telemetry;
  if (!approvals || !t.online || t.trusted || !trust::Peers::valid(address) ||
      !trust::Peers::same(address, t.address))
    return false;
  Approval a{};
  strcpy(a.address, address);
  strcpy(a.replaced, t.replaced);
  a.session = t.session;
  a.connection = t.connection;
  a.created = millis();
  return xQueueSend(approvals, &a, 0) == pdTRUE;
}

// 断线、重新连接、超时或替换对象改变时，原来的确认不再有效。
static void processApproval(uint32_t connection) {
  Approval a{};
  if (!xQueueReceive(approvals, &a, 0) || a.connection != connection ||
      a.session != quick::bluetoothSession.load() || !enabled || resetPeer ||
      !client->isConnected() || !peer.equalsIgnoreCase(a.address) || millis() - a.created > 5000)
    return;
  Preferences store;
  trust::Peers peers{};
  if (!store.begin("round-config", false) || !loadPeers(store, peers) || !peers.add(a.address, a.replaced))
    return;
  char raw[36]{};
  peers.encode(raw);
  bool saved = store.putString("control-peer", raw) == strlen(raw);
  Serial.println(saved ? "Control peer saved" : "Control peer save failed");
}

// 本地授权与车机登录分开检查，发送控制指令前重新核验完整地址。
static bool trustedPeer() {
  return readPeers().contains(peer.c_str());
}
// 把 USB 登录参数送到单项队列。
// 约定：限制密码长度。
// 后到请求替换旧请求，不打印密码。
static void serialLogin(const String &line) {
  if (!line.startsWith("ogin ") || line.length() <= 5 || line.length() > 164 || !logins)
    return;
  Login login{};
  login.connection = quick::telemetry.connection;
  login.session = quick::telemetry.session;
  login.created = millis();
  if (!login.connection || !quick::telemetry.trusted)
    return;
  line.substring(5).toCharArray(login.password, sizeof(login.password));
  xQueueOverwrite(logins, &login);
}

// 通知工作任务启用或停止 BLE。
// 约定：关闭时要求重置对端。
// 真正断连由工作任务串行执行。
static void setEnabled(bool on) {
  if (!on)
    resetPeer = true;
  enabled = on;
}
// 把 JSON 布尔值转成三态整数。
// 约定：true/false 对应 1/0。
// 缺失或类型错误返回 -1，不能当作关闭。
static int flag(cJSON *v) {
  return cJSON_IsBool(v) ? int(cJSON_IsTrue(v)) : -1;
}
// 发布最新一份遥测快照给 UI。
// 约定：覆盖容量为 1 的队列，避免 UI 落后时积压历史读数。
static void publish(const quick::Telemetry &v) {
  xQueueOverwrite(updates, &v);
}
// 尝试把开关意图放入控制队列。
// 约定：非阻塞返回是否入队。
// 入队成功不等于 P4 已执行。
static bool toggle(int i, bool value) {
  if (!enabled || !actions)
    return false;
  Action action{i, value, millis(), quick::options::pendingId.load(), quick::bluetoothSession.load(),
                quick::firstControlGeneration.load(), quick::telemetry.connection};
  return xQueueSend(actions, &action, 0) == pdTRUE;
}
// 读取有限 JSON 数值。
// 约定：缺失、非数值或非有限数返回 NAN，供显示层保留未知状态。
static double number(cJSON *obj, const char *key) {
  auto v = field(obj, key);
  return cJSON_IsNumber(v) && std::isfinite(v->valuedouble) ? v->valuedouble : NAN;
}
// 判断一个毫秒年龄字段是否仍有效。
// 约定：limit 为允许的最大年龄。
// 负数及缺失字段都无效。
static bool fresh(cJSON *obj, const char *key, unsigned limit) {
  double age = number(obj, key);
  return age >= 0 && age <= limit;
}
// 解析快照中的挡位和辅助驾驶状态。
// 约定：需要在线 CAN 证据。
// 返回是否至少一个 CAN 通道有实时流量。
static bool readFastSignals(quick::Telemetry &t, cJSON *fast) {
  auto &v = t.vehicle;
  bool live = false;
  for (int i = 0; i < 3; i++)
    live |= t.can[i][1] == 1;
  auto g = field(field(fast, "r79"), "gearName");
  if (live && cJSON_IsString(g))
    v.gear = runtimePolicy::gear(g->valuestring);
  auto blink = field(fast, "blink");
  bool display = field(blink, "displayState") != nullptr;
  vehicleSignals::assist(number(blink, display ? "displayState" : "dasState"),
                         live && flag(field(blink, display ? "displayStateValid" : "dasStateValid")) == 1,
                         v.ap, v.noa, v.fsd);
  return live;
}
// 补充速度、扭矩、温度并更新行程统计。
// 约定：每个 JSON 根节点解析后释放。
// 无效速度不会用于积分。
static void readVehicleStats(quick::Telemetry &t, bool live, String &body, TripStats &trip,
                             vehicleSignals::TorqueActivity &torque) {
  auto &v = t.vehicle;
  double speed = NAN;
  if (request("/api/nag/stats", body) == 200) {
    auto n = cJSON_Parse(body.c_str());
    double kph = number(n, "vehicleSpeedKph");
    if (flag(field(n, "vehicleSpeedFresh")) == 1 && flag(field(n, "vehicleSpeedValid")) == 1)
      speed = vehicleSignals::speedMagnitude(kph, number(n, "vehicleSpeedRaw"));
    if (torque.recent(number(n, "rx"), millis()))
      v.torque = number(n, "torque");
    cJSON_Delete(n);
  }
  trip.update(v, speed, millis());
  if (request("/api/preheat/stats", body) == 200) {
    auto n = cJSON_Parse(body.c_str());
    if (flag(field(n, "supported")) == 1)
      t.options[quick::options::Heat] = flag(field(n, "enabled"));
    // packSeen 只表示曾收到温度，不能证明预热服务仍在更新。
    // 与当前 P4 网页一致，评估超过三秒或缺少有效年龄时，不展示缓存温度。
    // evalAgeMs 是服务评估年龄，并非温度帧年龄；仍需车端补充独立的温度时效证据。
    if (live && flag(field(n, "packSeen")) == 1 && fresh(n, "evalAgeMs", 3000)) {
      v.high = number(n, "packTempMaxC");
      v.low = number(n, "packTempMinC");
    }
    if (flag(field(n, "ptAmbientSeen")) == 1 && fresh(n, "ptAmbientAgeMs", 10000))
      v.outside = number(n, "ptAmbientC");
    cJSON_Delete(n);
  }
}
struct OptionCache {
  int monitor = -1, summon = -1, restart = -1;
  int strobe = -1, smartShift = -1;
  uint32_t sampled = 0;
};
// 读取远光爆闪或智能换挡的实际状态。
// 约定：先检查接口能力。
// 无法确认时返回 -1，而不是推测开关值。
static int readExtraOption(int index, String &body) {
  using namespace quick::options;
  const char *path = statsPath(index);
  if (!path || request(path, body) != 200)
    return -1;
  auto root = cJSON_Parse(body.c_str());
  int value = -1;
  if (flag(field(root, "ok")) == 1) {
    if (index == Strobe && flag(field(root, "highStrobeSupported")) == 1)
      value = flag(field(root, "highBeamStrobe"));
    else if (index == SmartShift && flag(field(root, "profileSupported")) == 1)
      value = flag(field(root, "executionEnabled"));
  }
  cJSON_Delete(root);
  return value;
}
// 按页面可见性和缓存周期读取扩展选项。
// 约定：大响应失败时采用退避。
// 缓存未知值不会被当成关闭。
static void readOptions(quick::Telemetry &t, OptionCache &cache, String &body,
                        p4transport::ExtendedRetry &retry) {
  if (!optionsVisible)
    return;
  uint32_t now = millis();
  if (!cache.sampled || now - cache.sampled >= 3500) {
    cache.sampled = now;
    cache.monitor = cache.summon = cache.restart = -1;
    cache.strobe = readExtraOption(quick::options::Strobe, body);
    cache.smartShift = readExtraOption(quick::options::SmartShift, body);
    if (request("/api/driver-monitoring/config", body) == 200) {
      auto root = cJSON_Parse(body.c_str());
      if (flag(field(root, "supported")) == 1)
        cache.monitor = flag(field(root, "enabled"));
      cJSON_Delete(root);
    }
    if (retry.ready(now)) {
      // 可选大 GET 响应可能超出对端突发通知容量。
      // 超时后下次读取等待自己的编号头部，跳过旧响应残包。
      // 仅这个可选大响应允许在无丢包且连接完好的条件下恢复读取。
      // 普通请求失败仍要求重连。
      const bool wasHealthy = !transportFailed;
      int code = request("/api/feifan/status", body);
      if (!code && wasHealthy && !writeFailed && enabled && !resetPeer && client->isConnected() &&
          droppedPackets == synchronizedDrops)
        transportFailed = false;
      if (code == 200) {
        auto root = cJSON_Parse(body.c_str()), sru = field(root, "sru");
        if (flag(field(sru, "supported")) == 1)
          cache.summon = flag(field(sru, "enabled"));
        cache.restart = flag(field(field(root, "eapNr"), "enabled"));
        cJSON_Delete(root);
      }
      if (code == 200)
        retry.reset();
      else
        retry.failed(millis());
    }
  }
  t.options[quick::options::Monitor] = cache.monitor;
  t.options[quick::options::Summon] = cache.summon;
  t.options[quick::options::Restart] = cache.restart;
  t.options[quick::options::Strobe] = cache.strobe;
  t.options[quick::options::SmartShift] = cache.smartShift;
}
// 校验当前上下文后执行扩展选项写入。
// 约定：返回是否发起请求，code 接收 HTTP 结果。
// 仍需独立读回确认。
static bool optionWrite(const Action &action, const quick::Telemetry &t, String &body, int &code) {
  using namespace quick::options;
  if (!optionsVisible || !isPending(action.optionId))
    return false;
  if (action.index == serviceAction) {
    if (t.vehicle.gear != 'P')
      return false;
    code = request("/api/feifan/action", body, true, "{\"id\":\"q1c\"}");
    return true;
  }
  int i = action.index - actionBase;
  if (i < 0 || i >= Count || t.options[i] != int(!action.desired) || (offOnly(i) && action.desired))
    return false;
  const char *path = nullptr;
  switch (i) {
  case Heat:
    path = action.desired ? "/api/preheat/set?enabled=1" : "/api/preheat/set?enabled=0";
    break;
  case Summon:
    //modify by hs
    //path = "/api/feifan/config?id=sru&value=0";
    path = action.desired ? "/api/feifan/config?id=sru&value=1" : "/api/feifan/config?id=sru&value=0";
    break;
  case Restart:
    //modify by hs
    //path = "/api/feifan/config?id=eapNr&value=0";
    path = action.desired ? "/api/feifan/config?id=eapNr&value=1" : "/api/feifan/config?id=eapNr&value=0";
    break;
  case Monitor:
    //modify by hs
    //path = "/api/driver-monitoring/config?enabled=0";
    path = action.desired ? "/api/driver-monitoring/config?enabled=1" : "/api/driver-monitoring/config?enabled=0";
    break;
  case Strobe:
  case SmartShift:
    path = writePath(i, action.desired);
    break;
  }
  if (!path)
    return false;
  code = request(path, body, true);
  return true;
}
#include "SeatLink.h"
#include "WebHealth.h"
// 可选统计被截断后，用新编号的只读快照重新确认协议同步。失败时沿用断开重连流程。
// 校验期间不消费控制队列，旧诊断正文已经由采样函数丢弃。
static void verifyStatsBoundary(String &body) {
  if (!statsProbeNeeded || !transportFailed || !enabled || resetPeer ||
      !client->isConnected() || droppedPackets != synchronizedDrops || uxQueueMessagesWaiting(inbox)) return;
  statsProbeNeeded = false;
  transportFailed = false;
  const bool hadEnd = statsEndSeen;
  const int status = request("/api/snapshot?groups=home-fast&slow=1", body, false, "", 2500, true);
  const char *end = nullptr;
  cJSON *root = status == 200 ? cJSON_ParseWithOpts(body.c_str(), &end, true) : nullptr;
  const bool verified = root && end == body.c_str()+body.length() && cJSON_IsObject(field(root,"fast")) &&
                        enabled && !resetPeer && client->isConnected() && droppedPackets == synchronizedDrops;
  cJSON_Delete(root);
  transportFailed = !verified;
  Serial.printf("P4 stats resync ok=%u end=%u\n", unsigned(verified), unsigned(hadEnd));
}
// 串行拥有 BLE 连接、API 请求和控制状态机。
// 约定：永久后台任务。
// 通过队列发布数据，不直接修改 LVGL 对象。
static void worker(void *) {
  using N = quick::OptionNotice;
  bool initialized = false;
  OptionCache optionCache;
  p4transport::ExtendedRetry extendedRetry;
  quick::OptionReply replyState;
  TripStats trip;
  VehicleEnergy energy;
  vehicleSignals::TorqueActivity torque;
  quick::Telemetry lastLive;
  uint32_t trustSampled = 0;
  bool trustCached = false;
  // 同一地址断线重连也分配新编号，防止旧触摸在新连接上生效。
  uint32_t connection = 0;
  for (;;) {
    if (client) {
      // 在通信任务取走断开原因，主动关闭或切换设备不写入异常历史。
      const int reason = client->takeDisconnectReason();
      if (reason) {
        Serial.printf("P4 disconnect rc=%d at=%u\n", reason, unsigned(millis()));
        if (enabled && !resetPeer)
          linkHistory::finish(reason, droppedPackets.load() - synchronizedDrops);
      }
    }
    quick::Telemetry t;
    t.session = quick::bluetoothSession.load();
    // 关闭或重置首先取消座椅，然后清空旧命令和会话数据。
    // 重连不能复播上次点击。
    if (resetPeer.exchange(false) || !enabled) {
      linkHistory::cancel();
      cancelSeatSession();
      lastLive = quick::Telemetry{};
      trustSampled = 0;
      peer = "";
      command = nullptr;
      extendedRetry.reset();
      trip = TripStats{};
      torque = {};
      // 空闲时保留 BLE 主机与客户端对象。
      // 关闭状态不扫描、不发 GATT 请求，重新启用后重新发现。
      if (initialized && client->isConnected())
        client->disconnect();
      xQueueReset(actions);
      xQueueReset(logins);
      publish(t);
      delay(250);
      continue;
    }
    if (!initialized) {
      if (!BLEDevice::init("Round Dashboard")) {
        t.status = "BLE INIT FAILED";
        publish(t);
        delay(1000);
        continue;
      }
      // 台架测试中 MTU 483 虽协商成功却多次截断快照，因此保留已经验证的 244 字节有效载荷。
      BLEDevice::setMTU(247);
      client = BLEDevice::createClient();
      if (!client) {
        BLEDevice::deinit(false);
        t.status = "BLE CLIENT FAILED";
        publish(t);
        delay(1000);
        continue;
      }
      initialized = true;
    }
    if (!command && client->isConnected()) {
      client->disconnect();
      delay(100);
      continue;
    }
    // 无线中断只断开行程积分连续性，保留已累计距离。
    // 清空失效的缓存和待处理操作。
    if (!client->isConnected()) {
      cancelSeatSession();
      lastLive = quick::Telemetry{};
      trustSampled = 0;
      optionCache = OptionCache{};
      replyState = quick::OptionReply{};
      extendedRetry.reset();
      trip.interruptSampling();
      torque = {};
      xQueueReset(actions);
      t.status = "SCANNING";
      publish(t);
      // 重连可能换到另一块车机，清除上一次连接的诊断数据。
      portENTER_CRITICAL(&health::guard);
      health::latest = health::Reading{};
      portEXIT_CRITICAL(&health::guard);
      xQueueReset(approvals);
      xQueueReset(logins);
      String previous = peer;
      // 断开回调可能在本轮循环开始后才到达，扫描前再取一次。
      if (linkHistory::active.connection && enabled && !resetPeer)
        linkHistory::finish(client->takeDisconnectReason(), droppedPackets.load() - synchronizedDrops);
      if (!discover())
        continue;
      // 扫描期间失败候选的断开码不能归到刚刚成功的连接。
      client->takeDisconnectReason();
      if (!client->isConnected())
        continue;
      // 即使计数器回绕，也不能分配用来表示未连接的零值。
      if (++connection == 0)
        ++connection;
      ++requestMetrics.connections;
      linkHistory::begin(connection);
      energy = VehicleEnergy{};
      xQueueReset(actions);
      xQueueReset(logins);
      if (!previous.equalsIgnoreCase(peer))
        trip = TripStats{};
    }
    t.connection = connection;
    processApproval(connection);
    peer.toCharArray(t.address, sizeof(t.address));
    // 座椅持续按住时限制 NVS 信任读取频率，避免存储访问阻塞续发。
    // 每秒仍重新确认。
    if (!seatVisible.load() || !trustSampled || millis() - trustSampled >= 1000) {
      const auto known = readPeers();
      trustCached = known.contains(t.address);
      if (!trustCached && known.second[0])
        strcpy(t.replaced, known.first);
      trustSampled = millis();
    }
    t.trusted = trustCached;
    String body;
    // 座椅页或未停止动作优先进入短请求路径，避免大快照把松手停止排在后面。
    // 刚重连时界面可能还停在旧座椅页，先发布新连接的完整快照再使用缓存。
    if (seatWorker.active || (seatVisible.load() && lastLive.connection == connection)) {
      t = lastLive;
      // 座椅页暂停整车轮询。过期时同步清掉后台副本，避免长时间停留后，
      // 毫秒计数跨过半个周期，旧快照又随座椅状态变化被当成新数据发布。
      if (t.vehicleSampled && runtimePolicy::vehicleExpired(t.vehicleSampledAt, millis())) {
        t.vehicleSampled = false;
        t.vehicle = cluster::Readings{};
        for (auto &bus : t.can)
          bus[0] = bus[1] = -1;
        // 保留已有里程，恢复轮询后的第一帧只建立积分起点。
        trip.interruptSampling();
        // 座椅页可能跨越毫秒计数器的完整周期。同步清掉独立缓存，
        // 避免返回仪表时旧电量、胎压和电机功率因计时回绕而重新出现。
        energy.invalidate();
        // 每批只记录一次，便于区分后台清理和界面自行隐藏旧读数。
        Serial.printf("P4 seat cache expired age=%u\n", uint32_t(millis() - t.vehicleSampledAt));
      }
      t.session = quick::bluetoothSession.load();
      t.trusted = trustCached;
      serviceSeat(t, body);
      if (transportFailed || !client->isConnected()) {
        strcpy(linkHistory::active.stage, "seat");
        cancelSeatSession();
        if (client->isConnected())
          client->disconnect();
        t = quick::Telemetry{};
        t.session = quick::bluetoothSession.load();
        t.status = "NO DATA";
      } else {
        t.online = true;
        t.status = "P4 ONLINE";
      }
      if (t.vehicleSampled != lastLive.vehicleSampled ||
          t.online != lastLive.online || t.trusted != lastLive.trusted || t.status != lastLive.status ||
          t.seat.supported != lastLive.seat.supported || t.seat.templateSeen != lastLive.seat.templateSeen ||
          t.seat.sampled != lastLive.seat.sampled || t.seat.notice != lastLive.seat.notice) {
        lastLive = t;
        publish(t);
      }
      delay(10);
      continue;
    }
    seatWorker.visible = false;
    if (capabilityProbe.exchange(false)) {
      // 只有串口请求时才读扩展遥测。区分字段缺失、空值和数字零，避免误报台架数据。
      for (const char *path : {"/api/fflab", "/api/door-hazard/stats", "/api/blinkA/stats",
                               "/api/smartshift/stats"}) {
        if (transportFailed || !enabled || resetPeer)
          break;
        const int code = request(path, body);
        auto root = code == 200 ? cJSON_Parse(body.c_str()) : nullptr;
        auto source = !strcmp(path, "/api/smartshift/stats") ? field(root, "safety") : root;
        // 仅记录允许的遥测字段，不输出配置字符串或完整响应。
        Serial.printf("CAP %s http=%d bytes=%u json=%d\n", path, code,
                      code == 200 ? unsigned(body.length()) : 0u, int(cJSON_IsObject(source)));
        for (const char *key : {"schema", "soc", "socBms", "km", "fl", "fr", "rl", "rr",
                                "volt", "amp", "low", "high", "tmin", "tmax", "front", "rear",
                                "left", "right", "openBits", "anyOpen", "rx3C2", "rx3F5",
                                "activeTurn", "realTurn", "seen249", "rx249", "leftFront",
                                "leftRear", "rightFront", "rightRear", "trunk"}) {
          auto value = field(source, key);
          if (cJSON_IsNumber(value))
            Serial.printf("CAP field %s=%g\n", key, value->valuedouble);
          else if (cJSON_IsNull(value) || cJSON_IsBool(value))
            Serial.printf("CAP field %s=%s\n", key, cJSON_IsNull(value) ? "null" :
                          (cJSON_IsTrue(value) ? "true" : "false"));
        }
        cJSON_Delete(root);
      }
      for (const char *path : {"/api/preheat/stats", "/api/driver-monitoring/config", "/api/feifan/status"}) {
        int code = request(path, body);
        auto result = code == 200 ? cJSON_Parse(body.c_str()) : nullptr;
        Serial.printf(
            "CAP %s http=%d supported=%d enabled=%d active=%d sru=%d eapNr=%d service-confirmed=%d\n", path,
            code, flag(field(result, "supported")), flag(field(result, "enabled")),
            flag(field(result, "active")), flag(field(field(result, "sru"), "supported")),
            flag(field(field(result, "eapNr"), "enabled")),
            flag(field(field(result, "serviceConfig"), "confirmed")));
        cJSON_Delete(result);
      }
      Serial.println("CAP complete");
    }
    Login login;
    if (xQueueReceive(logins, &login, 0)) {
      const bool current = runtimePolicy::currentConnection(login.connection, connection) &&
          runtimePolicy::commandCurrent(login.session, quick::bluetoothSession.load(),
                                        login.created, millis(), 5000, true);
      int result = current && trustedPeer() ? request("/api/access/login", body, true, String(login.password)) : 0;
      memset(&login, 0, sizeof(login));
      Serial.printf("P4 login HTTP %d\n", result);
    }
    // 盲区和电量来自同一个接口。每轮最多读一次，放在车速采样之前。
    if (energy.due(millis())) {
      const uint32_t started = millis();
      const int status = request("/api/fflab", body);
      auto data = status == 200 ? cJSON_Parse(body.c_str()) : nullptr;
      const bool valid = cJSON_IsTrue(field(data, "ok")) && number(data, "schema") == 1;
      if (valid)
        ++requestMetrics.energyOk;
      else
        ++requestMetrics.energyInvalid;
      energy.update(started, valid, number(data, "soc"), number(data, "socBms"), number(data, "km"),
                    number(data, "front"), number(data, "rear"));
      if (valid) {
        energy.blindMask = VehicleEnergy::blindSides(number(data, "left"), number(data, "right"));
        const char *wheels[] = {"fl", "fr", "rl", "rr"};
        for (int i = 0; i < 4; ++i) {
          energy.pressure[i] = VehicleEnergy::wheelMbar(number(data, wheels[i]));
        }
      } else if (status != 404 && status != 405) {
        // 临时响应异常清空本次结果，下一秒重试。明确缺少接口才等待一分钟。
        energy.interval = 1000;
      }
      cJSON_Delete(data);
    }
    t.vehicleSampledAt = millis();
    t.vehicleSampled = true;
    int code = request("/api/snapshot?groups=home-fast&slow=1", body);
    if (code != 200) {
      linkHistory::active.http = code;
      strcpy(linkHistory::active.stage, "snapshot");
      t.status = (code == 401 || code == 403) ? "LOGIN REQUIRED" : "NO DATA";
      publish(t);
      client->disconnect();
      delay(700);
      continue;
    }
    auto root = cJSON_Parse(body.c_str());
    if (!cJSON_IsObject(field(root, "fast"))) {
      linkHistory::active.http = code;
      strcpy(linkHistory::active.stage, "invalid-json");
      cJSON_Delete(root);
      t.status = "NO DATA";
      publish(t);
      client->disconnect();
      continue;
    }
    auto slow = field(root, "slow"), traffic = field(field(root, "fast"), "cantraffic");
    t.switches[1] = flag(field(field(slow, "blink"), "enabled"));
    t.switches[2] = flag(field(field(slow, "summon"), "tlssc"));
    for (int i = 0; i < 3; i++) {
      char key[32];
      snprintf(key, sizeof(key), "can%dState", i + 1);
      auto state = field(traffic, key);
      if (cJSON_IsNumber(state))
        t.can[i][0] = state->valueint == 1;
      snprintf(key, sizeof(key), "can%dTrafficOnline", i + 1);
      t.can[i][1] = flag(field(traffic, key));
    }
    bool live = readFastSignals(t, field(root, "fast"));
    // 总线失联时立即清空，重新上线后先等新读数。
    if (!live) {
      energy.invalidate();
    } else if (energy.accepted && !runtimePolicy::vehicleExpired(energy.sampled, millis())) {
      t.vehicle.energySampledAt = energy.sampled;
      t.vehicle.energySampled = true;
      t.vehicle.blindMask = energy.blindMask;
      t.vehicle.soc = energy.soc;
      t.vehicle.rangeKm = energy.rangeKm;
      t.vehicle.frontKw = energy.frontKw;
      t.vehicle.rearKw = energy.rearKw;
      std::copy_n(energy.pressure, 4, t.vehicle.pressure);
    }
    cJSON_Delete(root);
    readVehicleStats(t, live, body, trip, torque);
    readOptions(t, optionCache, body, extendedRetry);
    replyState.report(t, quick::options::pendingId.load(), millis());
    if (request("/api/nag/config", body) == 200) {
      root = cJSON_Parse(body.c_str());
      t.switches[0] = flag(field(root, "enabled"));
      cJSON_Delete(root);
    }
    // 核心车辆快照先交给显示任务，网页诊断不能延迟已经收到的车速和挡位。
    const uint32_t idleStarted = millis();
    if (!transportFailed) {
      if (!enabled || resetPeer || !client->isConnected())
        continue;
      t.online = true;
      t.status = "P4 ONLINE";
      lastLive = t;
      publish(t);
      linkHistory::recovered();
      reportRadio();
      if (health::wanted.load()) {
        health::sample(t.session);
        if (transportFailed) verifyStatsBoundary(body);
      }
    }
    // 无法证明流已恢复同步时，仍必须断开重连。
    if (transportFailed) {
      strcpy(linkHistory::active.stage, "transport");
      quick::Telemetry offline;
      offline.session = t.session;
      offline.status = "NO DATA";
      publish(offline);
      if (client->isConnected())
        client->disconnect();
      delay(250);
      continue;
    }
    if (!enabled || resetPeer || !client->isConnected())
      continue;
    // 诊断耗时从原有空闲等待中扣除。到期仍检查队列，避免遗漏刚排入的操作。
    const uint32_t waitMs = runtimePolicy::remainingIdleMs(idleStarted, millis());
    Action action;
    if (!xQueueReceive(actions, &action, pdMS_TO_TICKS(waitMs)) || !enabled || resetPeer)
      continue;
    // 队列重置后显示线程仍可能看到旧画面，不能把迟到的命令交给新连接。
    // 丢弃时也不把旧结果发布到新设备的页面。
    if (!runtimePolicy::currentConnection(action.connection, connection))
      continue;
    // 排队时可信不保证执行时仍可信，因此发送之前再次读取本地信任配置。
    const bool authorized = t.trusted && trustedPeer();
    const bool extended = action.index >= quick::options::actionBase;
    const bool expired = !runtimePolicy::commandCurrent(
        action.session, quick::bluetoothSession.load(), action.at, millis(), extended ? 5000u : 2000u,
        extended ? optionsVisible.load()
                 : quick::firstControlVisible.load() &&
                       action.pageGeneration == quick::firstControlGeneration.load());
    if (action.index >= quick::options::actionBase) {
      int result = 0;
      N notice;
      if (expired)
        notice = N::Expired;
      else if (!authorized)
        notice = N::Trust;
      else if (!optionWrite(action, t, body, result))
        notice = N::Unavailable;
      else if (result == 0)
        notice = N::Unconfirmed;
      else if (result < 200 || result >= 300)
        notice = N::Rejected;
      else {
        auto reply = cJSON_Parse(body.c_str());
        const bool rejected = flag(field(reply, "ok")) == 0;
        cJSON_Delete(reply);
        if (rejected)
          notice = N::Rejected;
        else if (action.index == quick::options::serviceAction)
          notice = N::CheckVehicle;
        else
          notice = N::Verifying;
      }
      const uint32_t finished = millis();
      // POST 被接受只是开始验证。
      // 提示成功必须来自随后读取到的目标值。
      if (notice == N::Verifying) {
        // 即使之前处于退避等待，成功写入后也必须立即安排新读回。
        extendedRetry.reset();
        replyState.verify(action.optionId, action.index - quick::options::actionBase, action.desired,
                          finished);
        // 优先确认刚修改的设置，不排在更大的 feifan 响应后面。
        // 不能仅凭 POST 推断设置成功。
        const int index = action.index - quick::options::actionBase;
        if (quick::options::statsPath(index)) {
          t.options[index] = readExtraOption(index, body);
          replyState.report(t, quick::options::pendingId.load(), millis());
          notice = t.optionNotice;
        }
      } else
        replyState.start(action.optionId, notice, finished);
      optionCache.sampled = 0;
      t.optionNotice = notice;
      t.optionReplyId = action.optionId;
      publish(t);
    } else if (!expired && authorized && action.index >= 0 && action.index < 3 &&
               t.switches[action.index] == int(!action.desired)) {
      const char *urls[][2] = {{"/api/nag/update?enabled=0", "/api/nag/update?enabled=1"},
                               {"/api/blinkA/disable", "/api/blinkA/enable"},
                               {"/api/summon/tlssc-disable", "/api/summon/tlssc-enable"}};
      t.switches[action.index] = -1;
      t.status = "READBACK";
      publish(t);
      int result = request(urls[action.index][action.desired], body, true);
      Serial.printf("P4 update HTTP %d\n", result);
      if (result < 200 || result >= 300) {
        t.status = "WRITE FAILED";
        publish(t);
        delay(900);
      }
    }
  }
}
// 创建通信队列并启动 BLE 工作任务。
// 约定：任一分配失败都释放本轮资源。
// poll 稍后重试。
static void begin() {
  approvals = xQueueCreate(1, sizeof(Approval));
  logins = xQueueCreate(1, sizeof(Login));
  // 接收回调和消费端都运行在任务中。只把包存储移到外部内存，保留原有突发容量。
  constexpr UBaseType_t inboxDepth = 40;
  inbox = xQueueCreateWithCaps(inboxDepth, sizeof(Packet), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  const bool externalInbox = inbox != nullptr;
  // 外部内存不可用时沿用普通队列，保证蓝牙仍有机会启动。
  if (!externalInbox)
    inbox = xQueueCreate(inboxDepth, sizeof(Packet));
  actions = xQueueCreate(1, sizeof(Action));
  updates = xQueueCreate(1, sizeof(quick::Telemetry));
  // 资源创建视为一个整体，任务未启动时释放已创建队列，避免重试初始化造成泄漏。
  if (!approvals || !logins || !inbox || !actions || !updates ||
      xTaskCreate(worker, "P4 BLE", 10240, nullptr, 1, nullptr) != pdPASS) {
    // 两种创建方式的释放接口不同，配对释放后才能安全重试。
    if (externalInbox)
      vQueueDeleteWithCaps(inbox);
    else if (inbox)
      vQueueDelete(inbox);
    for (auto q : {approvals, logins, actions, updates})
      if (q)
        vQueueDelete(q);
    approvals = logins = inbox = actions = updates = nullptr;
    Serial.println("P4 BLE worker allocation failed; retry pending");
    return;
  }
  Serial.printf("BLE inbox external=%u bytes=%u\n", unsigned(externalInbox), unsigned(inboxDepth * sizeof(Packet)));
  quick::toggleP4 = toggle;
  quick::approvePeer = trustAddress;
}
// 在 UI 任务发布页面可见性并接收遥测。
// 约定：不等待 BLE 请求。
// 队列不存在时按三秒间隔重试初始化。
static void poll() {
  seatVisible = quick::seat::isVisible();
  optionsVisible = quick::controlPage && quick::optionsPage && quick::cover() == quick::Cover::dashboard;
  quick::Telemetry t;
  if (!updates) {
    static uint32_t lastAttempt;
    if (!quick::booting && enabled && millis() - lastAttempt >= 3000) {
      lastAttempt = millis();
      begin();
    }
    return;
  }
  if (xQueueReceive(updates, &t, 0))
    quick::receiveTelemetry(t);
}
} // 命名空间结束
