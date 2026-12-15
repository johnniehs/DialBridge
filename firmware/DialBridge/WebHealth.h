#pragma once
// 在蓝牙任务内部引用。网页只能请求固定的两项只读数据，不能提交任意路径。
namespace health {
#include "HealthReading.h"
#include "HealthRetry.h"
// 锁仅保护定长快照，蓝牙收发和解析期间不持锁。
static portMUX_TYPE guard = portMUX_INITIALIZER_UNLOCKED;
static Reading latest;
// 页面不再轮询时，蓝牙任务自动停止取数。
static std::atomic<bool> wanted{false};

#include "DiagnosticBuffer.h"

// 每次只追加一次只读请求，优先处理座椅及开关。内部内存紧张时跳过本轮。
static void sample(uint32_t session) {
  static uint32_t last;
  static bool stats;
  // 自动重连不能清除失败记录，否则大响应截断会不断触发断线和重连。
  static HealthRetry statsRetry, tempRetry;
  if (!wanted.load() || millis() - last < 5000 || seatVisible.load() ||
      uxQueueMessagesWaiting(actions) || ESP.getFreeHeap() < 20000 ||
      ESP.getMaxAllocHeap() < 8192) return;
  last = millis();
  stats = !stats;
  auto &retry = stats ? statsRetry : tempRetry;
  if (!retry.ready(esp_timer_get_time() / 1000)) return;
  // 外部内存不足时不回退到内部堆。所有网络和解析分支共用下方唯一释放点。
  void *storage = heap_caps_malloc(sizeof(DiagnosticBuffer), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!storage) {
    // 没有发出请求，下次仍尝试原来的类型。
    stats = !stats;
    return;
  }
  auto *buffer = new(storage) DiagnosticBuffer;
  int code = request(stats ? "/api/system/stats" : "/api/system/chip-temp", *buffer);
  Reading next{};
  const bool valid = code == 200 && buffer->parse(next, stats);
  if (!valid) next = Reading{};
  buffer->~DiagnosticBuffer();
  heap_caps_free(storage);
  // 主动关闭蓝牙时中止请求属于正常取消，不惩罚下一次手动连接。
  if (enabled && !resetPeer) {
    retry.record(valid, esp_timer_get_time() / 1000);
    if (!valid)
      Serial.printf("P4 diagnostic retry field=%s seconds=%u\n", stats ? "stats" : "temp", unsigned(retry.delaySeconds));
  }
  if (!wanted.load()) return;

  // 只有蓝牙任务更新快照。解析失败只清空本次请求的字段，另一组沿用原时效。
  Reading r = latest;
  if (r.session != session) r = Reading{};
  r.session = session;
  if (stats) {
    r.heap = next.heap;
    r.largest = next.largest;
    memcpy(r.version, next.version, sizeof r.version);
    memcpy(r.reset, next.reset, sizeof r.reset);
    r.statsAt = esp_timer_get_time() / 1000;
  } else {
    r.temp10 = next.temp10;
    r.tempAt = esp_timer_get_time() / 1000;
  }
  portENTER_CRITICAL(&guard);
  latest = r;
  portEXIT_CRITICAL(&guard);
}
}
