#pragma once
#include <algorithm>
#include <lvgl.h>

// 半屏提示仅由界面线程驱动。位零代表左侧，位一代表右侧。
namespace edgeLight {
constexpr uint8_t left = 1, right = 2;
constexpr int half = 233; // 圆屏直径 466 像素，左右在中心线分界。
static lv_obj_t *layer = nullptr; // 由当前页面持有，页面删除时清空。
static uint8_t sides = 0, opacity = 0; // 上一次实际绘出的方向与亮度。
static uint32_t began = 0, lastFrame = 0; // 用无符号时间差兼容毫秒计数回绕。

// 只绘制刷新区域内的列，使用整型二次衰减，不分配整屏位图。
static void paint(lv_event_t *event) {
  if (!sides || !opacity) return;
  auto ctx = lv_event_get_draw_ctx(event);
  lv_area_t bounds;
  lv_obj_get_coords(lv_event_get_target(event), &bounds);
  lv_draw_rect_dsc_t brush;
  lv_draw_rect_dsc_init(&brush);
  brush.bg_color = lv_color_hex(0xff0b19);
  const int first = std::max<int>(bounds.x1, ctx->clip_area->x1);
  const int last = std::min<int>(bounds.x2, ctx->clip_area->x2);
  for (int x = first; x <= last; ++x) {
    const int local = x - bounds.x1;
    const bool isLeft = local < half;
    if (!(sides & (isLeft ? left : right))) continue;
    const int distance = isLeft ? half - local : local - half + 1;
    brush.bg_opa = uint32_t(opacity) * distance * distance / (half * half);
    if (brush.bg_opa < 2) continue;
    lv_area_t strip = {lv_coord_t(x), bounds.y1, lv_coord_t(x), bounds.y2};
    lv_draw_rect(ctx, &brush, &strip);
  }
}

// 翻页期间旧页面和新页面可能同时存在，旧页面释放不能清除新页面的引用。
static void deleted(lv_event_t *event) {
  if (lv_event_get_target(event) == layer) {
    layer = nullptr;
    sides = opacity = 0;
  }
}

// 没有提示时不创建对象，不启动定时器。变化时把刚熄灭的一侧也纳入重绘。
static void update(lv_obj_t *root, uint8_t mask, uint32_t now) {
  mask &= left | right;
  if (layer && lv_obj_get_parent(layer) != root) {
    lv_obj_del(layer);
  }
  if (!mask && !sides) return;
  if (!layer) {
    layer = lv_obj_create(root);
    lv_obj_remove_style_all(layer);
    lv_obj_clear_flag(layer, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(layer, half * 2, half * 2);
    lv_obj_center(layer);
    lv_obj_add_event_cb(layer, paint, LV_EVENT_DRAW_MAIN, nullptr);
    lv_obj_add_event_cb(layer, deleted, LV_EVENT_DELETE, nullptr);
  }
  if (mask == sides && uint32_t(now - lastFrame) < 50) return;
  if (!sides) began = now;
  lastFrame = now;
  const uint8_t dirty = sides | mask;
  sides = mask;
  // 从亮峰开始，短时信号也能立即显示。每秒一个周期，每秒最多二十帧。
  const int angle = (uint32_t(now - began) % 1000) * 360 / 1000;
  opacity = mask ? (32768 + int(lv_trigo_sin(angle + 90))) * 109 / 32768 : 0;
  lv_area_t area;
  lv_obj_get_coords(layer, &area);
  if (dirty == left) area.x2 = area.x1 + half - 1;
  if (dirty == right) area.x1 += half;
  lv_obj_invalidate_area(layer, &area);
}
} // 半屏提示
