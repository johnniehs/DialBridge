// 负责大配置读取失败后的退避计时。
// 失败越多等待越长，并设置上限，避免反复大响应挤占正常遥测。
// 这是下次尝试的时间判断，不会在函数内休眠或阻塞显示任务。
#pragma once
#include <stdint.h>

namespace p4transport {
// 可选大配置响应的退避状态由工作任务管理。
// 无符号时间差可跨越 millis 计数回绕。
struct ExtendedRetry {
  // finishedAt：最近失败完成时刻，单位毫秒。
  uint32_t finishedAt = 0;
  // waitMs：下一次尝试前的等待毫秒数，0 表示无需等待。
  uint32_t waitMs = 0;

  // 检查扩展状态读取的退避时间是否结束。
  // 约定：now 是毫秒。
  // 无等待或无符号时间差达到门槛时返回 true。
  bool ready(uint32_t now) const {
    return waitMs == 0 || uint32_t(now - finishedAt) >= waitMs;
  }
  // 在一次失败后增加下次读取的等待。
  // 约定：按 5、10、20、30 秒增长并封顶，避免持续堵塞 BLE。
  void failed(uint32_t now) {
    finishedAt = now;
    // 第一次失败等待五秒，再依次等待十秒、二十秒，之后维持三十秒。
    // 以失败完成时间作为起点，网络请求自身耗时不会吞掉这段退避间隔。
    waitMs = waitMs == 0 ? 5000u : (waitMs < 20000u ? waitMs * 2u : 30000u);
  }
  // 清除退避状态，使下一次读取可立即开始。
  // 约定：连接更新或成功写入后调用，不保留旧失败造成的等待。
  void reset() {
    finishedAt = 0;
    waitMs = 0;
  }
};
} // 命名空间结束
