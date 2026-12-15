// 负责车机扩展选项页的布局、点击和请求结果提示。
// 开关以完整点击触发，左右拖动留给页面切换。
// 显示值来自读回结果；用户期望值只用于验证，不能提前覆盖实际状态。
#pragma once
// 本文件在 quick 内包含。
// 页面通过画布拥有并释放 LVGL 控件。
namespace options {
#include "OptionsCaptions.h"
// 计算扩展选项卡片的中心横坐标。
// 约定：双列布局。
// i 为选项枚举索引。
constexpr int x(int i) {
  return 145 + (i % 2) * 176;
}
// 计算扩展选项开关的中心纵坐标。
// 约定：每两项一行。
// 绘制和点击判定共用此坐标。
constexpr int y(int i) {
  return 139 + (i / 2) * 86;
}
// cardWidth/cardHeight：选项卡片触摸区域宽高，单位像素。
// serviceY：维护按钮中心纵坐标。
constexpr int cardWidth = 166, cardHeight = 78, serviceY = 363;
// 构造提示文字的四位透明度图像描述符。
// 约定：pixels 数据静态存储。
// 函数不分配或复制资源。
constexpr lv_img_dsc_t noticeImage(const uint8_t *pixels, int width, int height) {
  lv_img_dsc_t image{};
  image.header.cf = LV_IMG_CF_ALPHA_4BIT;
  image.header.w = width;
  image.header.h = height;
  image.data_size = width * height / 2;
  image.data = pixels;
  return image;
}
#include "OptionFeedbackArt.h"
// track：开关背景。
// thumb：滑块圆点
// mark：未知/受限标记
// 每个选项各有一个。
// feedback：操作反馈文字。
// button：维护模式按钮
// 所有控件由当前页面释放。
static lv_obj_t *track[Count], *thumb[Count], *mark[Count], *feedback, *button;
// 这些字段归 UI 管理。
// 只有待处理请求编号同时被 BLE 任务读取。
// pendingId：当前待完成请求编号，UI 写、BLE 读。
// 0 表示无请求。
static std::atomic<uint32_t> pendingId{0};
// nextId：下一个单调递增请求编号。
// displayedId：当前提示对应的编号。
static uint32_t nextId = 0, displayedId = 0;
// sentAt：本地提交时的 LVGL 毫秒计数，用于 UI 超时。
static uint32_t sentAt = 0;
// localNotice：尚未收到后台结果时的本地提示枚举。
static OptionNotice localNotice = OptionNotice::None;
// localSince：本地提示开始时刻，决定何时清除临时提示。
static uint32_t localSince = 0;
static void refreshNotice();
// 清除 UI 正在等待的扩展选项请求。
// 约定：离开页面后旧回复不应再显示。
// 这不是撤销已执行的车端写入。
static void cancelRequest() {
  pendingId = 0;
  displayedId = 0;
  localNotice = OptionNotice::None;
}
// 显示本地拒绝或不可用原因。
// 约定：使用 LVGL 毫秒计时供提示自动消失。
// 不发送 BLE。
static void explain(OptionNotice reason) {
  localNotice = reason;
  localSince = lv_tick_get();
  refreshNotice();
}
// 判断请求编号是否仍是当前等待项。
// 约定：编号零表示没有请求，不能匹配为有效操作。
static bool isPending(uint32_t id) {
  return id != 0 && pendingId.load() == id;
}
// 为一次点击分配编号并尝试排队。
// 约定：同时只允许一项待处理。
// 排队失败回到可再次操作状态。
static void submit(int index, bool desired) {
  if (pendingId.load()) {
    refreshNotice();
    return;
  }
  if (!toggleP4) {
    explain(OptionNotice::Unavailable);
    return;
  }
  localNotice = OptionNotice::None;
  if (++nextId == 0)
    ++nextId;
  displayedId = nextId;
  sentAt = lv_tick_get();
  pendingId = nextId;
  if (toggleP4(index, desired)) {
    refreshNotice();
  } else {
    cancelRequest();
    explain(OptionNotice::Busy);
  }
}
// 清理超过十二秒仍未完成的 UI 请求。
// 约定：显示未确认，而不是根据目标值伪造成功。
static void expirePending() {
  if (pendingId.load() && lv_tick_elaps(sentAt) >= 12000) {
    cancelRequest();
    explain(OptionNotice::Unconfirmed);
  } else if (localNotice != OptionNotice::None && lv_tick_elaps(localSince) >= 4000) {
    localNotice = OptionNotice::None;
    refreshNotice();
  }
}
// 绘制三页共用的分页指示点。
// 约定：page 为 0..2，所有页面统一中心高度 432 像素。
static void dots(int page) {
  for (int i = 0; i < 3; ++i) {
    unsigned color = i == page ? palette[state.skin] : 0x626c6a;
    box(215 + 18 * i, 432, 8, 8, color, color, 4);
  }
}
// 检查界面是否允许发起维护模式操作。
// 约定：必须信任当前设备、处于 P 挡且没有待处理请求。
static bool canService() {
  return telemetry.trusted && telemetry.online && telemetry.vehicle.gear == 'P';
}
// 选择并刷新当前请求的反馈文字。
// 约定：只接受编号匹配的后台回复，避免旧操作覆盖新提示。
static void refreshNotice() {
  using N = OptionNotice;
  bool matched = displayedId && telemetry.optionReplyId == displayedId && telemetry.optionNotice != N::None;
  if (matched && telemetry.optionNotice != N::Verifying)
    pendingId = 0;
  N shown = localNotice;
  if (shown == N::None) {
    shown = matched              ? telemetry.optionNotice
            : pendingId.load()   ? N::Pending
            : !telemetry.trusted ? N::Trust
            : !canService()      ? N::Park
                                 : N::None;
  }
  auto art = noticeArt(shown);
  if (art) {
    lv_img_set_src(feedback, art);
    cluster::place(feedback, 233, 403);
    lv_obj_clear_flag(feedback, LV_OBJ_FLAG_HIDDEN);
  } else
    lv_obj_add_flag(feedback, LV_OBJ_FLAG_HIDDEN);
}
// 把读回的六个开关状态应用到控件。
// 约定：未知与受限状态有独立标识。
// 颜色跟随皮肤。
static void refresh() {
  const unsigned accent = palette[state.skin];
  for (int i = 0; i < Count; ++i) {
    int value = telemetry.options[i];
    unsigned color = value == 1 ? accent : value == 0 ? 0x414344 : 0x262a2b;
    lv_obj_set_style_bg_color(track[i], lv_color_hex(color), 0);
    lv_obj_set_style_border_color(track[i], lv_color_hex(color), 0);
    const bool restricted = offOnly(i) && value == 0;
    if (value < 0 || restricted) {
      lv_label_set_text_static(mark[i], restricted ? "OFF" : "?");
      lv_obj_add_flag(thumb[i], LV_OBJ_FLAG_HIDDEN);
      lv_obj_clear_flag(mark[i], LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(mark[i], LV_OBJ_FLAG_HIDDEN);
      lv_obj_clear_flag(thumb[i], LV_OBJ_FLAG_HIDDEN);
      cluster::place(thumb[i], x(i) + (value ? 16 : -16), y(i));
    }
  }
  lv_obj_set_style_border_color(button, lv_color_hex(canService() ? accent : 0x505658), 0);
  refreshNotice();
}
// 创建六个选项、维护按钮和分页点。
// 约定：控件归当前画布管理。
// 后续状态变化用 refresh 增量更新。
static void draw() {
  const unsigned accent = palette[state.skin];
  const Caption *names[Count] = {&heat, &summon, &restart, &monitor, &strobe, &smartShift};
  for (int i = 0; i < Count; ++i) {
    box(x(i), y(i) - 16, cardWidth, cardHeight, 0x141414, 0x343331, 15);
    caption(*names[i], x(i), y(i) - 36);
    track[i] = box(x(i), y(i), 62, 28, 0, 0, 14);
    thumb[i] = box(x(i), y(i), 22, 22, cluster::white, cluster::white, 11);
    mark[i] = cluster::label("?", x(i), y(i), &lv_font_montserrat_16);
  }
  button = box(233, serviceY, 226, 38, 0x101313, accent, 19);
  lv_obj_set_style_bg_color(button, lv_color_mix(lv_color_hex(accent), lv_color_hex(0x101313), 18), 0);
  caption(service, 233, serviceY);
  feedback = lv_img_create(cluster::canvas());
  lv_obj_set_style_img_recolor(feedback, lv_color_hex(cluster::white), 0);
  lv_obj_set_style_img_recolor_opa(feedback, LV_OPA_COVER, 0);
  dots(true);
  refresh();
}
// 校验一次完整点击并发起对应选项请求。
// 约定：起点和终点必须在同一卡片内。
// 拖动由上层手势识别排除。
static void tap(int sx, int sy, int endX, int endY) {
  for (int i = 0; i < Count; ++i) {
    const int cx = x(i), cy = y(i) - 16;
    if (abs(sx - cx) > cardWidth / 2 || abs(sy - cy) > cardHeight / 2 || abs(endX - cx) > cardWidth / 2 ||
        abs(endY - cy) > cardHeight / 2)
      continue;
    if (pendingId.load()) {
      refreshNotice();
      return;
    }
    if (!telemetry.trusted) {
      explain(OptionNotice::Trust);
      return;
    }
    if (telemetry.options[i] < 0) {
      explain(OptionNotice::Unknown);
      return;
    }
    const bool desired = !telemetry.options[i];
    // 这些覆盖选项在当前固件中只允许关闭，以恢复原厂保护。
    // 这是本地策略，不是接口能力判断。
    if (offOnly(i) && desired) {
      explain(OptionNotice::OffOnly);
    } else
      submit(actionBase + i, desired);
    return;
  }
  if (abs(sx - 233) <= 113 && abs(sy - serviceY) <= 19 && abs(endX - 233) <= 113 &&
      abs(endY - serviceY) <= 19) {
    if (canService())
      submit(serviceAction, true);
  }
}
} // 命名空间结束
