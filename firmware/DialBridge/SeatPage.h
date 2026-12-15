// 负责副驾驶座椅页面的六个按钮、触摸判定与状态提示。
// 按钮先经历长按等待，再发布调节意图；松手或离开有效区域撤销意图。
// 界面不直接发送蓝牙命令，真正的续发与停止由后台座椅状态机负责。
// 六个按钮的下标不同于协议八方向编号，必须经过映射函数转换。
#pragma once
// 本文件在 quick 内包含。
// LVGL 对象仅由 UI 任务管理。
namespace seat {
// 构造静态图片的 LVGL 描述符。
// 约定：bytes 为每像素字节数，0 表示 4 位透明度。
// 不复制图片数据。
constexpr lv_img_dsc_t seatImageDesc(const uint8_t *pixels, int width, int height, lv_img_cf_t format,
                                     int bytes) {
  lv_img_dsc_t d{};
  d.header.cf = format;
  d.header.w = width;
  d.header.h = height;
  d.data = pixels;
  d.data_size = bytes ? width * height * bytes : width * height / 2;
  return d;
}
#include "SeatArt.h"
// buttonObjects：六个按钮容器。
// vectorLayer：箭头连线绘图对象
// statusLabel：底部状态提示，均归页面释放。
static lv_obj_t *buttonObjects[6]{}, *vectorLayer = nullptr, *statusLabel = nullptr;
// candidateButtonIndex：正在等待长按门槛的按钮。
// activeButtonIndex：已开始调节的按钮
// -1 表示没有。
static int candidateButtonIndex = -1, activeButtonIndex = -1;
// gestureConsumed：本次触摸已经启动过座椅调节，因此释放不能再触发翻页。
static bool gestureConsumed = false;
// pressStartedMs：候选触摸开始毫秒。
// activeIntent：已发布意图的版本与方向编码，0 表示没有。
static uint32_t pressStartedMs = 0, activeIntent = 0;
// UI 下标与稳定的 BLE 方向编号刻意分开，避免删按钮后协议映射改变。
// buttonCount：可见按钮数为 6。
// 底层协议仍有 8 个方向，必须显式映射。
constexpr int buttonCount = 6;
// 把六按钮索引映射到稳定的八方向协议编号。
// 约定：跳过腿托两项，不能直接把紧凑 UI 下标当作 BLE 方向。
constexpr int protocolAxisForButton(int i) {
  return i < 2 ? i : i + 2;
}
// 返回按钮的触摸及绘制宽度。
// 约定：i 为 0..5。
// 底部前后按钮使用更宽的触摸区域。
constexpr int buttonWidth(int i) {
  return i < 4 ? 96 : 150;
}
// 返回按钮的触摸及绘制高度。
// 约定：i 为 0..5。
// 单位是 466 像素逻辑屏上的像素。
constexpr int buttonHeight(int i) {
  return i < 4 ? 82 : 72;
}
// 返回指定座椅按钮的中心横坐标。
// 约定：绘制和触摸共用同一布局，避免看到的位置和按到的位置不同。
constexpr int buttonCenterX(int i) {
  return i < 2 ? 101 : i < 4 ? 365 : i == 4 ? 154 : 312;
}
// 返回指定座椅按钮的中心纵坐标。
// 约定：上方两组纵向排列，底部前后按钮同高。
constexpr int buttonCenterY(int i) {
  return i < 4 ? (i % 2 == 0 ? 149 : 240) : 350;
}
static_assert(protocolAxisForButton(2) == seatControl::LiftUp &&
                  protocolAxisForButton(4) == seatControl::TrackBack,
              "Six-button UI must retain passenger height and track protocol mapping");
// 返回当前平台的毫秒计时。
// 约定：真机用 millis，模拟器用 LVGL tick。
// 两者均用无符号差值计算超时。
static uint32_t currentTimeMs() {
#ifdef ARDUINO
  return millis();
#else
  return lv_tick_get();
#endif
}
// 判断座椅页是否真正可接收操作。
// 约定：快捷设置或连接遮挡覆盖时返回 false。
static bool isVisible() {
  return controlPage && seatPage && !opened && cover() == Cover::dashboard;
}
// 检查长按调节所需的在线、信任和能力条件。
// 约定：座椅能力样本必须小于三秒。
// 未知能力不允许开始动作。
static bool canStartAdjustment() {
  return isVisible() && telemetry.online && telemetry.trusted && telemetry.seat.supported == 1 &&
         uint32_t(currentTimeMs() - telemetry.seat.sampled) < 3000;
}
// 创建一张可按统一文字色显示的标题图片。
// 约定：art 引用静态资源。
// 返回对象由当前页面管理。
static lv_obj_t *text(const lv_img_dsc_t &art, int x, int y) {
  auto obj = lv_img_create(cluster::canvas());
  lv_img_set_src(obj, &art);
  lv_obj_set_style_img_recolor(obj, lv_color_hex(cluster::white), 0);
  lv_obj_set_style_img_recolor_opa(obj, LV_OPA_COVER, 0);
  cluster::place(obj, x, y);
  return obj;
}
// 更新按钮高亮和座椅状态提示。
// 约定：不重建页面。
// 未确认、拒绝、未知等状态分别显示。
static void refreshState() {
  if (!isVisible() || !statusLabel)
    return;
  const unsigned accent = palette[state.skin];
  for (int i = 0; i < buttonCount; ++i) {
    lv_obj_set_style_border_color(buttonObjects[i], lv_color_hex(activeButtonIndex == i ? accent : 0x424849),
                                  0);
    lv_obj_set_style_bg_color(buttonObjects[i], lv_color_hex(activeButtonIndex == i ? 0x293332 : 0x151919),
                              0);
  }
  using N = seatControl::Notice;
  const lv_img_dsc_t *art = &idleText;
  if (!telemetry.trusted)
    art = &trustText;
  else if (telemetry.seat.supported < 0)
    art = &waitingText;
  else if (!telemetry.seat.supported)
    art = &unsupportedText;
  else if (telemetry.seat.notice == N::Rejected)
    art = &rejectedText;
  else if (telemetry.seat.notice == N::Unconfirmed)
    art = &unconfirmedText;
  else if (activeButtonIndex >= 0)
    art = &holdingText;
  else if (telemetry.seat.templateSeen == 0)
    art = &noTemplateText;
  lv_img_set_src(statusLabel, art);
  cluster::place(statusLabel, 233, 411);
}
// 撤销候选触摸和当前座椅控制意图。
// 约定：只发布停止意图。
// 真正 BLE 停止由工作任务执行。
static void cancelHold() {
  candidateButtonIndex = -1;
  activeButtonIndex = -1;
  activeIntent = 0;
  seatControl::mailbox.stop();
}
// 在有效按钮内开始计时，但暂不发送移动。
// 约定：短于 dwellMs 的点击不会调节座椅。
static void beginHold(int x, int y) {
  cancelHold();
  gestureConsumed = false;
  if (!canStartAdjustment())
    return;
  for (int i = 0; i < buttonCount; ++i) {
    if (abs(x - buttonCenterX(i)) <= buttonWidth(i) / 2 && abs(y - buttonCenterY(i)) <= buttonHeight(i) / 2) {
      candidateButtonIndex = i;
      pressStartedMs = currentTimeMs();
      seatControl::mailbox.heartbeat = pressStartedMs;
      break;
    }
  }
}
// 用新触摸样本续期或撤销座椅长按。
// 约定：滑出、拖动或失去控制条件都会取消。
// 定时器不能伪造触摸续期。
static void updateHold(int x, int y, bool moved) {
  if (candidateButtonIndex < 0)
    return;
  if (moved || !canStartAdjustment() ||
      abs(x - buttonCenterX(candidateButtonIndex)) > buttonWidth(candidateButtonIndex) / 2 ||
      abs(y - buttonCenterY(candidateButtonIndex)) > buttonHeight(candidateButtonIndex) / 2) {
    cancelHold();
    refreshState();
    return;
  }
  seatControl::mailbox.heartbeat = currentTimeMs();
}
// 检查长按门槛、触摸心跳和后台失败状态。
// 约定：仅在真实触摸持续时启动。
// 失败的旧 epoch 不得恢复动作。
static void pollHold(bool pressed) {
  if (candidateButtonIndex < 0)
    return;
  if (!pressed || !canStartAdjustment() ||
      (activeIntent && seatControl::mailbox.failed.load() == activeIntent)) {
    cancelHold();
    refreshState();
    return;
  }
  // 只有真实触摸样本刷新心跳，本 UI 定时器不会续期心跳。
  // 计时器只能检测触摸超时，不能自己延长心跳。
  // 否则触摸驱动失效时会持续运动。
  if (uint32_t(currentTimeMs() - seatControl::mailbox.heartbeat.load()) >= seatControl::heartbeatMs) {
    cancelHold();
    refreshState();
    return;
  }
  // 先满足长按门槛再发布意图。
  // 把普通短点击与持续动作分开。
  if (activeButtonIndex < 0 && uint32_t(currentTimeMs() - pressStartedMs) >= seatControl::dwellMs) {
    activeButtonIndex = candidateButtonIndex;
    gestureConsumed = true;
    activeIntent = seatControl::mailbox.start(protocolAxisForButton(activeButtonIndex), currentTimeMs(), telemetry.connection);
    refreshState();
  }
}
// 结束座椅触摸并返回是否已消费手势。
// 约定：已经启动调节的手势不能再被解释为页面滑动。
static bool finishHold() {
  bool consumed = gestureConsumed;
  cancelHold();
  gestureConsumed = false;
  refreshState();
  return consumed;
}
// 绘制跟随皮肤的箭头、直线和端点。
// 约定：使用事件的局部坐标偏移。
// 只绘图，不分配持久像素缓冲。
static void drawControlVectors(lv_event_t *event) {
  auto ctx = lv_event_get_draw_ctx(event);
  lv_area_t area;
  lv_obj_get_coords(lv_event_get_target(event), &area);
  const auto accent = lv_color_hex(palette[state.skin]);
  // 局部 line 将页面坐标平移到事件绘图区，栈上的线描述符只在这次绘制中使用。
  auto line = [&](int x1, int y1, int x2, int y2, lv_color_t color, int width) {
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = color;
    d.width = width;
    d.round_start = d.round_end = true;
    lv_point_t a{lv_coord_t(area.x1 + x1), lv_coord_t(area.y1 + y1)},
        b{lv_coord_t(area.x1 + x2), lv_coord_t(area.y1 + y2)};
    lv_draw_line(ctx, &d, &a, &b);
  };
  // 端点对应位于 157,86 的 144×194 座椅图：靠背、坐垫和水平滑轨。每条连线仅一个直线段，前后连线位于标题左侧。
  const int leaders[][4] = {{149, 155, 197, 190}, {317, 194, 245, 239}, {174, 314, 233, 276}};
  for (auto &p : leaders) {
    line(p[0], p[1], p[2], p[3], lv_color_hex(0x9ba6a5), 1);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = accent;
    d.radius = LV_RADIUS_CIRCLE;
    d.border_width = 1;
    d.border_color = lv_color_hex(cluster::white);
    lv_area_t dot{lv_coord_t(area.x1 + p[2] - 3), lv_coord_t(area.y1 + p[3] - 3),
                  lv_coord_t(area.x1 + p[2] + 3), lv_coord_t(area.y1 + p[3] + 3)};
    lv_draw_rect(ctx, &d, &dot);
  }
  for (int i = 0; i < buttonCount; ++i) {
    const int x = buttonCenterX(i), y = buttonCenterY(i) - 10;
    if (i < 2) {
      // 弯箭头表示靠背倾角，区别于高度调节的直箭头。
      if (i == 0) {
        line(x - 9, y + 6, x - 6, y - 3, accent, 3);
        line(x - 6, y - 3, x + 8, y - 7, accent, 3);
        line(x + 8, y - 7, x + 2, y - 12, accent, 3);
        line(x + 8, y - 7, x + 3, y, accent, 3);
      } else {
        line(x - 9, y - 7, x + 3, y - 3, accent, 3);
        line(x + 3, y - 3, x + 8, y + 7, accent, 3);
        line(x + 8, y + 7, x + 1, y + 3, accent, 3);
        line(x + 8, y + 7, x + 12, y, accent, 3);
      }
    } else if (i < 4) {
      int sign = (i % 2 == 0) ? -1 : 1;
      line(x, y - 9 * sign, x, y + 9 * sign, accent, 3);
      line(x, y + 9 * sign, x - 6, y + 3 * sign, accent, 3);
      line(x, y + 9 * sign, x + 6, y + 3 * sign, accent, 3);
    } else {
      int sign = i == 4 ? -1 : 1;
      line(x - 10 * sign, y, x + 10 * sign, y, accent, 3);
      line(x + 10 * sign, y, x + 3 * sign, y - 6, accent, 3);
      line(x + 10 * sign, y, x + 3 * sign, y + 6, accent, 3);
    }
  }
}
// 创建黑色座椅和六个大按钮页面。
// 约定：重建前撤销旧长按。
// 静态位图保存在闪存。
static void drawPage() {
  cancelHold();
  gestureConsumed = false;
  const unsigned accent = palette[state.skin];
  box(233, 53, 128, 35, 0x151919, accent, 18);
  text(passengerText, 233, 53);
  auto image = lv_img_create(cluster::canvas());
  lv_img_set_src(image, &seatImage);
  cluster::place(image, 229, 183);
  text(backText, 101, 88);
  text(liftText, 365, 88);
  text(trackText, 233, 300);
  const lv_img_dsc_t *names[] = {&backUpText,   &backDownText,  &liftUpText,
                                 &liftDownText, &trackBackText, &trackForwardText};
  for (int i = 0; i < buttonCount; ++i) {
    buttonObjects[i] =
        box(buttonCenterX(i), buttonCenterY(i), buttonWidth(i), buttonHeight(i), 0x151919, 0x424849, 12);
    text(*names[i], buttonCenterX(i), buttonCenterY(i) + 14);
  }
  vectorLayer = lv_obj_create(cluster::canvas());
  lv_obj_remove_style_all(vectorLayer);
  lv_obj_set_size(vectorLayer, 466, 466);
  cluster::place(vectorLayer, 233, 233);
  lv_obj_clear_flag(vectorLayer, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(vectorLayer, drawControlVectors, LV_EVENT_DRAW_MAIN, nullptr);
  statusLabel = text(idleText, 233, 411);
  options::dots(2);
  refreshState();
}
} // 命名空间结束
