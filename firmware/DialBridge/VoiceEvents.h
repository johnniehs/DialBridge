// 将蓝牙状态变化转换成一次性的语音事件。同一轮扫描重试不会重复播放。
#pragma once
#include <stdint.h>
struct VoiceEvents {
  enum Cue : uint8_t { Silent, Searching, Online };
  // 上次已确认的状态。短暂掉线先等待，避免在蓝牙抖动时反复播报。
  Cue state = Silent;
  bool waiting = false;
  uint32_t since = 0;

  // 手动关闭时立即复位；自动重连持续一秒才播报，计时允许毫秒回绕。
  Cue poll(bool enabled, bool online, uint32_t now) {
    if (!enabled) {
      waiting = false;
      state = Silent;
      return Silent;
    }
    if (online) {
      waiting = false;
      if (state == Online) return Silent;
      return state = Online;
    }
    if (state == Searching) return Silent;
    if (state == Online) {
      if (!waiting) {
        waiting = true;
        since = now;
      }
      if (now - since < 1000) return Silent;
    }
    waiting = false;
    return state = Searching;
  }
};
