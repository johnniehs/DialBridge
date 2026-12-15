// 定义座椅方向、跨任务意图邮箱及反馈状态。
// 邮箱只保留最新意图，不保存待执行动作队列，避免松手后播放旧动作。
// 原子变量保证单次读写的并发可见性；完整操作仍依赖版本号和心跳共同校验。
#pragma once
#include <atomic>
#include <cstdint>
namespace seatControl {
enum Axis { BackUp, BackDown, TiltUp, TiltDown, LiftUp, LiftDown, TrackBack, TrackForward, Count };
// masks：方向枚举对应的副驾驶 R 侧协议位掩码。
// 不是 GPIO 引脚号。
constexpr uint16_t masks[Count] = {0x20, 0x10, 0x100, 0x200, 0x1000, 0x2000, 0x02, 0x01};
// dwellMs：开始移动前长按 180ms。
// heartbeatMs：触摸最多中断 180ms。
// renewMs：后台每 300ms 续发移动。
// 车端租期比这个间隔更长。
constexpr uint32_t dwellMs = 180, heartbeatMs = 180, renewMs = 300;
// 邮箱只保存最新意图，不排队保存移动。
// 释放会使旧意图全部失效。UI 写意图和心跳，后台只报告某个版本的失败。
struct Mailbox {
  // intent：版本与方向合成的最新意图。
  // heartbeat：最后真实触摸毫秒
  // failed：已失败的意图编号。
  std::atomic<uint32_t> intent{0}, heartbeat{0}, failed{0};
  // 先记录触摸所属的蓝牙连接，再发布方向。后台拒绝旧页面的迟到按压。
  std::atomic<uint32_t> connection{0};
  // epoch：仅 UI 写入的触摸版本计数。
  // 左移四位后低四位留给方向。
  uint32_t epoch = 0;
  // 为一次新的座椅长按生成带版本号的意图。
  // 约定：axis 必须在枚举范围内。
  // 仅 UI 任务写入 epoch 与触摸时间。
  uint32_t start(int axis, uint32_t now, uint32_t sourceConnection) {
    // 先记录真实触摸时间，再发布新意图，避免后台读到新动作却沿用旧心跳。
    // 这里的时间来自本次触摸样本，不能用后台循环时间代替。
    // 先撤销旧动作，再更新连接号，避免新编号与未停止的旧方向组成一次错误请求。
    stop();
    connection = sourceConnection;
    heartbeat = now;
    // 方向加一后放入低四位，零值专门表示没有动作。
    // 高位版本号用于区别两次对同一方向的按压，防止旧失败结果误伤新动作。
    const uint32_t word = (++epoch << 4) | uint32_t(axis + 1);
    intent = word;
    return word;
  }
  // 用新版本号使已有移动意图失效。
  // 约定：没有动作时不增加版本号。
  // 低四位为零表示停止。
  void stop() {
    // 仅检查方向位是否非零；停止后高位版本仍然可能非零。
    // 因此不能用整个意图值是否等于零来判断座椅是否正在调节。
    if (intent.load() & 15u)
      intent = ++epoch << 4;
  }
  // 检查某个意图是否仍是有效的当前长按。
  // 约定：同时检查方向、版本、失败标记和心跳。
  // now 为毫秒。
  bool live(uint32_t word, uint32_t now) const {
    const unsigned axis = word & 15u;
    // 必须同时满足方向合法、意图仍最新、没有失败锁定、触摸心跳未过期。
    // 无符号减法允许毫秒计数正常回绕；比较的是时间差而非绝对时间先后。
    return axis >= 1 && axis <= Count && intent.load() == word && failed.load() != word &&
           uint32_t(now - heartbeat.load()) < heartbeatMs;
  }
};
// mailbox：UI 与 BLE 任务共享的最新意图，不保存历史动作队列。
static Mailbox mailbox;
enum class Notice : uint8_t { Idle, Holding, Stopped, Rejected, Unconfirmed };
struct Status {
  // supported：接口是否支持。
  // templateSeen：是否见到座椅 CAN 模板，-1 未知、0 否、1 是。
  int supported = -1, templateSeen = -1;
  // sampled：最近座椅状态或控制响应的毫秒时间。
  uint32_t sampled = 0;
  // notice：当前座椅反馈状态，不代表座椅真实位置。
  Notice notice = Notice::Idle;
};
} // 命名空间结束
