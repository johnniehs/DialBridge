#pragma once
#include <cmath>
#include <cstdint>

// 由蓝牙任务独占。车辆电量和续航分别判断，零是有效值，负一表示没有读数。
struct VehicleEnergy {
  int soc = -1;          // 两个仪表盘共用的车辆电量百分比，未知时为负一。
  int rangeKm = -1;      // 车端预计剩余公里数，与屏板积分得到的行驶距离无关。
  int pressure[4] = {-1, -1, -1, -1}; // 每轮独立保留毫巴值。
  float frontKw = NAN, rearKw = NAN; // 前后电机独立，负功率不能用作缺失标志。
  uint32_t sampled = 0;  // 上次发起读取的毫秒时间，允许计数器跨零。
  uint32_t interval = 0; // 零表示新连接需要立即读取。
  bool accepted = false; // 响应通过协议检查且其后未检测到总线离线。
  uint8_t blindMask = 0; // 位零为左侧，位一为右侧。仅表示收到肯定提示。

  // 作者页面第 32 版用 1 表示有目标，2 表示警示。空值、未知枚举均不能触发。
  static uint8_t blindSides(double left, double right) {
    return (left == 1 || left == 2 ? 1 : 0) | (right == 1 || right == 2 ? 2 : 0);
  }

  // 旧固件缺少接口时降低重试频率，不沿用上一批结果。
  bool due(uint32_t now) const {
    return !interval || uint32_t(now - sampled) >= interval;
  }

  // 未收到的轮位单独置为未知。零压有诊断意义，不应与空值混淆。
  static int wheelMbar(double raw) {
    return raw >= 0 && raw <= 10000 ? int(std::lround(raw)) : -1;
  }

  // 保留固件原始符号。单位为半千瓦，禁止把无效读数转成零。
  static float motorKw(double raw) {
    const double kw = raw * 0.5;
    return std::isfinite(kw) && std::abs(kw) < 10000 ? float(kw) : NAN;
  }

  // 总线失联时立即丢弃所有旧值，同时保留请求退避计时。
  void invalidate() {
    accepted = false;
    blindMask = 0;
    soc = rangeKm = -1;
    for (auto &wheel : pressure) wheel = -1;
    frontKw = rearKw = NAN;
  }

  // 每次响应完整替换各项数据，避免把失效前的数值带到下一次刷新。
  void update(uint32_t now, bool valid, double ui, double bms, double km,
              double front = NAN, double rear = NAN) {
    sampled = now;
    // 左右盲区与电量共用一次读取。实际周期还取决于整轮串行请求耗时。
    interval = valid ? 250u : 60000u;
    invalidate();
    if (!valid) return;
    accepted = true;
    frontKw = motorKw(front);
    rearKw = motorKw(rear);
    // 部分车型的 soc 会停在固定值。优先取 socBms，原始单位为 0.1%，先校验再四舍五入。
    if (bms >= 0 && bms <= 1000)
      soc = std::lround(bms / 10.0);
    // 只有电池管理系统读数缺失或越界才采用车机百分比。真实的零电量仍然有效。
    else if (ui >= 0 && ui <= 100)
      soc = std::lround(ui);
    if (km >= 0 && km <= 9999)
      rangeKm = std::lround(km);
  }
};
