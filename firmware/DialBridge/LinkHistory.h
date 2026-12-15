#pragma once
#include <Preferences.h>
#include <atomic>
#include <nvs.h>
#include <esp_system.h>
#include <esp_rom_crc.h>
#include "FirmwareVersion.h"

namespace linkHistory {
// 保留旧版三条记录的原始格式。无地址、请求参数或车辆数据，重启后仍可用串口查询。
struct Event {
  // uptime 是本次开机后的毫秒数，connection 标识连接轮次，drops 是本轮丢包数，elapsed 是失败请求耗时。
  uint32_t uptime, connection, drops, elapsed;
  // reason 是断开原因，writeCode 是蓝牙写入结果，http 是接口状态码，三者属于不同阶段。
  int32_t reason, writeCode, http;
  // 分别记录最后执行的操作和失败原因，固定长度避免断线时临时申请内存。
  char stage[16], failure[16];
};
struct History {
  // 旧版累计保存次数，用来确定下一个写入位置，不等于数组中现存的记录数。
  uint32_t count;
  // 循环使用三个位置，第四次保存时覆盖最旧的一条。
  Event events[3];
};
// 活动连接和断线限频状态只由通信任务修改。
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

// 每个编号独立写入，覆盖最旧的记录时无需重写整张表。
constexpr uint32_t capacity = 50;
// 界面任务每秒更新一次，复位后仅在校验通过时使用。
struct Context {
  // 开机毫秒数始终可用，日期用秒表示，零表示尚未校时。
  // 可用堆和最大连续块均以字节计，两者的差异有助于识别内存碎片。
  // 复位现场的丢包数是本次开机累计值，断联事件会改用本轮增量。
  uint32_t uptime, epoch, heap, largest, drops;
  // 页面编号与最近一次显示任务看到的连接状态配对，不代表断线后的状态。
  uint8_t page, online;
  uint16_t firmware;
};
// 固定布局供闪存读取。编号从一开始，恢复耗时为零表示没有观测到恢复。
struct Record {
  // 沿用原有请求现场，复位时没有对应请求，只保留时间和丢包数。
  Event event;
  // 编号决定显示顺序，避免校时或断电造成的日期跳变干扰排序。
  // 恢复耗时与开机时长同为毫秒，不能直接和以秒为单位的日期相加。
  uint32_t id, epoch, heap, largest, recovery;
  uint16_t firmware;
  // 复位原因为零表示蓝牙事件。没有现场时页面编号也为零。
  uint8_t page, online, reset;
};
// 复位时可能恰逢写入，校验值最后更新。掉电后不能保证保留。
struct Backup { Context sample; uint32_t crc; };
// 只由界面任务写入，启动时读取一次并立即作废。
RTC_NOINIT_ATTR static Backup backup;
// 固定结构大小，字段变动时应升级存储键名，不能按旧布局读取。
static_assert(sizeof(Record)==88, "日志格式变更");
// 页面编号零留给旧记录和无效现场，顺序须与网页保持一致。
static const char *const pages[] = {"unknown","main","minimal","trip","settings","p4","options","seat","boot"};
// 仅传递页面编号和在线标志，通信任务不访问界面对象。
static std::atomic<uint8_t> visible{0};
// 发布已成功写入的最新编号，网页读取时固定本次上界。
static std::atomic<uint32_t> newest{0};
// 本次开机读写异常次数，重启清零。
static std::atomic<uint32_t> errors{0};
// 一分钟限频期间没有新增记录的断线次数。
static std::atomic<uint32_t> skipped{0};
// 旧格式占用最早的几个编号，只读引用，避免迁移中断或重复复制。
static History legacy{};
// 通信任务保存首个未恢复的异常，编号为零表示无等待项。
static Record pending{};

// 主动关闭蓝牙或重新扫描会中断计时，不能把人工等待时间计入恢复。
static void cancel() {
  pending = {};
  begin(0);
}

// 获取当前页面，传给串口的名称沿用原有格式。
static const char *pageName(uint8_t index) {
  return index < sizeof(pages)/sizeof(*pages) ? pages[index] : pages[0];
}

// 采样内部内存与最大连续块。没有校时则保留运行时长，不虚构日期。
static Context sample(uint8_t state, uint32_t drops) {
  // 与网页校时接口使用相同的年份范围，过滤掉尚未校时的初始日期。
  const auto now = time(nullptr);
  return {millis(), now >= 1704067200LL && now < 4102444800LL ? uint32_t(now) : 0,
          ESP.getFreeHeap(), ESP.getMaxAllocHeap(), drops, uint8_t(state & 127),
          uint8_t(state >> 7), DIAL_VERSION};
}

// 主循环只更新保留内存。高位表示最近一次界面看到的在线状态。
static void tick(uint8_t page, bool online, uint32_t drops) {
  // 上次采样时刻，启动后立即取一次，避免每帧都查询内存。
  static uint32_t last = 0;
  uint8_t state = page | (online ? 128 : 0);
  // 页面变化应立即对通信任务可见，不必等到下一秒保存复位现场。
  visible.store(state);
  if (last && millis() - last < 1000) return;
  last = millis();
  backup.sample = sample(state, drops);
  // 校验种子标识这一版现场格式，结构变动后需要同时更换种子。
  backup.crc = esp_rom_crc32_le(0xDB860001, (const uint8_t *)&backup.sample, sizeof(Context));
}

// 统一计算编号对应的槽位，下一轮的同一位置相差五十条。
static void keyFor(uint32_t id, char (&key)[10]) {
  // 记录编号从一开始，槽位则从零开始，两个起点相差一。
  snprintf(key, sizeof key, "log2_%02u", unsigned((id-1)%capacity));
}

// 只接收长度和槽位均匹配的记录，避免格式变化或并发覆盖引起错读。
static bool loadSlot(Preferences &store, uint32_t id, Record &r) {
  char key[10];
  keyFor(id,key);
  // 首次启动可能全部为空，未使用的槽位不属于读取错误。
  if (!store.isKey(key)) return false;
  if (store.getBytesLength(key) == sizeof r && store.getBytes(key,&r,sizeof r) == sizeof r &&
      r.id && (r.id-1)%capacity == (id-1)%capacity) return true;
  ++errors;
  return false;
}

// 旧记录不补填版本、内存和日期，按写入次序映射到开头的编号。
static bool lookup(Preferences &store, uint32_t id, Record &r) {
  const uint32_t count = legacy.count > 3 ? 3 : legacy.count;
  if (id <= count) {
    r = {};
    r.id = id;
    // 旧表的累计次数指向下个写入位置，减去有效条数才是最早的一项。
    r.event = legacy.events[(legacy.count - count + id - 1)%3];
    return true;
  }
  // 读网页期间仍可能发生断联，槽位已覆盖时跳过，避免把新记录当成旧记录。
  return loadSlot(store,id,r) && r.id == id;
}

// 启动阶段和通信任务依次担任唯一写入者。预留一页整理空间和设置余量。
static bool save(const Record &r) {
  Preferences store;
  nvs_stats_t stats{};
  char key[10];
  keyFor(r.id,key);
  // 编号回绕或剩余容量不足时直接放弃，不清空其他模块的设置。
  // 每个槽位作为一个整体提交，恢复时仍使用原编号，避免一次断联占用两个位置。
  if (!r.id || nvs_get_stats(nullptr,&stats) != ESP_OK || stats.free_entries < 160 ||
      !store.begin("ble-history",false) || store.putBytes(key,&r,sizeof r) != sizeof r) {
    ++errors;
    Serial.println("BLE history save failed");
    return false;
  }
  // 先完成写入再公布编号，读取任务不会看到尚未提交的新位置。
  newest.store(r.id);
  return true;
}

// 建立新记录，复位事件使用复位前的采样，绝不混入重启后的内存数据。
static Record makeRecord(const Context &s) {
  Record r{};
  r.id = newest.load()+1;
  r.event.uptime = s.uptime;
  r.event.drops = s.drops;
  r.epoch = s.epoch;
  r.heap = s.heap;
  r.largest = s.largest;
  r.page = s.page;
  r.online = s.online;
  r.firmware = s.firmware;
  return r;
}

// 启动时扫描固定数量的槽位。正常上电、手动复位、软件升级和睡眠唤醒不占日志。
static void init() {
  // 先复制再清除校验值，启动过程中再次复位时不会重复使用旧现场。
  const Backup prior = backup;
  backup.crc = 0;
  Preferences store;
  if (!store.begin("ble-history",false)) {
    ++errors;
    return;
  }
  if (store.isKey("events1")) {
    legacy = read(store);
    if (!legacy.count) ++errors;
  }
  newest = legacy.count > 3 ? 3 : legacy.count;
  // 重新扫描即可找回写入顺序，无须为维护一个写指针额外擦写闪存。
  for (uint32_t i=1; i<=capacity; ++i) {
    Record r{};
    if (loadSlot(store,i,r) && r.id > newest.load()) newest = r.id;
  }
  store.end();
  // 这里读取屏板自身的复位原因，与车机端上报的重启信息无关。
  auto cause = esp_reset_reason();
  switch (cause) {
    case ESP_RST_PANIC: case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: case ESP_RST_BROWNOUT: case ESP_RST_CPU_LOCKUP:
    case ESP_RST_PWR_GLITCH: break;
    default: return;
  }
  // 只接受同一固件且校验正确的现场，掉电或启动早期复位时可仅有原因。
  const bool valid = prior.sample.firmware == DIAL_VERSION &&
    prior.crc == esp_rom_crc32_le(0xDB860001,(const uint8_t *)&prior.sample,sizeof(Context));
  Record r = makeRecord(valid ? prior.sample : Context{});
  r.reset = cause;
  save(r);
}

// 通信任务确认异常后立即保存。连续失败保留第一次现场，避免覆盖计时起点。
static void finish(int reason, uint32_t drops) {
  if (!active.connection) return;
  const uint32_t now = millis();
  // 重复尝试没有恢复时，保留首次异常的计时起点。
  // 已经恢复但仍在一分钟内的再次断开只计入跳过次数。
  if (pending.id || (saved && now-lastSave < 60000)) {
    ++skipped;
  } else {
    saved = true;
    // 先更新时间再尝试写入，存储空间不足时也能限制重试频率。
    lastSave = now;
    Record r = makeRecord(sample(visible.load(),drops));
    active.reason = reason;
    active.drops = drops;
    active.uptime = now;
    r.event = active;
    if (save(r)) pending = r;
  }
  begin(0);
}

// 第一份有效快照发布后再补写一次。跨重启不补算，无符号减法允许计数器回绕。
static void recovered() {
  if (!pending.id) return;
  pending.recovery = millis()-pending.event.uptime;
  // 同一毫秒内已经恢复时保留最小非零值，避免网页显示为未知。
  if (!pending.recovery) pending.recovery = 1;
  // 补写失败时仍保留第一次保存的断联现场，后续快照不重复写入。
  save(pending);
  pending = {};
}

// 串口只输出最近三条，避免连续查询占满串口缓冲区。
static void report() {
  Preferences store;
  if (!store.begin("ble-history",true)) { Serial.println("Log unavailable"); return; }
  // 先固定查询上界，避免串口打印期间新增的异常改变当前读取顺序。
  const uint32_t top = newest.load();
  Serial.printf("Log count=%u reset=%d errors=%u skipped=%u\n",unsigned(top>capacity?capacity:top),
                int(esp_reset_reason()),unsigned(errors.load()),unsigned(skipped.load()));
  for (uint32_t i=0; i<3 && i<top; ++i) {
    Record r{};
    if (!lookup(store,top-i,r)) continue;
    const Event &e = r.event;
    Serial.printf("%s history n=%u uptime=%u link=%u rc=%d stage=%.15s http=%d failure=%.15s write=%d ms=%u drops=%u reset=%u page=%s heap=%u recovery=%u\n",
      r.reset?"Reset":"BLE",r.id,e.uptime,e.connection,e.reason,e.stage,e.http,e.failure,e.writeCode,
      e.elapsed,e.drops,r.reset,pageName(r.page),r.heap,r.recovery);
  }
}
}
