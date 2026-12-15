// 负责主仪表和胎压页的布局、数据更新及数字和道路动画。
// 车辆数据与绘图对象分开保存；普通读数变化尽量复用已有控件。
// 翻屏期间新旧页面同时存在，因此图片描述符和动画状态需要分组管理。
#pragma once
#include <lvgl.h>
#include <cmath>
#include <algorithm>
#include <cstdio>
#include "Artwork.h"
#include "RearView.h"
#include "TireArt.h"
#include "RuntimePolicy.h"
namespace cluster {
// skin：皮肤索引 0..2。
// mint：当前强调色，名字沿用初版薄荷色。
// white：主文字色。
// gray：次要文字及单色图标色，均为 RGB 十六进制。
static int skin = 0;
static unsigned mint = 0x74edcb;
constexpr unsigned white = 0xf4f7f8, gray = 0xa7b6bb;
// 首页功率条与胎压页下弧共用深灰底轨，前电机上弧继续跟随皮肤。
constexpr unsigned rearPowerTrack = 0x24282d;
// 两页都用浅灰表示驱动，绿色表示动能回收，零功率只画底轨。
static constexpr unsigned rearPowerColor(bool regenerating) {
  return regenerating ? 0x31df59 : 0x697a84;
}
struct Readings {
  // speed：速度 km/h。
  // distanceTenthsKm：本次距离 0.1km
  // soc：车辆电量百分比。
  // peak：最高速度。
  // average：时间加权平均速度
  // 这些整数的 -1 均表示未知。
  int speed = -1, distanceTenthsKm = -1, soc = -1, peak = -1, average = -1;
  // torque：方向盘扭矩 N·m。
  // high/low：电池最高/最低摄氏温度
  // outside：车外摄氏温度，NAN 未知。
  double torque = NAN, high = NAN, low = NAN, outside = NAN;
  // gear：P/R/N/D 挡位，0 表示未知。
  char gear = 0;
  // ap/noa：辅助驾驶状态，-1 未知，0 未激活，1 激活。
  int ap = -1, noa = -1;
  // clock：借用的时间文本，渲染期间必须保持有效。
  const char *clock = "--:--";
  // moving：有有效且大于零的速度。D 挡停车也保留车尾视图。
  bool moving = false;
  // fsd：有效辅助驾驶状态是否为 FSD。
  bool fsd = false;
  int rangeKm = -1; // 车端预计剩余续航，未知时保留占位符。
  int pressure[4] = {-1, -1, -1, -1}; // 左前、右前、左后、右后，单位毫巴。
  float frontKw = NAN, rearKw = NAN; // 前后电机功率，单位千瓦。未收到时不显示数值。
  uint32_t energySampledAt = 0; // 扩展遥测原始采样时刻，不能随车速刷新。
  bool energySampled = false; // 开机零毫秒也可能采样，单独保存是否有批次。
  uint8_t blindMask = 0; // 左右盲区共用扩展数据的原始采样时刻，但使用更短的有效期。

