// 负责启动、低电量及蓝牙连接遮挡画面。
// 遮挡存在时，仪表盘不能继续接收翻页或车机操作。
// 雷达只是连接过程的视觉反馈，不代表已经收到车机数据。
#pragma once
#include "BleOverlayArt.h"
// 本文件在 quick 命名空间内、控件辅助函数之后包含。
// Cover：dashboard 正常仪表、off 蓝牙关闭、search 搜索、login 登录、timeout 超时、startup 启动。
enum class Cover { dashboard, off, search, login, timeout, startup };
// connectTimeoutMs：等待连接的上限，20000 毫秒。
static constexpr uint32_t connectTimeoutMs = 20000;
// waiting：是否已经开始计时。
// expired：是否已经显示连接超时。
static bool waiting = false, expired = false;
// waitStarted：本次连接等待开始时的毫秒计数。
static uint32_t waitStarted = 0;
// booting：启动画面正在显示。
// firstBoot：没有保存设置的新机启动。
static bool booting = false, firstBoot = false;
// 判断是否处于低电量电池供电状态。
// 约定：未知电量不当作零电量。
// 连接外部电源时不阻止启动。
static bool lowBattery() {
  return power.percent >= 0 && power.percent <= 5 && power.mode == 3;
}
// 计算当前应显示的连接遮挡页。
// 约定：按启动、蓝牙关闭、在线、超时的优先级返回。
// 不创建控件。
static Cover cover() {
  if (booting)
    return Cover::startup;
  if (!state.bt)
    return Cover::off;
  if (telemetry.online)
    return Cover::dashboard;
  if (expired)
    return Cover::timeout;
  return strcmp(telemetry.status, "LOGIN REQUIRED") == 0 ? Cover::login : Cover::search;
}
// 绘制雷达扫描的一帧。
// 约定：事件提供绘图上下文。
// 角度来自 LVGL 毫秒计时，不依赖帧率。
static void radarFrame(lv_event_t *e) {
  auto ctx = lv_event_get_draw_ctx(e);
  lv_area_t area;
  lv_obj_get_coords(lv_event_get_target(e), &area);
  lv_point_t center = {(lv_coord_t)(area.x1 + 233), (lv_coord_t)(area.y1 + 233)};
  lv_draw_arc_dsc_t arc;
  lv_draw_arc_dsc_init(&arc);
  arc.width = 1;
  arc.color = lv_color_hex(0x34554b);
  for (int r = 40; r <= 205; r += 41)
    lv_draw_arc(ctx, &arc, &center, r, 0, 360);
  arc.width = 2;
  arc.color = lv_color_hex(cluster::mint);
  lv_draw_arc(ctx, &arc, &center, 228, 0, 360);
  int angle = (lv_tick_get() % 2800) * 360 / 2800;
  // 局部 point 把角度和半径换算为雷达绘图坐标，角度单位为度。
  auto point = [&](int deg, int r) -> lv_point_t {
    float a = deg * 0.01745329252f;
    return {(lv_coord_t)(center.x + lroundf(r * cosf(a))), (lv_coord_t)(center.y + lroundf(r * sinf(a)))};
  };
  lv_draw_rect_dsc_t fill;
  lv_draw_rect_dsc_init(&fill);
  fill.bg_color = lv_color_hex(cluster::mint);
  for (int i = 0; i < 12; i++) {
    int tail = angle - 36 + i * 3;
    lv_point_t wedge[] = {center, point(tail, 226), point(tail + 3, 226)};
    fill.bg_opa = 6 + i * 6;
    lv_draw_polygon(ctx, &fill, wedge, 3);
  }
  lv_draw_line_dsc_t line;
  lv_draw_line_dsc_init(&line);
  line.width = 2;
  line.color = fill.bg_color;
  auto end = point(angle, 226);
  lv_draw_line(ctx, &line, &center, &end);
}
// 请求重画雷达对象。
// 约定：obj 是仍有效的 LVGL 对象。
// 动画数值本身不参与角度计算。
static void radarTick(void *obj, int32_t) {
  lv_obj_invalidate((lv_obj_t *)obj);
}
// 创建指定连接状态的遮挡画面。
// 约定：清理当前画布后创建控件。
// 由 UI 任务调用，雷达动画随对象释放。
static void drawCover(Cover mode) {
  auto root = cluster::canvas();
  lv_obj_clean(root);
  cluster::imageCount = 0;
  lv_obj_set_style_bg_color(root, lv_color_black(), 0);
  lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);
  if (mode == Cover::off || mode == Cover::startup) {
    auto rim = box(233, 233, 456, 456, 0, cluster::mint, LV_RADIUS_CIRCLE);
    lv_obj_set_style_border_width(rim, 2, 0);
    cluster::ring(417, 2, 154, 26, 0x293c36);
    if (mode == Cover::off) {
      cluster::label(LV_SYMBOL_BLUETOOTH, 233, 163, &lv_font_montserrat_30, cluster::gray);
      static lv_point_t slash[] = {{0, 38}, {38, 0}};
      auto line = lv_line_create(root);
      lv_line_set_points(line, slash, 2);
      lv_obj_set_style_line_color(line, lv_color_hex(cluster::mint), 0);
      lv_obj_set_style_line_width(line, 3, 0);
      cluster::place(line, 233, 163);
      cluster::art(offLabel, 260, 48, 233, 242, false, cluster::white);
      box(233, 326, 222, 56, 0x10271e, cluster::mint, 28);
      cluster::art(enableLabel, 144, 36, 233, 326, false, cluster::white);
    } else {
      cluster::label(LV_SYMBOL_POWER, 233, 160, &lv_font_montserrat_30, cluster::mint);
      cluster::art(firstBoot ? firstLabel : startLabel, 240, 48, 233, 230, false, cluster::white);
      if (lowBattery())
        cluster::art(lowLabel, 256, 38, 233, 298, false, 0xffbf64);
      else if (power.mode == 1)
        cluster::art(chargeLabel, 220, 34, 233, 298, false, cluster::mint);
      else if (power.mode == 2)
        cluster::art(usbLabel, 240, 34, 233, 298, false, cluster::mint);
      if (power.percent >= 0) {
        char pct[12];
        snprintf(pct, sizeof(pct), "%d%%", power.percent);
        cluster::label(pct, 233, 350, &lv_font_montserrat_20, cluster::gray);
      }
    }
    return;
  }
  auto field = lv_obj_create(root);
  lv_obj_remove_style_all(field);
  lv_obj_set_size(field, 466, 466);
  cluster::place(field, 233, 233);
  lv_obj_add_event_cb(field, radarFrame, LV_EVENT_DRAW_MAIN, nullptr);
  lv_anim_t anim;
  lv_anim_init(&anim);
  lv_anim_set_var(&anim, field);
  lv_anim_set_exec_cb(&anim, radarTick);
  lv_anim_set_values(&anim, 0, 56);
  lv_anim_set_time(&anim, 2800);
  lv_anim_set_repeat_count(&anim, LV_ANIM_REPEAT_INFINITE);
  lv_anim_start(&anim);
  cluster::art(mode == Cover::timeout ? timeoutTitle
               : mode == Cover::login ? loginTitle
                                      : connectingTitle,
               260, 48, 233, 304, false, cluster::white);
  if (mode == Cover::timeout) {
    box(233, 368, 170, 48, 0x10271e, cluster::mint, 24);
    cluster::art(retryLabel, 120, 30, 233, 368, false, cluster::white);
  }
}
