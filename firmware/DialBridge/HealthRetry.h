#pragma once
// 由蓝牙工作任务独占。诊断接口和温度接口各自记录失败，互不阻塞。
struct HealthRetry {
  // 用完整开机毫秒数记录下次可请求时间，长时间未打开网页也不会发生计时回绕。
  int64_t nextMs = 0;
  uint32_t delaySeconds = 0;

  // 这里只判断是否允许请求，不阻塞车辆数据轮询。
  bool ready(int64_t nowMs) const { return nowMs >= nextMs; }

  // 以响应结束时间为起点。连续失败最多等五分钟，首次完整成功后恢复正常节奏。
  void record(bool success, int64_t nowMs) {
    if (success) {
      nextMs = 0;
      delaySeconds = 0;
      return;
    }
    delaySeconds = !delaySeconds ? 60 : delaySeconds >= 150 ? 300 : delaySeconds * 2;
    nextMs = nowMs + delaySeconds * 1000;
  }
};
