// 负责页面状态、快捷设置、手势分派和遥测更新。
// 界面对象统一由显示任务操作，后台只提供数据和结果。
// 一次触摸只能被一个操作消费，避免座椅调节同时触发翻页。
#pragma once
#include <atomic>
#include "SlideFrame.h"
#include "FirmwareVersion.h"
#include "SeatModel.h"
#include "Cluster.h"
#include "MinimalDial.h"
#include "EdgeLight.h"
#include "RuntimePolicy.h"
namespace quick {
// 仅在开启热点期间显示固定调试密码。
static char hotspotInfo[36];
#include "OptionModel.h"
enum Control { Bright, Volume, Wifi, Bluetooth, Skin };
struct State {
  // bright：亮度百分比。
  // volume：音量百分比
  // skin：0 薄荷、1 红、2 黄。
  int bright = 65, volume = 30, skin = 0;
  // wifi/bt：本显示板的无线开关，和车辆自身无线设置不同。
  bool wifi = false, bt = false;
};
struct Power {
  // percent：本屏板电量百分比，-1 表示未知。
  int percent = -1;
  // mode：0 未知、1 充电、2 外接供电、3 电池供电、4 无电池。
  int mode = 0;
}; // 供电模式：未知、充电、外部供电、电池、无电池。
// state：显示板本地设置，包含亮度、音量、皮肤与无线开关。
// 不是车机配置。
static State state;
// power：显示板电池百分比和供电模式。
// 百分比 -1 表示未知。
static Power power;
// boardClock：HH:MM 加结束符共 6 字节。
// --:-- 表示尚未取得可信时间。
static char boardClock[6] = "--:--";
// opened：快捷设置面板打开。
// trip：底层仪表选择行程页，即使暂被面板覆盖也保留。
static bool opened = false, trip = false;
// controlPage：车机控制面板打开。
// minimalPage：底层选择极简仪表。
static bool controlPage = false, minimalPage = false;
// optionsPage：车机控制第二页被选中，仅在 controlPage 为真时参与显示。
static bool optionsPage = false;
// seatPage：车机控制第三页副驾座椅被选中，与 optionsPage 互斥。
static bool seatPage = false;
// firstControlVisible：由 UI 在重绘开始前发布，后台发送前读取，不等待下一次轮询同步。
static std::atomic<bool> firstControlVisible{false};
// firstControlGeneration：每次进入或离开第一页递增，快速离开再返回也不能恢复旧点击。
static std::atomic<uint32_t> firstControlGeneration{0};
enum class OptionNotice : uint8_t {
  None,
  Pending,
  Verifying,
  Enabled,
  Disabled,
  OffOnly,
  Unknown,
  Trust,
  Park,
  Busy,
  Rejected,
  Unconfirmed,
  Expired,
  CheckVehicle,
  Unavailable
};
struct Telemetry {
  seatControl::Status seat;
  // session：此快照的 BLE 会话编号，用于防止旧连接的读数覆盖新连接。
  uint32_t session = 0;
  // online：通信读取正常。
  // trusted：本地信任地址
  // 在线不等于允许写入。
  bool online = false, trusted = false;
  // address：MAC 文本和结束符，固定长度存储可安全复制到队列。
  char address[18]{};
  // 名额满时显示将被替换的地址，空串表示无需替换。
  char replaced[18]{};
  // 每次蓝牙重连后改变，避免跨连接沿用按下动作。
  uint32_t connection = 0;
  // vehicle：显示用车辆读数。
  // 保留未知值，不把缺失字段补成零。
  cluster::Readings vehicle;
  // vehicleSampledAt：车辆批次开始读取的本地毫秒时间，避免慢请求把旧数值包装成新数值。
  uint32_t vehicleSampledAt = 0;
  // vehicleSampled：是否持有待检查时效的批次；零时刻也是合法时间，不能用时间零代替此标志。
  bool vehicleSampled = false;
  // switches：第一页三项开关，-1 未知、0 关、1 开。
  int switches[3] = {-1, -1, -1};
  // options：第二页六项读回状态，顺序与选项枚举一致。
  int options[options::Count] = {-1, -1, -1, -1, -1, -1};
  // optionNotice：后台请求反馈阶段，不是目标开关的真实值。
  OptionNotice optionNotice = OptionNotice::None;
  // optionReplyId：反馈绑定的操作编号，避免旧回复覆盖新操作。
  uint32_t optionReplyId = 0;
  // can：三通道的 RUNNING 和 LIVE。
  // 第二维 0 为运行、1 为流量，-1 未知。
  int can[3][2] = {{-1, -1}, {-1, -1}, {-1, -1}};
  // status：引用常驻状态字符串。
  // 队列复制指针而不复制字符串内容。
  const char *status = "OFFLINE";
};
#include "OptionReply.h"
// telemetry：UI 当前接受的车辆快照。
// 未知整数为 -1，未知浮点为 NAN。
static Telemetry telemetry;
// UI 在关闭蓝牙时推进会话编号。
// 后台每轮在处理关闭标志或发送请求之前记录该编号。
// bluetoothSession：关闭 BLE 时递增的会话编号，用于拒收旧连接的迟到快照。
static std::atomic<uint32_t> bluetoothSession{0};
// approvePeer：保存控制信任地址的回调。
// 空指针表示 BLE 初始化尚未完成。
static bool (*approvePeer)(const char *) = nullptr;
// toggleP4：非阻塞控制入队回调。
// 返回 true 仅说明排队成功。
static bool (*toggleP4)(int, bool) = nullptr;
// palette：三种皮肤的 RGB 强调色，顺序为薄荷、红、黄。
static const unsigned palette[] = {0x70f5c4, 0xff4053, 0xffca38};
// apply：硬件设置回调。
// 失败时 UI 保留旧设置。
static bool (*apply)(Control, int) = nullptr;
// store：持久化设置回调，在操作结束后调用以减少写入次数。
static void (*store)() = nullptr;
struct Caption {
  const uint8_t *bytes;
  int width, height;
};
#include "SettingText.h"
// 显示一段预生成的中文文字图片。
// 约定：资源数据常驻闪存。
// 只创建 LVGL 图像对象。
static void caption(const Caption &c, int x, int y, unsigned color = cluster::white) {
  cluster::art(c.bytes, c.width, c.height, x, y, false, color);
}
// 创建带背景、边框和圆角的矩形控件。
// 约定：x/y 是中心像素坐标。
// 返回对象归当前画布所有。
static lv_obj_t *box(int x, int y, int w, int h, unsigned fill, unsigned border, int radius) {
  auto o = lv_obj_create(cluster::canvas());
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, w, h);
  cluster::place(o, x, y);
  lv_obj_set_style_bg_color(o, lv_color_hex(fill), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(o, 1, 0);
  lv_obj_set_style_border_color(o, lv_color_hex(border), 0);
  lv_obj_set_style_radius(o, radius, 0);
  return o;
}
// 两个面板共用标题位置和皮肤色短横线。热点开启时上方改放联网提示。
static void panelHeading(const Caption *title) {
  if (title)
    caption(*title, 233, 66);
  box(233, 88, 45, 3, cluster::mint, cluster::mint, 2);
}
#include "TrustPage.h"
#include "BleOverlay.h"
#include "VehicleOptions.h"
#include "SeatPage.h"
// bars：亮度和音量的滑条对象。
// numbers：对应百分比标签
// 均由设置画布管理。
static lv_obj_t *bars[2], *numbers[2];
// 同步滑条位置和百分比文字。
// 约定：i 为亮度或音量索引。
// 对应设置页控件必须已创建。
static void updateSlider(int i, int value) {
  lv_slider_set_value(bars[i], value, LV_ANIM_OFF);
  lv_label_set_text_fmt(numbers[i], "%d%%", value);
}
// 第一行代表控制器状态，第二行代表最近是否有流量。两者独立，不用蓝牙在线代替总线在线。
struct CanIndicator {
  const char *text;
  unsigned color;
  bool hollow;
};

// 只在接口明确报告流量在线时显示绿色。没有有效采样的字段不假定为等待中。
static CanIndicator canIndicator(bool traffic, int value) {
  if (value != 0 && value != 1)
    return {"UNKNOWN", 0x859399, true};
  if (value == 1)
    return {traffic ? "LIVE" : "RUNNING", 0x56e999, false};
  if (traffic)
    return {"WAITING", 0xffbd64, false};
  return {"INACTIVE", 0xff7068, false};
}

// 清除失效快照附带的总线状态，避免过期绿色标记残留到下一批数据。
static void clearCanStatus() {
  for (auto &channel : telemetry.can)
    channel[0] = channel[1] = -1;
}

// 根据页面状态选择并构建当前画面。
// 约定：重画前取消座椅意图。
// 连接遮挡优先于仪表和控制页。
static void draw() {
  using namespace cluster;
  if (controlPage && !telemetry.trusted)
    optionsPage = seatPage = false;
  const bool firstControl = telemetry.trusted && controlPage && !optionsPage && !seatPage && !opened &&
                            cover() == Cover::dashboard;
  if (firstControlVisible.exchange(firstControl) != firstControl)
    ++firstControlGeneration;
  cluster::skin = state.skin;
  mint = palette[state.skin];
  // 页面重建会删除原来的触摸目标，必须先使旧座椅长按失效。
  seat::cancelHold();
  if (!optionsPage || !controlPage || opened || cover() != Cover::dashboard)
    options::cancelRequest();
  if (opened || controlPage || cover() != Cover::dashboard)
    resetMotion();
  if (cover() != Cover::dashboard) {
    drawCover(cover());
    return;
  }
  if (!opened && controlPage) {
    lv_obj_clean(cluster::canvas());
    imageCount = 0;
    lv_obj_set_style_bg_color(cluster::canvas(), lv_color_black(), 0);
    // 三个车机控制页面共用相同的皮肤色外框。
    auto rim = box(233, 233, 458, 458, 0, mint, LV_RADIUS_CIRCLE);
    lv_obj_set_style_border_width(rim, 2, 0);
    if (!telemetry.trusted) {
      permission::render();
      return;
    }
    if (seatPage) {
      seat::drawPage();
      return;
    }
    if (optionsPage) {
      options::draw();
      return;
    }
    panelHeading(&controlText);
    box(233, 258, 382, 1, 0x385449, 0x385449, 0);
    box(233, 284, 375, 34, 0x101719, 0x344448, 12);
    box(233, 335, 375, 66, 0x0a1011, 0x253034, 14);
    for (int x = 169; x <= 297; x += 128)
      box(x, 335, 1, 54, 0x273132, 0x273132, 0);
    label(telemetry.status, 233, 106, &lv_font_montserrat_14, mint);
    const Caption *names[] = {&nagText, &blinkText, &trafficText};
    const char *ids[] = {"Nag Killer", "", "TLSSC"};
    for (int i = 0; i < 3; i++) {
      int x = 105 + i * 128, value = telemetry.switches[i];
      box(x, 184, 120, 122, 0x101719, 0x344448, 16);
      label(ids[i], x, 146, &lv_font_montserrat_14, mint);
      caption(*names[i], x, 177);
      box(x, 214, 52, 26, value == 1 ? mint : 0x293237, 0x526267, 13);
      if (value < 0)
        label("?", x, 214, &lv_font_montserrat_16);
      else
        box(x + (value ? 12 : -12), 214, 18, 18, white, white, 9);
      char title[8];
      snprintf(title, sizeof(title), "CAN %d", i + 1);
      label(title, x, 280, &lv_font_montserrat_18, mint);
      for (int j = 0; j < 2; j++) {
        const int y = 318 + j * 33;
        const auto status = canIndicator(j == 1, telemetry.can[i][j]);
        box(x - 45, y, 9, 9, status.hollow ? 0 : status.color, status.color, 5);
        label(status.text, x + 8, y, &lv_font_montserrat_14);
      }
    }
    options::dots(false);
    return;
  }
  if (!opened && minimalPage) {
#ifdef ARDUINO
    auto vehicle = telemetry.vehicle;
    vehicle.clock = boardClock;
    minimal::update(vehicle);
#else
    minimal::update(sample(false));
#endif
    return;
  }
  if (!opened) {
#ifdef ARDUINO
    auto vehicle = telemetry.vehicle;
    vehicle.clock = boardClock;
    render(trip, vehicle);
#else
    render(trip, sample(trip));
#endif
    return;
  }
  lv_obj_clean(cluster::canvas());
  imageCount = 0;
  lv_obj_set_style_bg_color(cluster::canvas(), lv_color_black(), 0);
  auto rim = box(233, 233, 458, 458, 0, mint, LV_RADIUS_CIRCLE);
  lv_obj_set_style_border_width(rim, 2, 0);
  if (state.wifi && hotspotInfo[0]) {
    label(hotspotInfo, 233, 47, &lv_font_montserrat_18, mint);
    label("192.168.8.1", 233, 69, &lv_font_montserrat_14);
  }
  panelHeading(state.wifi && hotspotInfo[0] ? nullptr : &titleText);
  box(233, 122, 298, 44, 0x091611, 0x32554b, 22);
  label(LV_SYMBOL_BATTERY_3, 108, 122, &lv_font_montserrat_20, mint);
  caption(batteryText, 165, 122);
  char percent[12] = "--";
  if (power.percent >= 0)
    snprintf(percent, sizeof(percent), "%d%%", power.percent);
  label(percent, 232, 122, &lv_font_montserrat_20);
  const Caption *modes[] = {&unknownText, &chargingText, &externalText, &dischargingText, &absentText};
  caption(*modes[power.mode], 311, 122, mint);
  for (int i = 0; i < 2; ++i) {
    int y = 184 + 55 * i;
    box(233, y, 365, 45, 0x101516, 0x384348, 23);
    if (i)
      label(LV_SYMBOL_VOLUME_MAX, 82, y, &lv_font_montserrat_20);
    else {
      box(82, y, 12, 12, 0x101516, white, 6);
      for (int ray = 0; ray < 8; ++ray) {
        float angle = ray * 0.78539816f;
        box(82 + lroundf(10 * cosf(angle)), y + lroundf(10 * sinf(angle)), 2, 2, white, white, 1);
      }
    }
    bars[i] = lv_slider_create(cluster::canvas());
    lv_obj_set_size(bars[i], 218, 9);
    place(bars[i], 222, y);
    lv_obj_set_style_bg_color(bars[i], lv_color_hex(0x444e56), 0);
    lv_obj_set_style_bg_opa(bars[i], LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bars[i], lv_color_hex(mint), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(bars[i], lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_pad_all(bars[i], 4, LV_PART_KNOB);
    numbers[i] = label("", 371, y, &lv_font_montserrat_18);
    updateSlider(i, i ? state.volume : state.bright);
  }
  for (int i = 0; i < 2; ++i) {
    int x = 150 + i * 167;
    bool on = i ? state.bt : state.wifi;
    box(x, 299, 160, 45, 0x0c1513, 0x344941, 14);
    label(i ? LV_SYMBOL_BLUETOOTH : LV_SYMBOL_WIFI, x - 55, 299, &lv_font_montserrat_18);
    if (i)
      caption(bluetoothText, x - 13, 299);
    else
      label("Wi-Fi", x - 13, 299, &lv_font_montserrat_18);
    box(x + 46, 299, 39, 22, on ? mint : 0x42484c, on ? mint : 0x42484c, 11);
    box(x + 46 + (on ? 8 : -8), 299, 16, 16, 0xffffff, 0xffffff, 8);
  }
  const Caption *names[] = {&mintText, &redText, &amberText};
  for (int i = 0; i < 3; ++i) {
    int x = 132 + 101 * i;
    box(x, 359, 95, 40, 0x0e1213, palette[i], 10);
    box(x - 29, 359, 17, 17, palette[i], palette[i], 9);
    if (i == state.skin)
      label(LV_SYMBOL_OK, x - 29, 359, &lv_font_montserrat_12, 0x081413);
    caption(*names[i], x + 10, 359);
  }
  // 固件标识始终可见，不随热点标题或皮肤切换而变化。
  label(DIAL_TAG, 233, 409, &lv_font_montserrat_18, 0xa7b6bb);
}
// 推进连接等待和超时遮挡状态。
// 约定：now 为毫秒。
// 在线或关闭蓝牙时清除旧超时计时。
static void pollCover(uint32_t now) {
  if (permission::phase == permission::Phase::Waiting && lv_tick_get() - permission::started >= 7000) {
    permission::phase = permission::Phase::Failed;
    if (controlPage && !telemetry.trusted && cover() == Cover::dashboard)
      draw();
  }
  // 座椅控制期间可能暂缓车辆轮询，连接正常也不能无限延用旧速度、挡位和温度。
  if (telemetry.vehicleSampled && runtimePolicy::vehicleExpired(telemetry.vehicleSampledAt, now)) {
    telemetry.vehicle = cluster::Readings{};
    telemetry.vehicleSampled = false;
    clearCanStatus();
    if (!opened && (!controlPage || firstControlVisible.load()) && cover() == Cover::dashboard)
      draw();
  } else if (telemetry.vehicle.expireEnergy(now) && !opened && !controlPage && cover() == Cover::dashboard) {
    draw();
  }
  if (controlPage && optionsPage && cover() == Cover::dashboard)
    options::expirePending();
  if (booting || !state.bt || telemetry.online) {
    waiting = false;
    expired = false;
    return;
  }
  if (!waiting) {
    waiting = true;
    waitStarted = now;
  }
  if (!expired && now - waitStarted >= connectTimeoutMs) {
    expired = true;
    draw();
  }
}
// 仪表空间顺序为极简页 -1、主仪表 0、行程页 +1。
// sliding：翻屏输入锁。
// 防止同时启动两次页面切换。
static bool sliding = false;
static bool lightTest = false; // 台架自测不写入配置，离开当前仪表立即结束。
static uint32_t lightTestAt = 0; // 自测以毫秒计时，不使用可校准的日历时间。

// 测试只允许在已确认三路总线均无车流数据的台架上进行。
// 实车只采用扩展遥测中的左右盲区字段，不借用转向灯触发。
static void pollLight(uint32_t now, bool testRequested = false) {
  const bool visible = !sliding && !opened && !controlPage && !trip && cover() == Cover::dashboard;
  const bool bench = visible && telemetry.online && telemetry.vehicleSampled &&
                     telemetry.can[0][1] == 0 && telemetry.can[1][1] == 0 && telemetry.can[2][1] == 0;
  if (testRequested && bench) {
    lightTest = true;
    lightTestAt = now;
  }
  const uint32_t elapsed = now - lightTestAt;
  if (!bench || elapsed >= 6000) lightTest = false;
  uint8_t mask = 0;
  const auto &vehicle = telemetry.vehicle;
  // 旧信号不能靠重绘续期。前台取时可能稍早于后台提交，下一轮再显示。
  if (visible && telemetry.online && telemetry.vehicleSampled && vehicle.energySampled &&
      uint32_t(now - vehicle.energySampledAt) < 1200)
    mask = vehicle.blindMask;
  if (lightTest)
    mask = elapsed < 2000 ? edgeLight::left : elapsed < 4000 ? edgeLight::right : edgeLight::left | edgeLight::right;
  if (mask || edgeLight::sides) edgeLight::update(cluster::canvas(), mask, now);
}
// onSlideStart：开始采集翻屏性能的可选硬件回调。
static void (*onSlideStart)() = nullptr;
// loadCachedSlide：尝试硬件缓存翻屏的回调。
// false 时退回 LVGL 翻屏。
static bool (*loadCachedSlide)(lv_obj_t *, slideFrame::Motion) = nullptr;
// 只有硬件已经保留整张旧画面，才允许在原屏上重建。无缓存时仍需保留旧控件做动画。
static bool (*canReuseRoot)() = nullptr;
// 在 LVGL 翻屏完成后解除输入锁。
// 约定：只清除 sliding。
// 缓存翻屏由其自己的完成路径解除。
static void slideDone(lv_event_t *) {
  sliding = false;
}
// 按方向循环切换三个仪表页面。
// 约定：设置、车机控制或连接遮挡打开时不响应。
// 旧页面由动画路径释放。
static void stepPage(int direction) {
  if (sliding || opened || controlPage || cover() != Cover::dashboard)
    return;
  if (onSlideStart)
    onSlideStart();
  int page = (minimalPage ? -1 : trip ? 1 : 0) + direction;
  if (page > 1)
    page = -1;
  if (page < -1)
    page = 1;
  minimalPage = page == -1;
  trip = page == 1;
  if (loadCachedSlide && canReuseRoot && canReuseRoot()) {
    // 先重建控件，屏幕刷新由回调接管。此处不能切换图像描述符组或删除活动屏。
    draw();
    sliding = loadCachedSlide(lv_scr_act(), direction > 0 ? slideFrame::Motion::Left : slideFrame::Motion::Right);
    return;
  }
  cluster::pageRoot = lv_obj_create(nullptr);
  lv_obj_set_style_bg_color(cluster::pageRoot, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(cluster::pageRoot, LV_OPA_COVER, 0);
  lv_obj_clear_flag(cluster::pageRoot, LV_OBJ_FLAG_SCROLLABLE);
  cluster::bank ^= 1;
  draw();
  sliding = true;
  // 缓存路径成功后由硬件负责完成翻屏。
  // 不能再启动第二个 LVGL 动画。
  if (loadCachedSlide && loadCachedSlide(cluster::pageRoot, direction > 0 ? slideFrame::Motion::Left : slideFrame::Motion::Right))
    return;
  lv_obj_add_event_cb(cluster::pageRoot, slideDone, LV_EVENT_SCREEN_LOADED, nullptr);
  lv_scr_load_anim(cluster::pageRoot,
                   direction > 0 ? LV_SCR_LOAD_ANIM_MOVE_LEFT : LV_SCR_LOAD_ANIM_MOVE_RIGHT, 240, 0, true);
}
// 面板和子页复用同一个根对象，旧画面已在上一帧保存。先重建控件，再开始像素过渡。
// 没有双缓存时直接呈现目标页，避免同时保留两套复杂面板控件。
static void transitionPanel(slideFrame::Motion motion) {
  if (onSlideStart && loadCachedSlide)
    onSlideStart();
  draw();
  sliding = loadCachedSlide && loadCachedSlide(lv_scr_act(), motion);
}

// 实体按键和纵向手势共用同一入口。再次打开当前面板即关闭，换面板只做一段动画。
// 在更改可见状态前记录目标方向，避免关闭时用错方向。
static void togglePanel(bool vehicle) {
  if (sliding || cover() != Cover::dashboard)
    return;
  const bool entering = !(vehicle ? controlPage : opened);
  opened = entering && !vehicle;
  controlPage = entering && vehicle;
  optionsPage = seatPage = false;
  const bool down = vehicle == entering;
  transitionPanel(down ? slideFrame::Motion::Down : slideFrame::Motion::Up);
}

// 车机控制位于上方，向下打开、向上收起。
static void toggleControl() {
  togglePanel(true);
}
// pressedCover：按下时的遮挡状态。
// 释放时状态不同则丢弃手势。
static Cover pressedCover;
// sx/sy：触摸起点像素坐标。
// pressed：正在追踪触摸
// moved：本次路径曾超出点击容差。
// drag：被拖动滑条索引，-1 表示未捕获，0 亮度、1 音量。
static int sx, sy;
static bool pressed = false, moved = false;
static int drag = -1;
// 触摸识别器持有输入直到释放。
// 只有仪表允许输入时短按键才切换面板。
// 处理 BOOT 短按以切换快捷设置。
// 约定：若正在调座椅先取消动作。
// 翻屏或遮挡期间不切换。
static void shortBoot() {
  if (seatPage && pressed) {
    seat::cancelHold();
    pressed = false;
  }
  if (!pressed)
    togglePanel(false);
}
// 处理 PWR 短按以切换车机控制。
// 约定：先取消座椅长按。
// 其他正在处理的触摸保留输入所有权。
static void shortPower() {
  if (seatPage && pressed) {
    seat::cancelHold();
    pressed = false;
  }
  if (!pressed)
    toggleControl();
}
// 记录触摸起点和按下时的页面上下文。
// 约定：重置拖动识别。
// 只有座椅页可见时才创建候选座椅操作。
static void begin(int x, int y) {
  // 一次翻页过程中按下的手指，即使在动画结束后松开，也不能点击新页面。
  if (sliding)
    return;
  seat::gestureConsumed = false;
  pressedCover = cover();
  sx = x;
  sy = y;
  pressed = true;
  moved = false;
  drag = -1;
  if (seat::isVisible())
    seat::beginHold(x, y);
}
// 应用一个设置并同步页面状态。
// 约定：硬件回调拒绝时不改 UI。
// 关闭 BLE 会推进会话编号以丢弃旧遥测。
static void set(Control c, int v) {
  if (apply && !apply(c, v))
    return;
  switch (c) {
  case Bright:
    state.bright = v;
    updateSlider(0, v);
    break;
  case Volume:
    state.volume = v;
    updateSlider(1, v);
    break;
  case Wifi:
    state.wifi = v;
    draw();
    break;
  case Bluetooth:
    waiting = false;
    expired = false;
    state.bt = v;
    // 推进会话编号后，即使旧 BLE 工作轮次迟到，也不能把界面重新显示成已连接。
    if (!v) {
      ++bluetoothSession;
      telemetry = Telemetry{};
      opened = false;
    }
    draw();
    break;
  case Skin:
    state.skin = v;
    draw();
    break;
  }
}
// 处理触摸移动，区分拖动、滑条和座椅按住。
// 约定：拖出后再回原点仍算拖动，防止把翻页误当点击开关。
static void move(int x, int y) {
  if (!pressed || cover() != Cover::dashboard || pressedCover != cover())
    return;
  if (controlPage) {
    // 记录整条轨迹，拖出去再回原点仍然是拖动。
    // 记住整条轨迹是否拖动过，而不是只比较最终落点，解决开关和横向翻页冲突。
    if (abs(x - sx) > 10 || abs(y - sy) > 10)
      moved = true;
    if (seatPage)
      seat::updateHold(x, y, moved);
    return;
  }
  if (!opened)
    return;
  if (abs(x - sx) > 6 || abs(y - sy) > 6)
    moved = true;
  if (drag < 0 && sx >= 99 && sx <= 344 && abs(x - sx) > 6 && abs(x - sx) > 2 * abs(y - sy)) {
    if (abs(sy - 184) <= 22)
      drag = 0;
    if (abs(sy - 239) <= 22)
      drag = 1;
  }
  if (drag >= 0) {
    int v = LV_CLAMP(0, (x - 113) * 100 / 218, 100);
    if (v != (drag ? state.volume : state.bright))
      set(drag ? Volume : Bright, v);
  }
}
// 结束触摸并分派滑动、点击或座椅停止。
// 约定：先处理座椅释放。
// 起止页面状态不同则丢弃这次手势。
static void finish(int x, int y, bool mouseTap = false) {
  if (!pressed)
    return;
  move(x, y);
  pressed = false;
  // 先结束座椅动作。
  // 已消费的长按不能同时触发按钮点击或翻页。
  if (seat::finishHold())
    return;
  int dx = x - sx, dy = y - sy;
  // 触摸过程中出现断连遮挡后，旧触摸释放不能操作新画面。
  if (pressedCover != cover())
    return;
  if (pressedCover != Cover::dashboard) {
    if (pressedCover == Cover::off && abs(dx) <= 6 && abs(dy) <= 6 && abs(x - 233) <= 111 &&
        abs(y - 326) <= 28) {
      set(Bluetooth, 1);
      if (store)
        store();
    } else if (pressedCover == Cover::timeout && abs(dx) <= 6 && abs(dy) <= 6 && abs(x - 233) <= 85 &&
               abs(y - 368) <= 24) {
      set(Bluetooth, 0);
      set(Bluetooth, 1);
    }
    return;
  }
  if (drag >= 0) {
    if (store)
      store();
    return;
  }
  if (abs(dy) >= 48 && abs(dy) > abs(dx) * 2) {
    // 上滑打开快捷设置或收起车机控制，下拉执行相反动作。反向越界不重画。
    if ((controlPage && dy > 0) || (opened && dy < 0))
      return;
    // 已打开时关闭原面板，在仪表上时按滑动方向选择入口。
    togglePanel(controlPage || (!opened && dy > 0));
    return;
  }
  if (!opened) {
    // 授权页不接受横滑。按下、松开均在按钮内且途中未拖动才提交。
    if (controlPage && !telemetry.trusted) {
      if (!moved && abs(dx) <= 10 && abs(dy) <= 10 && permission::inside(sx, sy) &&
          permission::inside(x, y) && telemetry.online && permission::phase != permission::Phase::Waiting) {
        permission::started = lv_tick_get();
        permission::phase = approvePeer && approvePeer(telemetry.address)
                                ? permission::Phase::Waiting : permission::Phase::Failed;
        draw();
      }
      return;
    }
    if (abs(dx) >= 48 && abs(dx) >= 2 * abs(dy)) {
      if (controlPage) {
        int current = seatPage ? 2 : optionsPage ? 1 : 0;
        int next = LV_CLAMP(0, current + (dx < 0 ? 1 : -1), 2);
        if (current != next) {
          seatPage = next == 2;
          optionsPage = next == 1;
          transitionPanel(dx < 0 ? slideFrame::Motion::Left : slideFrame::Motion::Right);
        }
      } else
        stepPage(dx < 0 ? 1 : -1);
    } else if (controlPage && moved)
      return;
    else if (controlPage && seatPage) {
      return;
    } else if (controlPage && optionsPage) {
      options::tap(sx, sy, x, y);
    } else if (controlPage && telemetry.trusted && abs(sy - 184) <= 61 && abs(y - 184) <= 61) {
      for (int i = 0; i < 3; i++) {
        const int cx = 105 + i * 128;
        if (abs(sx - cx) <= 60 && abs(x - cx) <= 60 && telemetry.switches[i] >= 0 && toggleP4)
          toggleP4(i, !telemetry.switches[i]);
      }
    } else if (mouseTap && abs(dx) <= 4 && abs(dy) <= 4) {
      stepPage(1);
    }
    return;
  }
  if (moved || abs(dx) > 6 || abs(dy) > 6)
    return;
  if (x >= 113 && x <= 331 && (abs(y - 184) <= 22 || abs(y - 239) <= 22))
    set(abs(y - 184) <= 22 ? Bright : Volume, (x - 113) * 100 / 218);
  else if (abs(y - 299) <= 22 && abs(x - 150) <= 80)
    set(Wifi, !state.wifi);
  else if (abs(y - 299) <= 22 && abs(x - 317) <= 80)
    set(Bluetooth, !state.bt);
  else if (abs(y - 359) <= 20) {
    for (int i = 0; i < 3; ++i)
      if (abs(x - (132 + 101 * i)) <= 47)
        set(Skin, i);
  }
  if (store)
    store();
}
// 接收当前 BLE 会话的遥测快照并刷新 UI。
// 约定：丢弃旧会话数据。
// 只刷新当前页面实际变化的字段。
static void receiveTelemetry(const Telemetry &sample) {
  if (!state.bt || sample.session != bluetoothSession.load())
    return;
  const auto before = cover();
  // 连接变化时，旧页面的按下动作不能在新设备上松开并生效。
  const bool peerChanged = sample.connection != telemetry.connection ||
      sample.online != telemetry.online || sample.trusted != telemetry.trusted ||
      strcmp(sample.address, telemetry.address) || strcmp(sample.replaced, telemetry.replaced);
  if (peerChanged) {
    permission::phase = permission::Phase::Ready;
    // 断线后可能在松手前又回到同一页，仅比较起止画面会误认成一次有效点击。
    // 取消所有页面的旧触摸，重新按下时由 begin 建立新的手势。
    pressed = false;
    drag = -1;
    if (controlPage) {
      seatPage = optionsPage = false;
      ++firstControlGeneration;
    }
  }
  const bool seatChanged =
      sample.trusted != telemetry.trusted || sample.seat.supported != telemetry.seat.supported ||
      sample.seat.templateSeen != telemetry.seat.templateSeen || sample.seat.notice != telemetry.seat.notice;
  bool controlsChanged =
      sample.trusted != telemetry.trusted || strcmp(sample.address, telemetry.address) ||
      sample.status != telemetry.status || memcmp(sample.can, telemetry.can, sizeof(sample.can)) ||
      memcmp(sample.switches, telemetry.switches, sizeof(sample.switches));
  const bool optionsChanged =
      sample.trusted != telemetry.trusted || sample.vehicle.gear != telemetry.vehicle.gear ||
      sample.optionReplyId != telemetry.optionReplyId || sample.optionNotice != telemetry.optionNotice ||
      memcmp(sample.options, telemetry.options, sizeof(sample.options));
  telemetry = sample;
  // 旧批次可能在队列中等待过，进入界面前再次核对原始时间。
  telemetry.vehicle.expireEnergy(lv_tick_get());
  // 缓存快照重新入队时仍按最初采样时间判断，不能靠重新收到消息延长寿命。
  if (telemetry.vehicleSampled && runtimePolicy::vehicleExpired(telemetry.vehicleSampledAt, lv_tick_get())) {
    telemetry.vehicle = cluster::Readings{};
    telemetry.vehicleSampled = false;
  }
  if (!telemetry.vehicleSampled || !telemetry.online) {
    clearCanStatus();
    controlsChanged = true;
  }
  if (before != cover() || (peerChanged && controlPage)) {
    draw();
    return;
  }
  if (cover() != Cover::dashboard)
    return;
  // 座椅页只刷新状态，不因每次后台时间戳变化而删除并重建长按目标。
  if (controlPage && seatPage) {
    if (seatChanged)
      seat::refreshState();
    return;
  }
  if (controlPage && optionsPage) {
    if (optionsChanged)
      options::refresh();
    return;
  }
  if (!opened && (!controlPage || controlsChanged))
    draw();
}
} // 命名空间结束
