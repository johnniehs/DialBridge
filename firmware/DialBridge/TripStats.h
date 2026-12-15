// 利用连续有效的速度样本估算本次行驶距离、均速和峰值。
// 此距离是屏板计算值，不是车辆总里程或剩余续航。
// 只统计实际收到的有效时间段；失联期间的行驶无法准确补算。
#pragma once
#include "Cluster.h"
#include <algorithm>
struct TripStats {
  // weighted：速度乘时间的积分和，单位 km/h×ms。
  // duration：有效积分总毫秒。
  // previous：前一速度样本，NAN 无效。
  // peak：本次最大速度，-1 表示尚无有效样本。
  double weighted = 0, duration = 0, previous = NAN, peak = -1;
  // at：前一速度样本的毫秒时间，使用无符号差计算间隔。
  uint32_t at = 0;
  // 保留当前 P4 的累计值，但不估算无线中断期间的距离。
  // 中断相邻速度采样之间的积分连续性。
  // 约定：保留本次总距离，但断连间隔不推算车辆行驶。
  void interruptSampling() {
    previous = NAN;
  }
  // 用有效速度样本更新距离、平均速度和峰值。
  // 约定：speed 为 km/h，now 为毫秒。
  // 只积分不超过五秒的连续区间。
  void update(cluster::Readings &v, double speed, uint32_t now) {
    // 此处只检查数值是否有限；速度编码、范围和倒车修正由上游完成。
    // 传入的是速度大小，所以倒车也增加本次行驶距离，而不是扣减距离。
    const bool valid = std::isfinite(speed);
    // 大字显示可以四舍五入，但距离积分仍使用未取整的速度。
    // 否则低速挪车时容易因为显示为零而丢失实际行驶距离。
    v.speed = valid ? lround(speed) : -1;
    v.moving = valid && speed > 0;
    if (valid) {
      peak = std::max(peak, speed);
      uint32_t dt = now - at;
      // 用相邻速度的平均值做梯形积分。
      // 长间隔不补算，防止断连后的虚假里程。
      if (std::isfinite(previous) && dt > 0 && dt <= 5000) {
        // 用前后两个速度的平均值乘间隔，近似这段时间的速度积分。
        // 积分量单位是千米每小时乘毫秒；后面除以三十六万得到十分之一千米。
        weighted += (previous + speed) * 0.5 * dt;
        duration += dt;
      }
    }
    // 无效样本也覆盖前值，主动打断连续性，不能跨越未知区间积分。
    // 恢复后的第一个有效样本只建立起点，第二个有效样本才可能形成积分区间。
    previous = speed;
    at = now;
    v.peak = peak >= 0 ? lround(peak) : -1;
    v.distanceTenthsKm = peak >= 0 ? lround(weighted / 360000.0) : -1; // 将 km/h×ms 换算为 0.1km。
    // 均速只除以有效积分时间，不包含失联和被拒绝的长间隔。
    // 尚无积分区间时显示未知，避免除零以及误显示为停车均速。
    v.average = duration > 0 ? lround(weighted / duration) : -1;
  }
};