  // 车速和胎压的轮询频率不同。扩展遥测超时只清除本组数值，保留其他有效车辆信息。
  bool expireEnergy(uint32_t now) {
    if (!energySampled || !runtimePolicy::vehicleExpired(energySampledAt, now))
      return false;
    energySampled = false;
    blindMask = 0;
    soc = rangeKm = -1;
    frontKw = rearKw = NAN;
    for (auto &wheel : pressure) wheel = -1;
    return true;
  }
};
// 提供模拟器使用的固定车辆样本。
// 约定：trip 选择示例仪表页的数据。
// 不代表实车接口读数。
inline Readings sample(bool trip) {
  return {trip ? 102 : 31,          124, 72, 104, 88, .69, 25.4, 23.8, 10.1, 'D', true, false,
          trip ? "15:45" : "15:43", true, false, 331, {2860, 2890, 2920, 2900}, 12.5f, 28.0f};
}
// pageRoot：正在构建的新屏根对象。
// 空指针表示使用活动屏幕。
static lv_obj_t *pageRoot = nullptr;
// 取得当前正在构建的页面根对象。
// 约定：翻屏时优先返回新页面，其他时候使用 LVGL 活动屏。
static lv_obj_t *canvas() {
  return pageRoot ? pageRoot : lv_scr_act();
}
// bank：当前使用的双缓存组索引 0 或 1，翻屏时切换。
static unsigned bank = 0;
// images：两组各 18 个静态图片描述符，保证旧页动画期间资源描述仍有效。
static lv_img_dsc_t images[2][18];
// imageCount：本页已使用的图片描述符数。
// 重建画面时归零。
static int imageCount;

// 用屏幕绝对中心坐标定位控件。
// 约定：x/y 单位为像素。
// 内部换算为相对 233,233 的偏移。
static void place(lv_obj_t *obj, int x, int y) {
  lv_obj_align(obj, LV_ALIGN_CENTER, x - 233, y - 233);
}
// 创建带字体和颜色的文字控件。
// 约定：字符串会交给 LVGL 复制。
// 返回对象由所属页面负责释放。
static lv_obj_t *label(const char *s, int x, int y, const lv_font_t *font, unsigned color = white) {
  auto obj = lv_label_create(canvas());
  lv_label_set_text(obj, s);
  lv_obj_set_style_text_font(obj, font, 0);
  lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
  place(obj, x, y);
  return obj;
}
// 把静态图像资源放到当前画布。
// 约定：使用当前缓存组的描述符。
// 每页必须限制在 18 个描述符以内。
static void art(const uint8_t *data, int w, int h, int x, int y, bool rgb = false, unsigned color = gray) {
  auto &d = images[bank][imageCount++];
  d = {};
  d.header.w = w;
  d.header.h = h;
  d.header.cf = rgb ? LV_IMG_CF_TRUE_COLOR : LV_IMG_CF_ALPHA_8BIT;
  d.data = data;
  d.data_size = w * h * (rgb ? 2 : 1);
  auto obj = lv_img_create(canvas());
  lv_img_set_src(obj, &d);
  if (!rgb) {
    lv_obj_set_style_img_recolor(obj, lv_color_hex(color), 0);
    lv_obj_set_style_img_recolor_opa(obj, LV_OPA_COVER, 0);
  }
  place(obj, x, y);
}
// 创建不响应输入的仪表背景弧。
// 约定：角度单位为度。
// 调用者传入直径、线宽和颜色。
static lv_obj_t *ring(int size, int width, int start, int end, unsigned color) {
  auto a = lv_arc_create(canvas());
  lv_obj_remove_style_all(a);
  lv_obj_set_size(a, size, size);
  lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
  lv_obj_set_style_arc_color(a, lv_color_hex(color), LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
  lv_arc_set_bg_angles(a, start, end);
  lv_obj_set_style_arc_opa(a, LV_OPA_TRANSP, LV_PART_INDICATOR);
  place(a, 233, 227);
  return a;
}
// 遥测重画时保留动画进度。
// 每页独立保存道路运动相位。
struct Motion {
  // root：动画所属画布，变更时必须重置旧进度。
  lv_obj_t *root = nullptr;
  // value：速度目标。
  // previous：前一速度
  // -1 表示未知。
  int value = -1, previous = -1;
  bool trip = false;
  // began：数字变化开始毫秒。
  // roadTick：上次道路绘制毫秒。
  uint32_t began = 0, roadTick = 0;
  // phase：道路虚线周期相位。
  // rate：每秒相位变化量。
  float phase = 0, rate = 0;
};
// motion：每个页面组独立的速度滚动和道路相位，避免翻屏时相互覆盖。
static Motion motion[2];
// 重置当前页面组的数字和道路动画状态。
// 约定：页面切换后不沿用另一个页面的旧数值或相位时间。
static void resetMotion() {
  motion[bank] = Motion{};
  motion[bank].roadTick = lv_tick_get();
}
// 把动画回调值应用为数字对象的纵坐标。
// 约定：obj 是数字图像。
// 由 LVGL 动画生命周期保证对象有效。
static void rollY(void *obj, int32_t y) {
  lv_obj_set_y((lv_obj_t *)obj, y);
}
// 创建并继续播放一个滚动数字。
// 约定：elapsed 为本次变化已过去的毫秒。
// 只播放剩余时间。
static void addDigit(lv_obj_t *clip, int digit, int from, int to, uint32_t elapsed) {
  static lv_img_dsc_t glyphs[10]{};
  auto &g = glyphs[digit];
  g.header.cf = LV_IMG_CF_ALPHA_8BIT;
  g.header.w = 69;
  g.header.h = 105;
  g.data = digits[digit];
  g.data_size = 69 * 105;
  auto obj = lv_img_create(clip);
  lv_img_set_src(obj, &g);
  lv_obj_set_style_img_recolor(obj, lv_color_hex(white), 0);
  lv_obj_set_style_img_recolor_opa(obj, LV_OPA_COVER, 0);
  float remaining = 1 - elapsed / 200.0f;
  int y = to + lroundf((from - to) * remaining * remaining * remaining);
  lv_obj_set_y(obj, y);
  if (y != to) {
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_exec_cb(&a, rollY);
    lv_anim_set_values(&a, y, to);
    lv_anim_set_time(&a, 200 - elapsed);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
  }
}
// 绘制并按位滚动速度数字。
// 约定：负速度值表示未知。
// 目标改变时保存上次值，刷新不会重启动画。
static void drawSpeed(bool trip, int value, int start, int sy, const char *text, int count) {
  auto &m = motion[bank];
  uint32_t now = lv_tick_get();
  if (m.root != canvas() || m.trip != trip) {
    resetMotion();
    m.root = canvas();
    m.trip = trip;
  }
  if (value != m.value) {
    m.previous = m.value;
    m.value = value;
    m.began = now;
  }
  if (value < 0) {
    label("--", start + 32, sy, &lv_font_montserrat_30);
    return;
  }
  uint32_t elapsed = std::min<uint32_t>(200, now - m.began);
  int divisor = 1;
  for (int i = count - 1; i >= 0; i--, divisor *= 10) {
    int digit = text[i] - '0', x = start + 32 + i * 60;
    int old = m.previous >= divisor || (i == count - 1 && m.previous == 0) ? (m.previous / divisor) % 10 : -1;
    if (elapsed == 200 || m.previous < 0 || old == digit) {
      art(digits[digit], 69, 105, x, sy, false, white);
      continue;
    }
    auto clip = lv_obj_create(canvas());
    lv_obj_remove_style_all(clip);
    lv_obj_clear_flag(clip, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(clip, 69, 105);
    place(clip, x, sy);
    int direction = value > m.previous ? 1 : -1;
    if (old >= 0)
      addDigit(clip, old, 0, -direction * 105, elapsed);
    addDigit(clip, digit, direction * 105, 0, elapsed);
  }
}
// 通知 LVGL 重新绘制道路区域。
// 约定：不直接改变车速。
// 绘图回调根据真实经过时间推进相位。
static void roadTick(void *obj, int32_t) {
  // 缓存翻屏可能暂时保留旧页面；不可见道路无需继续提交无效刷新。
  if (lv_obj_is_visible((lv_obj_t *)obj))
    lv_obj_invalidate((lv_obj_t *)obj);
}
// 绘制带透视和运动相位的虚线车道。
// 约定：事件数据指向对应页面的 Motion，避免翻屏两页共享动画进度。
static void drawDashes(lv_event_t *event) {
  auto &m = *(Motion *)lv_event_get_user_data(event);
  uint32_t now = lv_tick_get();
  // 恢复可见时最多推进一百毫秒，避免后台停留时间导致车道相位突然跳变。
  m.phase = fmodf(m.phase + std::min<uint32_t>(now - m.roadTick, 100) * m.rate / 1000, 1.0f);
  m.roadTick = now;
  lv_area_t area;
  lv_obj_get_coords(lv_event_get_target(event), &area);
  auto ctx = lv_event_get_draw_ctx(event);
  for (int side = 0; side < 2; side++) {
    for (int i = -1; i < 3; i++) {
      float u = std::max(0.f, (i + m.phase) / 3), end = std::min(1.f, (i + m.phase + 0.51f) / 3);
      if (end <= u)
        continue;
      // 局部 point 将远近参数转换为道路透视坐标，参数越大越靠近观察者。
      auto point = [&](float t) {
        float z = powf(t, 1.65f);
        return lv_point_t{(lv_coord_t)(area.x1 + lroundf(side ? 156 + 48 * z : 79 - 44 * z)),
                          (lv_coord_t)(area.y1 + 15 + lroundf((side ? 34 : 29) * z))};
      };
      auto a = point(u), b = point(end);
      lv_draw_line_dsc_t line;
      lv_draw_line_dsc_init(&line);
      line.width = 1 + lroundf(2 * end);
      line.color = lv_color_make(152 + 100 * end, 45 + 40 * end, 55);
      lv_draw_line(ctx, &line, &a, &b);
    }
  }
}
// 每个屏幕组各有一份缓存，使退出页在翻屏过程中仍然有效。
struct Widgets {
  lv_obj_t *plate = nullptr, *sweep = nullptr, *speedObjects[4]{}, *car = nullptr;
  lv_obj_t *clock = nullptr, *distance = nullptr, *soc = nullptr, *torque = nullptr, *gear[4]{};
  lv_obj_t *pressure[4]{}, *motor[2]{}, *powerArc[2]{}, *assistIcon[2]{}, *assistText[2]{};
  int skin = -1, speed = -2, speedCount = 0;
  // 当前页面的车辆电量，负一表示未知，负二表示首次绘制。
  int charge = -2;
  // 主仪表水平功率条，正负像素分别表示驱动与回收。每个翻页缓存独立持有。
  lv_obj_t *rearBar = nullptr;
  // 保存上次绘制的有符号像素数。负数表示回收，绝对值决定填充宽度。
  int rearPixels = 0;
  bool trip = false;
  char selectedGear = '?';
  int assist[2] = {-2, -2};
};
// widgets：每个页面组的控件指针缓存。
// 控件本身由 LVGL 页面释放。
static Widgets widgets[2];

// 主仪表与极简页共用阈值。无数据时使用灰色，不能当作车辆电量耗尽。
static constexpr unsigned chargeRgb(int soc) {
  return soc < 0 || soc > 100 ? gray : soc <= 5 ? 0xff4045 : soc <= 20 ? 0xffad20 : 0x31df59;
}
// 编译时检查两个分界点，防止把百分之五或百分之二十归到错误的颜色区间。
static_assert(chargeRgb(5) == 0xff4045 && chargeRgb(6) == 0xffad20 &&
              chargeRgb(20) == 0xffad20 && chargeRgb(21) == 0x31df59);

// 图标跟随底图移动，翻页时不能用屏幕固定坐标覆盖另一页。
static lv_area_t chargeArea(lv_obj_t *plate) {
  lv_area_t area;
  lv_obj_get_coords(plate, &area);
  area.x1 += 260;
  area.y1 += 77;
  area.x2 = area.x1 + 43;
  area.y2 = area.y1 + 27;
  return area;
}

// 在三种底图原有的闪电图案上绘制真实电量，不额外创建控件或位图。
static void drawCharge(lv_event_t *event) {
  auto ctx = lv_event_get_draw_ctx(event);
  const auto area = chargeArea(lv_event_get_target(event));
  if (!_lv_area_is_on(&area, ctx->clip_area)) return;
  const int soc = static_cast<Widgets *>(lv_event_get_user_data(event))->charge;
  lv_draw_rect_dsc_t brush;
  lv_draw_rect_dsc_init(&brush);
  brush.bg_opa = LV_OPA_COVER;
  // 把图标内部的相对坐标转换成当前页面坐标，所有矩形共用同一支画笔。
  auto box = [&](int x, int y, int width, int height, int radius, unsigned color) {
    lv_area_t bounds;
    lv_area_set(&bounds, area.x1+x, area.y1+y, area.x1+x+width-1, area.y1+y+height-1);
    brush.bg_color = lv_color_hex(color);
    brush.radius = radius;
    lv_draw_rect(ctx, &brush, &bounds);
  };
  // 先擦除底图的固定闪电，再依次绘制电池边框、触点和空心区域。
  box(0, 0, 44, 28, 0, 0);
  const unsigned outline = soc == 0 ? chargeRgb(0) : gray;
  box(2, 5, 34, 19, 5, outline);
  box(37, 11, 3, 7, 2, outline);
  box(4, 7, 30, 15, 3, 0);
  if (soc < 0) {
    // 电量未知时显示短横线，与电量为零时的红色空框区分。
    box(14, 13, 10, 3, 1, gray);
  } else if (soc > 0) {
    // 非零电量至少保留一列像素，只有满电时才完全填满。
    const int width = std::max(1, soc * 28 / 100);
    box(5, 8, width, 13, std::min(2, width / 2), chargeRgb(soc));
  }
}
// 在底图删除时清除控件缓存的存活标记。
// 约定：事件用户数据必须是所属 Widgets。
// 防止以后访问已释放的页面。
static void forgetPlate(lv_event_t *e) {
  static_cast<Widgets *>(lv_event_get_user_data(e))->plate = nullptr;
}
// 仅在内容改变时更新标签。
// 约定：减少不必要的内存操作与重绘。
// label 必须仍属于当前页面。
static void setText(lv_obj_t *label, const char *text) {
  if (strcmp(lv_label_get_text(label), text))
    lv_label_set_text(label, text);
}
// 胎压卡片和轮位标记只在创建页面时分配，后续直接更新文字。
static void tireTile(int x, int y, bool marker) {
  auto tile = lv_obj_create(canvas());
  lv_obj_remove_style_all(tile);
  lv_obj_clear_flag(tile, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(tile, marker ? 5 : 100, marker ? 28 : 78);
  lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(tile, lv_color_hex(marker ? mint : 0x0e191c), 0);
  lv_obj_set_style_radius(tile, marker ? 2 : 18, 0);
  if (!marker) {
    lv_obj_set_style_border_color(tile, lv_color_hex(0x243b3d), 0);
    lv_obj_set_style_border_width(tile, 1, 0);
  }
  place(tile, x, y);
}

// 车头朝上。四个独立标签始终按左前、右前、左后、右后的顺序绑定。
static void renderTires(Widgets &w, const Readings &v, bool create) {
  constexpr unsigned edge = 0x243b3d, dim = 0x97a9b3;
  if (create) {
    w.plate = ring(450, 3, 130, 230, edge);
    place(w.plate, 233, 233);
    lv_obj_add_event_cb(w.plate, forgetPlate, LV_EVENT_DELETE, &w);
    place(ring(450, 3, 310, 50, edge), 233, 233);
    art(carTop, 168, 252, 233, 233, true);
    lv_img_set_zoom(lv_obj_get_child(canvas(), -1), 222);
    for (int i = 0; i < 4; ++i) {
      const int side = i % 2 ? 1 : -1;
      const int x = 233 + side * 135;
      const int y = i < 2 ? 169 : 297;
      tireTile(x, y, false);
      tireTile(233 + side * 56, y, true);
      w.pressure[i] = label("", x, y - 8, &lv_font_montserrat_32);
      label("bar", x, y + 19, &lv_font_montserrat_16, dim);
    }
    for (int i = 0; i < 2; ++i) {
      const int y = i ? 396 : 70;
      art(i ? rearLabel : frontLabel, 76, 24, 233, y + (i ? 26 : -26), false, mint);
      w.motor[i] = label("", 233, y, &lv_font_montserrat_30);
      const int start = i ? 58 : 238;
      place(ring(451, 5, start, start + 64, i ? rearPowerTrack : edge), 233, 233);
      const int zero = i ? 122 : 238;
      w.powerArc[i] = ring(451, 5, zero, zero, mint);
      place(w.powerArc[i], 233, 233);
    }
  }
  // 未收到某个轮子的读数时只清空该轮，真实的零压仍应显示。
  char text[24];
  for (int i = 0; i < 4; ++i) {
    if (v.pressure[i] < 0)
      strcpy(text, "--");
    else
      snprintf(text, sizeof(text), "%.2f", v.pressure[i] / 1000.0);
    setText(w.pressure[i], text);
  }
  // 上下弧线用相同的显示比例，满弧为 200 千瓦，不代表电机额定功率。
  // 数字始终保留正负号，弧长只反映绝对值，缺失与零用不同文字区分。
  const float power[] = {v.frontKw, v.rearKw};
  for (int i = 0; i < 2; ++i) {
    const bool valid = std::isfinite(power[i]);
    if (valid)
      snprintf(text, sizeof(text), "%.1f kW", power[i]);
    else
      strcpy(text, "-- kW");
    setText(w.motor[i], text);
    auto arc = w.powerArc[i];
    if (!valid || power[i] == 0) {
      lv_obj_add_flag(arc, LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    // 两台电机使用相同量程，超出上限时只画满弧，不改变原始数值。
    const float magnitude = std::min(200.f, std::abs(power[i]));
    const int span = std::max(1, int(std::lround(magnitude * 64 / 200)));
    if (i == 1) {
      // 下半圆左端固定在一百二十二度，减少起始角才能向右增长。
      // 功率正负切换时即使长度不变也要换色，回收不改变增长方向。
      const auto color = lv_color_hex(rearPowerColor(power[i] < 0));
      if (lv_obj_get_style_arc_color(arc, LV_PART_MAIN).full != color.full)
        lv_obj_set_style_arc_color(arc, color, LV_PART_MAIN);
      if (lv_arc_get_bg_angle_start(arc) != 122 - span)
        lv_arc_set_bg_start_angle(arc, 122 - span);
    } else if (lv_arc_get_bg_angle_end(arc) != 238 + span) {
      lv_arc_set_bg_end_angle(arc, 238 + span);
    }
    lv_obj_clear_flag(arc, LV_OBJ_FLAG_HIDDEN);
  }
}
// 绘制主仪表车辆下方的功率条，两种方向的功率都从左端开始。
static void drawRearBar(lv_event_t *event) {
  const auto &w = *static_cast<Widgets *>(lv_event_get_user_data(event));
  lv_area_t area;
  lv_obj_get_coords(w.rearBar, &area);
  lv_draw_rect_dsc_t brush;
  lv_draw_rect_dsc_init(&brush);
  brush.bg_opa = LV_OPA_COVER;
  auto ctx = lv_event_get_draw_ctx(event);
  // 先遮住三套底图中原有的分隔线，再绘制圆角底轨。
  brush.bg_color = lv_color_black();
  lv_draw_rect(ctx, &brush, &area);
  area.x1 += 12;
  // 绘图区域包含两个端点，横向加二百七十九恰好覆盖二百八十个像素。
  area.x2 = area.x1 + 279;
  area.y1 += 2;
  area.y2 = area.y1 + 2;
  brush.radius = 2;
  // 空轨接近黑色，驱动段稍亮，动能回收使用绿色。
  brush.bg_color = lv_color_hex(rearPowerTrack);
  lv_draw_rect(ctx, &brush, &area);
  // 零功率或未知功率只显示空轨，不保留上一次的彩色进度。
  if (!w.rearPixels) return;
  area.x2 = area.x1 + std::abs(w.rearPixels) - 1;
  brush.bg_color = lv_color_hex(rearPowerColor(w.rearPixels < 0));
  lv_draw_rect(ctx, &brush, &area);
}

// 使用胎压页相同的二百千瓦量程。读数失效时立即清除旧进度，避免显示过时功率。
static void updateRearBar(Widgets &w, float kw) {
  int pixels = 0;
  if (std::isfinite(kw) && kw != 0) {
    const int width = std::max(1, int(std::lround(std::min(std::abs(kw), 200.f) * 280 / 200)));
    // 正负号只控制颜色。绘制时取绝对值，两种状态都向右延伸。
    pixels = kw < 0 ? -width : width;
  }
  // 长度和方向都没变化时跳过重绘，减少屏幕传输。
  if (pixels == w.rearPixels) return;
  w.rearPixels = pixels;
  lv_obj_invalidate(w.rearBar);
}

// 按页面复用已有控件，只有换页或换肤才重建。
static void render(bool trip, const Readings &v) {
  constexpr int arcStart = 164, span = 212;
  auto root = canvas();
  auto &w = widgets[bank];
  bool create = !w.plate || lv_obj_get_parent(w.plate) != root || w.trip != trip || w.skin != skin;
  if (create) {
    lv_obj_clean(root);
    w = Widgets{};
    w.trip = trip;
    w.skin = skin;
    imageCount = 0;
    resetMotion();
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(root, lv_color_black(), 0);
  }
  if (trip) {
    renderTires(w, v, create);
    return;
  }
  if (create) {
    static lv_img_dsc_t facesByBank[2];
    auto &face = facesByBank[bank];
    face.header.cf = LV_IMG_CF_INDEXED_8BIT;
    face.header.w = 466;
    face.header.h = 466;
    static const uint8_t *const faces[] = {mainFace, mainFaceRed, mainFaceAmber};
    lv_img_cache_invalidate_src(&face);
    face.data = faces[skin];
    face.data_size = sizeof(mainFace);
    auto plate = lv_img_create(root);
    lv_img_set_src(plate, &face);
    place(plate, 233, 233);
    w.plate = plate;
    lv_obj_add_event_cb(plate, forgetPlate, LV_EVENT_DELETE, &w);
    lv_obj_add_event_cb(plate, drawCharge, LV_EVENT_DRAW_POST, &w);
    ring(444, 10, arcStart, (arcStart + span) % 360, 0x202d3b);
    static lv_point_t points[21][2];
    for (int i = 0; i <= 20; ++i) {
      float angle = (arcStart + span * i / 20.0f) * 0.01745329252f;
      for (int j = 0; j < 2; ++j) {
        int radius = j ? 201 : (i % 5 == 0 ? 193 : 196);
        points[i][j] = {(lv_coord_t)lroundf(233 + radius * cosf(angle)),
                        (lv_coord_t)lroundf(227 + radius * sinf(angle))};
      }
      auto tick = lv_line_create(root);
      lv_line_set_points(tick, points[i], 2);
      lv_obj_set_style_line_width(tick, i % 5 == 0 ? 2 : 1, 0);
      lv_obj_set_style_line_color(tick, lv_color_hex(i % 5 == 0 ? white : gray), 0);
    }

    w.sweep = ring(444, 10, arcStart, arcStart, mint);
    w.clock = label("", 233, 406, &lv_font_montserrat_22);
    w.distance = label("", 197, 93, &lv_font_montserrat_22);
    w.soc = label("", 333, 93, &lv_font_montserrat_22);
    w.rearBar = lv_obj_create(root);
    lv_obj_remove_style_all(w.rearBar);
    lv_obj_clear_flag(w.rearBar, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    // 控件比可见线条稍大，用于遮住底图分隔线，换挡时只需切换显隐。
    lv_obj_set_size(w.rearBar, 305, 8);
    lv_obj_set_pos(w.rearBar, 81, 325);
    lv_obj_add_event_cb(w.rearBar, drawRearBar, LV_EVENT_DRAW_MAIN, &w);
    w.torque = label("", 151, 353, &lv_font_montserrat_18);
    for (int i = 0; i < 4; i++) {
      char g[] = {"PRND"[i], 0};
      w.gear[i] = label(g, 172 + 42 * i, 243, &lv_font_montserrat_22);
    }
    for (int i = 0; i < 2; i++) {
      art(i ? wheelPixels : lanePixels, 25, 23, i ? 322 : 231, 353, false, gray);
      w.assistIcon[i] = lv_obj_get_child(root, -1);
      w.assistText[i] = label("", i ? 361 : 263, 353, &lv_font_montserrat_18);
    }
  }
  char t[48];
  // 仅前进挡和倒挡覆盖底图原有的分隔线。与车速无关，临时失去挡位时也还原底图。
  if (v.gear == 'D' || v.gear == 'R') {
    updateRearBar(w, v.rearKw);
    if (lv_obj_has_flag(w.rearBar, LV_OBJ_FLAG_HIDDEN))
      lv_obj_clear_flag(w.rearBar, LV_OBJ_FLAG_HIDDEN);
  } else if (!lv_obj_has_flag(w.rearBar, LV_OBJ_FLAG_HIDDEN)) {
    lv_obj_add_flag(w.rearBar, LV_OBJ_FLAG_HIDDEN);
  }
  int speed = std::min(999, std::max(0, v.speed));
  if (w.speed != v.speed || motion[bank].value != v.speed) {
    for (int i = 0; i < w.speedCount; i++)
      lv_obj_del(w.speedObjects[i]);
    // 描述符槽位 0 和 1 留给固定的辅助驾驶图标。
    imageCount = 2;
    int first = lv_obj_get_child_cnt(root);
    snprintf(t, sizeof(t), "%d", speed);
    int count = strlen(t), start = 233 - (count * 60 + 58) / 2, sy = 171;
    drawSpeed(trip, v.speed, start, sy, t, count);
    label("km/h", start + count * 60 + 32, sy + 22, &lv_font_montserrat_22);
    w.speedCount = lv_obj_get_child_cnt(root) - first;
    for (int i = 0; i < w.speedCount; i++)
      w.speedObjects[i] = lv_obj_get_child(root, first + i);
    int sweep = std::min(200, speed) * span / 200;
    if (sweep) {
      lv_obj_clear_flag(w.sweep, LV_OBJ_FLAG_HIDDEN);
      lv_arc_set_bg_angles(w.sweep, arcStart, (arcStart + sweep) % 360);
    } else
      lv_obj_add_flag(w.sweep, LV_OBJ_FLAG_HIDDEN);
    w.speed = v.speed;
  }
  setText(w.clock, v.clock);
  if (v.rangeKm < 0)
    strcpy(t, "-- km");
  else
    snprintf(t, sizeof(t), "%d km", v.rangeKm);
  setText(w.distance, t);
  const int charge = v.soc >= 0 && v.soc <= 100 ? v.soc : -1;
  // 同一百分比无需重复刷新。首次绘制用单独的初始值，未知电量也能画出占位符。
  if (w.charge != charge) {
    w.charge = charge;
    const auto area = chargeArea(w.plate);
    // 只刷新电池图标占用的区域，避免每次电量更新都重绘整张表盘。
    lv_obj_invalidate_area(w.plate, &area);
  }
  if (charge < 0)
    strcpy(t, "--%");
  else
    snprintf(t, sizeof(t), "%d%%", v.soc);
  setText(w.soc, t);
  if (std::isfinite(v.torque))
    snprintf(t, sizeof(t), "%.2f Nm", v.torque);
  else
    strcpy(t, "-- Nm");
  setText(w.torque, t);
  if (w.selectedGear != v.gear) {
    w.selectedGear = v.gear;
    for (int i = 0; i < 4; i++) {
      auto o = w.gear[i];
      bool active = "PRND"[i] == v.gear;
      lv_obj_set_style_text_color(o, lv_color_hex(active ? mint : gray), 0);
      lv_obj_set_style_outline_width(o, active ? 1 : 0, 0);
      if (active) {
        lv_obj_set_style_outline_color(o, lv_color_hex(mint), 0);
        lv_obj_set_style_outline_pad(o, 4, 0);
        lv_obj_set_style_radius(o, 5, 0);
      }
    }
  }
  for (int i = 0; i < 2; i++) {
    int state = i ? (v.noa == 1 && v.fsd ? 2 : v.noa) : v.ap;
    if (state == w.assist[i])
      continue;
    w.assist[i] = state;
    auto color = lv_color_hex(state > 0 ? mint : gray);
    setText(w.assistText[i], i ? (state < 0    ? "NOA?"
                                  : state == 2 ? "FSD"
                                               : "NOA")
                               : (state < 0 ? "AP?" : "AP"));
    lv_obj_set_style_text_color(w.assistText[i], color, 0);
    lv_obj_set_style_img_recolor(w.assistIcon[i], color, 0);
  }
  auto &m = motion[bank];
  if (v.gear == 'D' || (v.moving && v.speed > 0)) {
    if (!w.car) {
      static lv_img_dsc_t rear{};
      rear.header.cf = LV_IMG_CF_INDEXED_8BIT;
      rear.header.w = 240;
      rear.header.h = 64;
      rear.data = rearViewPixels;
      rear.data_size = sizeof(rearViewPixels);
      w.car = lv_img_create(root);
      lv_img_set_src(w.car, &rear);
      place(w.car, 233, 297);
      lv_obj_add_event_cb(w.car, drawDashes, LV_EVENT_DRAW_POST, &m);
      // 车道图下缘与功率条相交，确保切入前进挡后功率条仍完整可见。
      lv_obj_move_foreground(w.rearBar);
    }
    // 停车或速度缺失时冻结当前相位，取消定时刷新。起步时复用原车图。
    if (v.speed <= 0) {
      if (m.rate > 0) {
        lv_anim_del(w.car, roadTick);
        m.rate = 0;
      }
      return;
    }
    if (m.rate == 0) {
      m.roadTick = lv_tick_get();
      lv_anim_t a;
      lv_anim_init(&a);
      lv_anim_set_var(&a, w.car);
      lv_anim_set_exec_cb(&a, roadTick);
      lv_anim_set_values(&a, 0, 25);
      lv_anim_set_time(&a, 1000);
      lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
      lv_anim_start(&a);
    }
    m.rate = std::min(3.5f, std::max(0.12f, speed / 32.f));
  } else if (w.car) {
    lv_obj_del(w.car);
    w.car = nullptr;
    m.phase = m.rate = 0;
  }
}
} // 命名空间结束
