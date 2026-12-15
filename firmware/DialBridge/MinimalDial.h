// 负责极简仪表盘，包括指针、速度数字、挡位和车辆电量弧。
// 停车挡和空挡显示大字母，前进挡和倒挡才显示速度及单位。
// 动画只平滑显示变化，不修改用于统计的车辆原始读数。
#pragma once
#include "Cluster.h"
#include "GearLetters.h"
namespace minimal {
// panel：极简页根容器。
// number：大字绘图区
// needle：速度指针。
// battery：车机电量弧。
// percent：电量文字
// unit：km/h 标签
// 这些对象由 panel 释放。
static lv_obj_t *panel, *number, *needle, *battery, *percent, *unit;
// shownGear：当前已显示的挡位。
// 零表示未知，不默认成 P 挡。
static char shownGear;
// letter：P 与 N 两个静态字形的图片描述符。
static lv_img_dsc_t letter[2];
// 判断挡位是否应显示速度而非大字挡位。
// 约定：只有 D 和 R 返回 true。
// P/N 使用字母显示。
static bool showSpeed(char gear) {
  return gear == 'D' || gear == 'R';
}
// ends：指针线的两个相对坐标。
// 必须保持存活供 LVGL 引用。
static lv_point_t ends[2];
#include "DialDrawing.h"
// target：目标速度，-2 未初始化。
// previous：上次速度，-1 未知
// shownSoc：已显示电量，-2 未初始化。
// angle10：当前指针角度，单位 0.1 度。
// progress：数字动画进度 0..100。
static int target = -2, previous = -1, shownSoc = -2, angle10 = 1500, progress = 100;
// amber：极简表盘大字和电量的固定琥珀色。
static constexpr unsigned amber = 0xffbd08;
// glyph：数字 0..9 的静态字形描述符，引用闪存中的像素。
static lv_img_dsc_t glyph[10];
// 在极简表盘对象被删除时清空根指针。
// 约定：防止下一次遥测复用已经释放的控件。
static void deleted(lv_event_t *e) {
  if (lv_event_get_target(e) == panel)
    panel = nullptr;
}
// 创建极简表盘内的一条背景弧。
// 约定：返回对象归 panel 管理。
// 角度为度，尺寸为像素。
static lv_obj_t *arc(int diameter, int width, int from, int to, unsigned color, bool round) {
  auto obj = lv_arc_create(panel);
  lv_obj_remove_style_all(obj);
  lv_obj_set_size(obj, diameter, diameter);
  lv_obj_center(obj);
  lv_arc_set_bg_angles(obj, from, to);
  lv_obj_set_style_arc_color(obj, lv_color_hex(color), LV_PART_MAIN);
  lv_obj_set_style_arc_width(obj, width, LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(obj, round, LV_PART_MAIN);
  lv_obj_set_style_arc_opa(obj, LV_OPA_TRANSP, LV_PART_INDICATOR);
  return obj;
}
// 创建极简表盘的文字标签。
// 约定：按给定中心坐标定位。
// 页面删除时由 LVGL 自动释放。
static lv_obj_t *text(const char *value, int x, int y, const lv_font_t *font, unsigned color) {
  auto l = lv_label_create(panel);
  lv_label_set_text(l, value);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
  cluster::place(l, x, y);
  return l;
}
// 将十分之一度角度换算为指针两端坐标。
// 约定：调整局部脏矩形而不是刷新全屏。
// obj 为指针线对象。
static void positionNeedle(void *obj, int32_t a) {
  angle10 = a;
  float radians = a * 0.001745329252f, c = cosf(radians), s = sinf(radians);
  int x1 = lroundf(233 + 162 * c), y1 = lroundf(233 + 162 * s);
  int x2 = lroundf(233 + 218 * c), y2 = lroundf(233 + 218 * s);
  int left = std::min(x1, x2) - 4, top = std::min(y1, y2) - 4;
  ends[0] = {(lv_coord_t)(x1 - left), (lv_coord_t)(y1 - top)};
  ends[1] = {(lv_coord_t)(x2 - left), (lv_coord_t)(y2 - top)};
  auto line = (lv_obj_t *)obj;
  lv_obj_set_pos(line, left, top);
  lv_obj_set_size(line, abs(x2 - x1) + 9, abs(y2 - y1) + 9);

  lv_obj_invalidate(line);
}
// 更新数字滚动的百分比进度并请求重画。
// 约定：value 为 0 到 100。
// 绘图时才合成新旧数字。
static void roll(void *obj, int32_t value) {
  progress = value;
  lv_obj_invalidate((lv_obj_t *)obj);
}
// 启动对象属性的缓出动画。
// 约定：duration 为毫秒。
// cb 解释 from/to 的具体单位。
static void animate(lv_obj_t *obj, lv_anim_exec_xcb_t cb, int from, int to, int duration) {
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, obj);
  lv_anim_set_exec_cb(&a, cb);
  lv_anim_set_values(&a, from, to);
  lv_anim_set_time(&a, duration);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_start(&a);
}
// 绘制速度数字或 P/N 挡位大字。
// 约定：缺失速度不生成假数值。
// 新旧数字裁剪在同一绘图区内。
static void paintNumber(lv_event_t *e) {
  lv_area_t bounds;
  lv_obj_get_coords(lv_event_get_target(e), &bounds);
  auto ctx = lv_event_get_draw_ctx(e);
  lv_draw_img_dsc_t style;
  lv_draw_img_dsc_init(&style);
  style.recolor = lv_color_hex(amber);
  style.recolor_opa = LV_OPA_COVER;
  if (!showSpeed(shownGear)) {
    if (shownGear == 'P' || shownGear == 'N') {
      lv_area_t area = bounds;
      area.x1 += 60;
      area.x2 = area.x1 + 79;
      area.y1 += 8;
      area.y2 = area.y1 + 87;
      lv_draw_img(ctx, &style, &area, &letter[shownGear == 'N']);
    }
    return;
  }
  if (target < 0)
    return;
  // 局部 paint 在指定纵向偏移绘制一个字形，新旧数字的组合由外层决定。
  auto paint = [&](int digit, int x, int dy) {
    lv_area_t area = {(lv_coord_t)x, (lv_coord_t)(bounds.y1 + dy), (lv_coord_t)(x + 68),
                      (lv_coord_t)(bounds.y1 + dy + 104)};
    lv_draw_img(ctx, &style, &area, &glyph[digit]);
  };
  int count = target >= 100 ? 3 : target >= 10 ? 2 : 1;
  int left = (bounds.x1 + bounds.x2 + 1 - (69 + (count - 1) * 60)) / 2;
  int sign = target > previous ? 1 : -1;
  for (int i = count - 1, place = 1; i >= 0; i--, place *= 10) {
    int digit = (target / place) % 10;
    int old = (previous >= place || (place == 1 && previous == 0)) ? (previous / place) % 10 : -1;
    int x = left + 60 * i;
    if (previous < 0 || progress == 100 || digit == old) {
      paint(digit, x, 0);
      continue;
    }
    if (old >= 0)
      paint(old, x, -sign * progress * 105 / 100);
    paint(digit, x, sign * (100 - progress) * 105 / 100);
  }
}
// missing：缺失读数时显示的占位标签，避免把未知速度显示成零。
static lv_obj_t *missing;
// 创建极简表盘的静态控件和图片描述符。
// 约定：清理旧画布后只创建一次。
// 后续 update 复用对象。
static void create() {
  auto root = cluster::canvas();
  lv_obj_clean(root);
  panel = lv_obj_create(root);
  lv_obj_remove_style_all(panel);
  lv_obj_set_size(panel, 466, 466);
  lv_obj_center(panel);
  lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(panel, lv_color_hex(0x090909), 0);
  lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(panel, LV_RADIUS_CIRCLE, 0);
  lv_obj_add_event_cb(panel, deleted, LV_EVENT_DELETE, nullptr);
  arc(458, 71, 150, 30, 0x283239, false);
  auto scale = arc(458, 71, 338, 30, 0xb94b22, false);
  lv_obj_add_event_cb(scale, shadeScale, LV_EVENT_DRAW_POST, nullptr);
  for (int i = 0; i <= 10; i++) {
    float a = (159 + 22.2f * i) * 0.01745329252f;
    char s[4];
    snprintf(s, sizeof(s), "%d", i * 20);
    text(s, lroundf(233 + 194 * cosf(a)), lroundf(233 + 194 * sinf(a)), &lv_font_montserrat_22, 0xd9d9da);
  }
  needle = lv_obj_create(panel);
  lv_obj_remove_style_all(needle);
  lv_obj_add_event_cb(needle, drawNeedle, LV_EVENT_DRAW_MAIN, nullptr);
  for (int i = 0; i < 10; i++) {
    auto &g = glyph[i];
    g.header.cf = LV_IMG_CF_ALPHA_8BIT;
    g.header.w = 69;
    g.header.h = 105;
    g.data = digits[i];
    g.data_size = 69 * 105;
  }
  for (int i = 0; i < 2; i++) {
    auto &g = letter[i];
    g.header.cf = LV_IMG_CF_ALPHA_4BIT;
    g.header.w = 80;
    g.header.h = 88;
    g.data = i ? gearN : gearP;
    g.data_size = sizeof(gearP);
  }
  number = lv_obj_create(panel);
  lv_obj_remove_style_all(number);
  lv_obj_set_size(number, 200, 105);
  cluster::place(number, 233, 217);
  lv_obj_add_event_cb(number, paintNumber, LV_EVENT_DRAW_MAIN, nullptr);
  missing = text("--", 233, 217, &lv_font_montserrat_30, amber);
  // 固定单位左边缘，所有位数共用相同位置。三个轻微错开的笔画共用一份字体。
  unit = lv_obj_create(panel);
  lv_obj_remove_style_all(unit);
  lv_obj_set_size(unit, 68, 34);
  cluster::place(unit, 260, 290);
  lv_obj_clear_flag(unit, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(unit, drawUnit, LV_EVENT_DRAW_MAIN, nullptr);
  arc(435, 7, 42, 138, 0x383839, true);
  battery = lv_obj_create(panel);
  lv_obj_remove_style_all(battery);
  lv_obj_set_size(battery, 328, 84);
  lv_obj_set_pos(battery, 69, 370);
  lv_obj_add_event_cb(battery, drawProgress, LV_EVENT_DRAW_MAIN, nullptr);
  percent = text("--%", 233, 395, &lv_font_montserrat_22, cluster::white);
  target = shownSoc = -2;
  previous = -1;
  progress = 100;
  shownGear = '?';
}
// 把一份车辆读数应用到极简表盘。
// 约定：只对变化字段更新。
// 挡位切换会终止不再适用的数字动画。
static void update(const cluster::Readings &v) {
  if (!panel || lv_obj_get_parent(panel) != cluster::canvas())
    create();
  bool gearChanged = shownGear != v.gear;
  bool wasSpeed = showSpeed(shownGear);
  shownGear = v.gear;
  if (gearChanged) {
    if (showSpeed(shownGear))
      lv_obj_clear_flag(unit, LV_OBJ_FLAG_HIDDEN);
    else
      lv_obj_add_flag(unit, LV_OBJ_FLAG_HIDDEN);
    lv_anim_del(number, roll);
    progress = 100;
    cluster::place(number, 233, showSpeed(shownGear) ? 217 : 233);
    lv_obj_invalidate(number);
  }
  if (gearChanged || v.speed != target) {
    bool unavailable = showSpeed(shownGear) ? v.speed < 0 : (shownGear != 'P' && shownGear != 'N');
    if (unavailable)
      lv_obj_clear_flag(missing, LV_OBJ_FLAG_HIDDEN);
    else
      lv_obj_add_flag(missing, LV_OBJ_FLAG_HIDDEN);
  }
  if (v.speed != target) {
    previous = target;
    target = v.speed;
    lv_anim_del(number, roll);
    lv_anim_del(needle, positionNeedle);
    progress = 100;
    lv_obj_invalidate(number);
    if (target < 0) {
      lv_obj_add_flag(needle, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_clear_flag(needle, LV_OBJ_FLAG_HIDDEN);
      int to = 1590 + lroundf(std::min(target, 200) * 11.1f);
      if (previous < 0)
        positionNeedle(needle, to);
      else {
        if (wasSpeed && showSpeed(shownGear))
          animate(number, roll, 0, 100, 200);
        if (angle10 != to)
          animate(needle, positionNeedle, angle10, to, 230);
      }
    }
  }
  // 电量缺失时仅显示占位符，零电量仍明确显示百分之零。
  const int soc = v.soc >= 0 && v.soc <= 100 ? v.soc : -1;
  if (soc == shownSoc) return;
  shownSoc = soc;
  if (soc >= 0)
    lv_label_set_text_fmt(percent, "%d%%", soc);
  else
    lv_label_set_text(percent, "--%");
  if (soc <= 0) {
    lv_obj_add_flag(battery, LV_OBJ_FLAG_HIDDEN);
  } else {
    // 只有电量有效时才更新弧线颜色，和主仪表电池图标共用分界值。
    chargeArcColor = lv_color_hex(cluster::chargeRgb(soc));
    const float ratio = soc / 100.f;
    const float angle = (138.f-96.f*ratio)*0.01745329252f;
    endX = 214.f*cosf(angle);
    endY = 214.f*sinf(angle);
    lv_obj_clear_flag(battery, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(battery);
  }
}
} // 命名空间结束
