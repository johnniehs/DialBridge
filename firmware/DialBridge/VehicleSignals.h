// 将车机接口读数转换为界面可用的速度和辅助驾驶状态。
// 先校验范围、类型和新鲜度，再进行换算，避免异常码进入仪表和里程。
// 未知状态与关闭状态含义不同，调用方必须保留这个区别。
#pragma once
#include <cmath>
#include <cstdint>
namespace vehicleSignals {
// PARTY 速度采用 12 位偏移编码，0xfff 表示无效。
// 某些 P4 固件把带符号的百分之一速度序列化为 16 位无符号数。
// 校验并修正 P4 倒车速度的有符号编码。
// 约定：输出速度绝对值 km/h。
// 无效原始码或两种读数不一致返回 NAN。
inline double speedMagnitude(double reported, double raw) {
  if (!std::isfinite(reported))
    return NAN;
  if (std::isfinite(raw)) {
    if (raw < 0 || raw >= 4095 || floor(raw) != raw)
      return NAN;
    // 原始码先乘八再减四千，得到百分之一千米每小时的带符号值。
    // 例如倒车负值不能直接按无符号整数显示，否则会出现约六百五十五的假速度。
    double signedKph = (raw * 8 - 4000) / 100.0;
    // 兼容负倒车速度被旧固件当作 16 位无符号数输出的情况，但要求原始码与换算吻合。
    // 第一种比较匹配正常带符号读数；第二种匹配旧固件的无符号序列化结果。
    // 误差门槛只容纳百分之一精度的舍入，不能用它掩盖两份读数明显矛盾。
    if (fabs(reported - signedKph) < 0.011 ||
        (signedKph < 0 && fabs(reported - (655.36 + signedKph)) < 0.011))
      return fabs(signedKph);
    return NAN;
  }
  // 没有原始码时只能使用接口速度并限制范围。
  // 这里不对高位回绕值猜测修复；缺少独立证据时宁可显示未知。
  return reported >= -40 && reported <= 287.52 ? fabs(reported) : NAN;
}
// rx 是扭矩接收端帧计数。
// 每次连接重新建立计数基线。
struct TorqueActivity {
  // last：上次接收帧计数，-1 表示尚未建立基线。
  double last = -1;
  // changedAt：最近观察到计数增长的毫秒时间。
  uint32_t changedAt = 0;
  // active：计数曾有效增长且还未超时，才能认为扭矩数据新鲜。
  bool active = false;
  // 根据扭矩帧计数判断数据是否仍活跃。
  // 约定：计数回退或两秒未增长会失效。
  // 首个样本只建立基线。
  bool recent(double count, uint32_t now) {
    if (!std::isfinite(count) || count < 0 || count > UINT32_MAX || floor(count) != count) {
      *this = TorqueActivity{};
      return false;
    }
    // 收到相同计数只说明重复读取了同一状态，不能刷新扭矩的活跃时间。
    // 只有计数确实增长才证明接收端看到了新帧。
    if (last >= 0 && count > last) {
      active = true;
      changedAt = now;
    }
    if (count < last || now - changedAt > 2000)
      active = false;
    last = count;
    return active;
  }
};
// 把有效辅助驾驶枚举映射到 AP、NOA 和 FSD。
// 约定：未知或非整数状态保持 AP/NOA 为 -1，不误显示关闭。
inline void assist(double state, bool valid, int &ap, int &noa, bool &fsd) {
  // 每次先清空为未知，避免无效新样本仍显示上次辅助驾驶已启用。
  // 后续只有完整通过校验的枚举才会写入明确的开关状态。
  ap = noa = -1;
  fsd = false;
  if (!valid || !std::isfinite(state) || state < 0 || state > 6 || floor(state) != state)
    return;
  ap = (state == 3 || state == 4);
  noa = (state == 5 || state == 6);
  fsd = state == 6;
}
} // 命名空间结束
