#pragma once
namespace permission {
#include "TrustCaptions.h"

// 请求提交后只等待蓝牙任务读回，不能把成功入队当成保存成功。
enum class Phase { Ready, Waiting, Failed };
static Phase phase = Phase::Ready;
// 授权开始时刻，用无符号减法兼容计时器回绕。
static uint32_t started = 0;

// 用与圆角按钮相同的胶囊轮廓判断按下与松开的位置。
static bool inside(int x, int y) {
  int dx = abs(x - 233) - 124, dy = y - 353;
  if (dx < 0)
    dx = 0;
  return dx * dx + dy * dy <= 36 * 36;
}

// 只有两个名额都用完才展示旧设备和新设备的对照。
static void render() {
  using namespace cluster;
  const bool full = telemetry.replaced[0];
  const bool pending = phase == Phase::Waiting;
  const bool error = phase == Phase::Failed;
  caption(full ? swap : shield, 233, 94, mint);
  caption(full ? change : title, 233, 183);
  char text[36];
  if (full)
    snprintf(text, sizeof(text), "%.5s  >  %.5s", telemetry.replaced + 12, telemetry.address + 12);
  else
    snprintf(text, sizeof(text), LV_SYMBOL_BLUETOOTH "  P4  %.5s", telemetry.address + 12);
  label(text, 233, 238, &lv_font_montserrat_30, mint);
  caption(error ? failed : full ? replace : hint, 233, 282, 0xb6c2c6);
  const unsigned fill = pending ? 0x667777 : mint;
  box(233, 353, 320, 72, fill, fill, 36);
  caption(pending ? saving : error ? retry : full ? confirm : accept, 233, 353, 0x071011);
}
}
