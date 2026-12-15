// 这是 Arduino 程序入口，负责把屏幕、触摸、电源与各业务模块连接起来。
// 启动阶段完成一次性初始化，主循环持续处理输入和显示。
// 耗时的蓝牙请求交给独立任务，避免等待车机响应时阻塞触摸。
// 阅读顺序建议为启动函数、主循环、触摸与按键，再看显示刷新和诊断接口。
#include <Arduino_GFX_Library.h>
#include <Wire.h>
#include <time.h>
#include <esp_timer.h>
#include <sys/time.h>
#include <TouchDrvCSTXXX.hpp>

// touch：触摸芯片驱动，负责读取坐标，不直接决定页面动作。
static TouchDrvCST92xx touch;

// touchReady：触摸初始化成功。
// panelReady：屏幕初始化成功。
static bool touchReady, panelReady;
#include "pin_config.h"
#include "QuickSettings.h"
#include "P4Link.h"
#include <XPowersLib.h>
#include <Preferences.h>
#include <WiFi.h>
#include "PhonePortal.h"

// 页面编号随日志保存，已有编号保持不变。弹层优先于下方的仪表。
static uint8_t currentLogPage() {
  if (quick::booting) return 8;
  if (quick::opened) return 4;
  if (quick::controlPage) return quick::seatPage ? 7 : quick::optionsPage ? 6 : 5;
  return quick::minimalPage ? 2 : quick::trip ? 3 : 1;
}
#include <esp32-hal-bt.h>
#include <esp32-hal-alloc-ble-mem.h>
// pmu：AXP2101 电源管理驱动，读取电池及电源键事件。
static XPowersPMU pmu;
// prefs：round-config 命名空间的非易失设置存储句柄。
static Preferences prefs;
// bootAt：启动画面开始时的毫秒计数，不是日历时间。
static uint32_t bootAt;
// pmuReady：电源芯片可用。
// codecReady：音量寄存器读写成功
// nvsReady：设置存储已打开。
static bool pmuReady, codecReady, nvsReady;
// bus：屏幕四线数据 QSPI 总线对象。
// 引脚来自本板 pin_config.h。
Arduino_ESP32QSPI bus(LCD_CS, LCD_SCLK, LCD_SDIO0, LCD_SDIO1, LCD_SDIO2, LCD_SDIO3);
// panel：CO5300 屏幕驱动。
// UI 任务通过它发送 RGB565 像素。
Arduino_CO5300 panel(&bus, LCD_RESET, 0, LCD_WIDTH, LCD_HEIGHT, 6, 0, 0, 0);
// pixels：466×16 像素临时带缓冲，供 LVGL 刷新和翻屏输出复用。
static lv_color_t pixels[LCD_WIDTH * 16];

// 对象池在整个运行期由图形库独占。只有普通对象放到外部内存，
// 上方直接参与屏幕传输的像素缓冲仍留在内部，避免改变传输时序。
static void *graphicsPool = nullptr;
// 供图形库从其初始化代码中取得内存池地址，调用者不负责释放。
extern "C" void *dial_graphics_pool(void) {
  return graphicsPool;
}
// buffer：LVGL 像素缓冲描述，不额外拥有一份像素数组。
static lv_disp_draw_buf_t buffer;
// driver：LVGL 显示驱动配置，包含分辨率及刷新回调。
static lv_disp_drv_t driver;
// 将待刷新区域扩展到屏幕要求的偶数边界。
// 约定：直接修改 a。
// 右下坐标为包含端点，不是宽高。
static void alignArea(lv_disp_drv_t *, lv_area_t *a) {
  a->x1 &= ~1;
  a->y1 &= ~1;
  a->x2 |= 1;
  a->y2 |= 1;
}
// 一次完整 LVGL 刷新记一个样本，必须等所有像素带发送完毕。
struct SlideTiming {
  uint32_t began, last, transfer, contact;
  unsigned frames;
  uint32_t intervals[40], transfers[40];
  bool active;
};
// timing：最近一次翻屏的帧时间与传输统计，由 UI 任务更新。
static SlideTiming timing{};
// touchStartUs：手势开始对应的微秒计数，用于估算触摸到显示的延迟。
static uint32_t touchStartUs;
// trimRound：是否省略圆形屏幕外不可见像素。
// 同时选择缓存翻屏路径。
static bool trimRound = true;
// 每个过渡分配一个序号，串口可据此判断新指令是否真正触发动画。
static uint32_t motionSequence;
// visibleLeft：每一行可跳过的左侧像素数。
// 左右对称且保持偶数对齐。
static uint16_t visibleLeft[LCD_HEIGHT];
// 开始记录一次翻屏动画的耗时。
// 约定：清空上一轮统计。
// 时间单位为微秒。
static void startTiming() {
  ++motionSequence;
  timing = {};
  timing.began = micros();
  timing.contact = touchStartUs;
  timing.active = true;
}
// shadow：当前页 PSRAM 像素缓存。
// outgoing：翻屏前旧页缓存
// 启动时分配，循环中不重复分配。
static lv_color_t *shadow, *outgoing;
// compositing：正在用两张缓存合成翻屏。
// 此时普通 flush 只更新缓存。
static bool compositing = false;
// animationStart：缓存翻屏开始的微秒计数。
static uint32_t animationStart;
// 当前帧的移动方向，硬件和模拟器使用同一套行合成规则。
static slideFrame::Motion slideDirection;
// 把一条 RGB565 像素带发送到屏幕。
// 约定：可原地压紧不可见圆角区域。
// 调用方不能假定 p 内容保持不变。
static void sendStrip(const lv_area_t *a, lv_color_t *p) {
  int x = a->x1, w = lv_area_get_width(a), h = lv_area_get_height(a);
  // 只裁整宽像素带。
  // 距离屏幕水平中心最近的一行拥有最长可见弦宽。
  // 只裁剪整宽像素带：局部脏矩形已经包含自己的横向偏移，再裁一次会错位。
  if (trimRound && w == LCD_WIDTH) {
    int row = std::max(int(a->y1), std::min(LCD_HEIGHT / 2, int(a->y2)));
    int skip = visibleLeft[row];
    if (skip) {
      int stride = w;
      x += skip;
      w -= 2 * skip;
      for (int y = 0; y < h; y++)
        memmove(p + y * w, p + y * stride + skip, w * sizeof(*p));
    }
  }
#if LV_COLOR_16_SWAP
  panel.draw16bitBeRGBBitmap(x, a->y1, &p->full, w, h);
#else
  panel.draw16bitRGBBitmap(x, a->y1, &p->full, w, h);
#endif
}
// 记录完整刷新帧的间隔和传输耗时。
// 约定：end 为微秒时间。
// 最多保留 40 帧，避免统计数组越界。
static void completeFrame(uint32_t end) {
  if (!timing.active || timing.frames >= 40)
    return;
  auto i = timing.frames++;
  timing.intervals[i] = end - (i ? timing.last : timing.began);
  timing.transfers[i] = timing.transfer;
  timing.transfer = 0;
  timing.last = end;
}
// 把 LVGL 刷新结果交给硬件或翻屏缓存。
// 约定：无论是否直接传屏，都要通知 LVGL 本次像素带已处理。
static void flush(lv_disp_drv_t *d, const lv_area_t *a, lv_color_t *p) {
  int w = lv_area_get_width(a);
  // 先更新完整逻辑画面的缓存，再裁剪传输。
  // 这样翻屏不会把圆角裁剪后的像素当作全宽图。
  if (shadow) {
    for (int y = a->y1; y <= a->y2; y++)
      memcpy(shadow + y * LCD_WIDTH + a->x1, p + (y - a->y1) * w, w * sizeof(*p));
  }
  if (!compositing) {
    uint32_t start = micros();
    sendStrip(a, p);
    uint32_t end = micros();
    if (timing.active)
      timing.transfer += end - start;
    if (lv_disp_flush_is_last(d))
      completeFrame(end);
  }
  lv_disp_flush_ready(d);
}
// 开始重建前和实际交换缓存时使用同一个条件，兼容矩形调试模式。
static bool slideBuffersReady() {
  return trimRound && shadow && outgoing;
}
// 尝试用 PSRAM 缓存启动翻屏。
// 约定：成功返回 true 并接管旧屏释放。
// 缺少缓存时返回 false 走 LVGL 后备路径。
static bool loadSlide(lv_obj_t *next, slideFrame::Motion direction) {
  // 两个帧缓冲必须同时可用。
  // 只有一个时无法同时保留起始和目标画面。
  if (!slideBuffersReady())
    return false;
  std::swap(shadow, outgoing);
  compositing = true;
  slideDirection = direction;
  auto old = lv_scr_act();
  // 正常翻页复用活动屏，兼容传入独立新屏的调用方。
  // 同根时绝不能删除，旧画面仍由交换后的像素缓存保留。
  if (next != old) {
    lv_scr_load(next);
    lv_obj_del(old);
  }
  lv_obj_invalidate(next);
  lv_refr_now(nullptr);
  animationStart = micros();
  return true;
}
// 按已流逝时间合成并输出翻屏帧。
// 约定：缓存按 16 行分块输出。
// 进入连接遮挡时立即完成动画。
static void advanceSlide() {
  if (!compositing)
    return;
  uint32_t elapsed = micros() - animationStart;
  // 第一帧就产生可见位移，最后一帧精确落到目标页面。
  const bool vertical = slideDirection == slideFrame::Motion::Up ||
                        slideDirection == slideFrame::Motion::Down;
  const int size = vertical ? LCD_HEIGHT : LCD_WIDTH;
  // 断连时直接展示连接遮挡。面板本身也是合法目标，不再因为它出现而跳到末帧。
  const int shift = quick::cover() == quick::Cover::dashboard ?
                    slideFrame::offset(elapsed, size) : size;
  for (int y = 0; y < LCD_HEIGHT; y += 16) {
    int h = std::min(16, LCD_HEIGHT - y);
    for (int j = 0; j < h; ++j)
      slideFrame::copyRow(pixels + j * LCD_WIDTH, outgoing, shadow, LCD_WIDTH, LCD_HEIGHT,
                          y + j, shift, slideDirection);
    lv_area_t area = {0, (lv_coord_t)y, LCD_WIDTH - 1, (lv_coord_t)(y + h - 1)};
    uint32_t start = micros();
    sendStrip(&area, pixels);
    timing.transfer += micros() - start;
  }
  completeFrame(micros());
  // 完成帧必须准确落到新页，同时解除输入锁，避免动画看似结束但按键仍被屏蔽。
  if (shift >= size) {
    compositing = false;
    quick::sliding = false;
  }
}
// 输出最近翻屏的诊断数据。
// 约定：仅输出耗时与帧数。
// 压测脚本依赖当前字段格式。
static void printTiming() {
  Serial.printf("slide frames=%u touch_us=%lu trim=%u intervals=", timing.frames,
                (unsigned long)(timing.contact && timing.frames
                                    ? timing.began - timing.contact + timing.intervals[0]
                                    : 0),
                trimRound);
  for (unsigned i = 0; i < timing.frames; i++)
    Serial.printf("%s%lu", i ? "," : "", (unsigned long)timing.intervals[i]);
  Serial.print(" transfer=");
  for (unsigned i = 0; i < timing.frames; i++)
    Serial.printf("%s%lu", i ? "," : "", (unsigned long)timing.transfers[i]);
  Serial.println();
}
// 设置音频芯片的输出音量并读回确认。
// 约定：percent 由 UI 限制在 0 到 100。
// I2C 写入或读回失败返回 false。
static bool volume(int percent) {
  // 滑条按听感调节，零档静音，满档限制在数字零增益，避免高音量削波。
  uint8_t value = percent ? uint8_t(191 + lroundf(40.0f * log10f(percent / 100.0f))) : 0;
  Wire.beginTransmission(0x18);
  Wire.write(0x32);
  Wire.write(value);
  if (Wire.endTransmission() != 0)
    return false;
  Wire.beginTransmission(0x18);
  Wire.write(0x32);
  return Wire.endTransmission(false) == 0 && Wire.requestFrom((uint8_t)0x18, (uint8_t)1) == 1 &&
         Wire.read() == value;
}
#include "VoicePrompt.h"
// 仅在明确收到 USB 配置命令后保存网络凭据。
// 使用已保存的 Wi-Fi 信息连接校时网络。
// 约定：未配置或存储不可用时直接返回。
// 不把密码打印到串口。
static void joinClockNetwork() {
  if (!nvsReady || !prefs.isKey("clock-net"))
    return;
  String credentials = prefs.getString("clock-net", "");
  int split = credentials.indexOf('\t');
  if (split <= 0)
    return;
  WiFi.setAutoReconnect(true);
  WiFi.begin(credentials.substring(0, split).c_str(), credentials.substring(split + 1).c_str());
}
// 把一个显示板设置应用到实际硬件。
// 约定：返回是否接受。
// 蓝牙只更新工作任务的开关，不在 UI 内执行连接。
static bool applySetting(quick::Control c, int v) {
  switch (c) {
  case quick::Bright:
    panel.setBrightness(5 + (250 * v) / 100);
    return panelReady;
  case quick::Volume:
    codecReady = volume(v);
    return codecReady;
  case quick::Wifi: {
    if (!v) return portal::close();
    // 等当前遥测结束再启动热点。蓝牙异常时限制界面等待，保留原开关状态。
    linkp4::RadioWindow window(180);
    if (!window.acquired()) return false;
    return portal::open();
  }
  case quick::Bluetooth:
    if (!v) voice::cancel = true;
    linkp4::setEnabled(v != 0);
    return true;
  default:
    return true;
  }
}
// 把亮度、音量、皮肤和无线开关保存到 NVS。
// 约定：仅在打包数值变化时写入，减少闪存擦写。
static void saveSettings() {
  if (!nvsReady)
    return;
  auto &s = quick::state;
  uint32_t packed = s.bright | (s.volume << 7) | (s.skin << 14) | (s.bt << 17);
  // NVS 的写入有成本和寿命限制，因此相同设置不重复保存。
  if (prefs.getUInt("controls", UINT32_MAX) != packed)
    prefs.putUInt("controls", packed);
}
// 读取本屏板的电量与充电状态。
// 约定：不是车辆电量。
// 读数无效时保留未知值，触摸期间避免重建页面。
static void readPower() {
  quick::Power p;
  if (pmuReady) {
    bool present = pmu.isBatteryConnect();
    if (present) {
      int pct = pmu.getBatteryPercent();
      if (pct >= 0 && pct <= 100)
        p.percent = pct;
    }
    p.mode = !present ? 4 : pmu.isCharging() ? 1 : pmu.isVbusIn() ? 2 : 3;
  }
  if (p.mode != quick::power.mode || p.percent != quick::power.percent) {
    quick::power = p;
    if ((quick::opened || quick::booting) && !quick::pressed)
      quick::draw();
  }
}
// bootPin：BOOT 键 GPIO，按下为低电平。
static constexpr int bootPin = 0;
// shortPressMask：电源芯片短按中断位。
// 不能用它清除长按状态。
static constexpr uint8_t shortPressMask = XPOWERS_AXP2101_PKEY_SHORT_IRQ >> 8;
// powerKeyReady：PWR 短按中断是否成功启用。
static bool powerKeyReady;

// 读取并清除电源芯片的短按事件。
// 约定：只清除短按位，保留长按电源管理。
// I2C 失败返回 false。
static bool takePowerShortPress() {
  Wire.beginTransmission(AXP2101_SLAVE_ADDRESS);
  Wire.write(XPOWERS_AXP2101_INTSTS2);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom((uint8_t)AXP2101_SLAVE_ADDRESS, (uint8_t)1) != 1)
    return false;
  // 读到其他电源事件不应被当作短按，也不应顺带清除其他中断位。
  if (!(Wire.read() & shortPressMask))
    return false;
  // 只确认短按锁存位，写入 1 清除该位。
  Wire.beginTransmission(AXP2101_SLAVE_ADDRESS);
  Wire.write(XPOWERS_AXP2101_INTSTS2);
  Wire.write(shortPressMask);
  return Wire.endTransmission() == 0;
}
// 实体输入与 USB 模拟输入分别统计，以便压测时追查按键被忽略的原因。
// hwBoot：实体 BOOT 次数。
// hwPower：实体 PWR 次数
// contacts：触摸起点数。
// rejectedContacts：被过滤的触摸数。
// gestures：已完成有效手势数
// 不包含串口模拟输入。
static uint32_t hwBoot, hwPower, contacts, rejectedContacts, gestures;
// lastStartX/lastStartY：最近手势起点。
// lastEndX/lastEndY：终点，单位像素。
// lastSamples：最近手势收到的实际触摸样本数，用于区别噪声与连续按压。
static int lastStartX, lastStartY, lastEndX, lastEndY, lastSamples;
// inputAt：最近有效实体手势完成的毫秒计数。
static uint32_t inputAt;
// lastKey：最后一次按键处理结果的静态诊断文本，不需要释放。
static const char *lastKey = "none";
// 统一处理实体键和串口模拟键。
// 约定：physical 决定是否累计实体操作次数。
// 实际页面规则由 quick 处理。
static void panelKey(bool boot, bool physical) {
  if (physical) {
    if (boot)
      ++hwBoot;
    else
      ++hwPower;
  }
  if (quick::pressed)
    lastKey = "held";
  else if (quick::sliding)
    lastKey = "sliding";
  else if (quick::cover() != quick::Cover::dashboard)
    lastKey = "cover";
  else
    lastKey = boot ? "boot" : "power";
  if (boot)
    quick::shortBoot();
  else
    quick::shortPower();
}
// 轮询 BOOT 和 PWR，去抖后分发短按。
// 约定：now 为毫秒。
// BOOT 长按不作为页面点击，PWR 长按由电源芯片管理。
static void pollKeys(uint32_t now) {
  static bool raw = false, stable = false, armed = false;
  static uint32_t changed, down, lastPowerKey;
  bool pressed = digitalRead(bootPin) == LOW;
  if (pressed != raw) {
    raw = pressed;
    changed = now;
  }
  // 先等原始电平稳定 30ms，再认可按下或释放，过滤机械按键抖动。
  if (now - changed >= 30) {
    // 启动时若 BOOT 已被按住，不把首次松手误判为用户短按。
    // 先观察到稳定释放才启用。
    if (!raw && !stable)
      armed = true;
    if (raw != stable) {
      stable = raw;
      if (stable)
        down = now;
      else {
        if (armed && now - down < 700) {
          panelKey(true, true);
          Serial.println(quick::opened ? "BOOT: settings" : "BOOT: return");
        }
        armed = true;
      }
    }
  }
  if (powerKeyReady && now - lastPowerKey >= 35) {
    lastPowerKey = now;
    if (takePowerShortPress()) {
      panelKey(false, true);
      Serial.println(quick::controlPage ? "PWR: controls" : "PWR: return");
    }
  }
}
// 把系统时间格式化成屏幕上的小时和分钟。
// 约定：校时前显示 --:--。
// 仅字符串变化时请求重画。
static void readClock() {
  time_t now = time(nullptr);
  struct tm local{};
  char value[6] = "--:--";
  if (now >= 1704067200 && localtime_r(&now, &local))
    strftime(value, sizeof(value), "%H:%M", &local);
  if (strcmp(value, quick::boardClock)) {
    strcpy(quick::boardClock, value);
    if (!quick::opened && !quick::controlPage)
      quick::draw();
  }
}
// 校验并保存串口传入的校时网络信息。
// 约定：输入为 SSID、制表符、密码。
// 长度不合法或写入失败时拒绝。
static void configureClockNetwork(String data) {
  if (data.endsWith("\r"))
    data.remove(data.length() - 1);
  int split = data.indexOf('\t');
  if (!nvsReady || split < 1 || split > 32 || data.length() - split - 1 > 63) {
    Serial.println("Clock Wi-Fi configuration rejected");
    return;
  }
  if (!prefs.putString("clock-net", data)) {
    Serial.println("Clock Wi-Fi save failed");
    return;
  }
  // 仅显式串口配置使用原有联网校时模式，避免热点同时接入外部网络。
  if (!portal::close() || !WiFi.mode(WIFI_STA)) return;
  joinClockNetwork();
  quick::state.wifi = true;
  if (quick::opened) quick::draw();
  saveSettings();
  Serial.println("Clock Wi-Fi saved");
}
// 扫描 I2C 地址以辅助硬件排查。
// 约定：仅打印响应地址，不将发现设备自动识别成 RTC。
static void probeRtcAddresses() {
  Serial.print("I2C ACK:");
  for (int a = 8; a < 120; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0)
      Serial.printf(" %02X", a);
  }
  Serial.println();
}
// 校验串口时间戳后设置系统时钟。
// 约定：只接受限定日期范围内的整数秒。
// 非法尾随字符会被拒绝。
static void syncUsbClock(String stamp) {
  stamp.trim();
  char *end = nullptr;
  long long seconds = strtoll(stamp.c_str(), &end, 10);
  if (*end || seconds < 1704067200LL || seconds > 4102444799LL)
    return;
  struct timeval tv = {};
  tv.tv_sec = seconds;
  if (settimeofday(&tv, nullptr) == 0)
    readClock();
}
// 分行命令共用有上限的接收缓冲。
// 单字节诊断命令立即返回。
// 解析有长度上限的串口诊断命令。
// 约定：分行命令最多缓存 165 字节。
// 每轮最多读取 32 字节，避免阻塞 UI。
static int pollSerial() {
  static char line[166];
  static size_t used = 0;
  static int command = 0;
  static bool discard = false;
  for (int budget = 32; budget && Serial.available(); --budget) {
    int c = Serial.read();
    if (!command) {
      if (c == 'T' || c == 'W' || c == 'l' || c == 't' || c == 'X' || c == 'Y') {
        command = c;
        continue;
      }
      return c;
    }
    if (c != '\n') {
      if (c == 0 || used >= sizeof(line) - 1)
        discard = true;
      else if (!discard)
        line[used++] = char(c);
      continue;
    }
    if (used && line[used - 1] == '\r')
      --used;
    line[used] = 0;
    // 溢出命令整行丢弃，不执行被截短的前半段，避免截断文本变成另一条有效命令。
    if (!discard) {
      if (command == 'T')
        syncUsbClock(line);
      else if (command == 'W')
        configureClockNetwork(line);
      else if (command == 'l')
        linkp4::serialLogin(line);
      else if (command == 't' && !strncmp(line, "rust ", 5) && !quick::telemetry.replaced[0])
        linkp4::trustAddress(line + 5);
      else if (command == 'X' && quick::controlPage && quick::optionsPage && !quick::pressed) {
        // USB 模拟点击和真实触摸共用识别与授权路径。
        // 只接受两个范围内坐标，拒绝多余尾随内容。
        int x, y;
        char trailing;
        if (sscanf(line, "%d %d %c", &x, &y, &trailing) == 2 && x >= 0 && x < 466 && y >= 0 && y < 466) {
          quick::begin(x, y);
          quick::finish(x, y);
        }
      } else if (command == 'Y' && quick::seat::isVisible()) {
        // 有界 USB 输入夹具调用正常的触摸及长按状态机。
        char action[8], trailing;
        int x, y;
        if (!strcmp(line, "up")) {
          if (quick::pressed)
            quick::finish(quick::sx, quick::sy);
        } else if (sscanf(line, "%7s %d %d %c", action, &x, &y, &trailing) == 3 && x >= 0 && x < 466 &&
                   y >= 0 && y < 466) {
          if (!strcmp(action, "down") && !quick::pressed)
            quick::begin(x, y);
          else if (!strcmp(action, "move"))
            quick::move(x, y);
        }
      }
    } else
      Serial.println("Serial line rejected");
    memset(line, 0, sizeof(line));
    used = 0;
    discard = false;
    command = 0;
  }
  return -1;
}
// 初始化硬件、持久设置、画布和启动画面。
// 约定：Arduino 只调用一次。
// PSRAM 分配失败时释放半成品并使用后备显示路径。
void setup() {
  setenv("TZ", "CST-8", 1);
  tzset();
  pinMode(bootPin, INPUT_PULLUP);
  Serial.begin(115200);
  pinMode(PA, OUTPUT);
  voice::power(false);
  linkHistory::init();
  Wire.begin(IIC_SDA, IIC_SCL);
  // 先给图形对象保留固定容量，再分配可选的翻屏缓存。
  // 外部内存不可用时尝试内部内存，不能把空指针交给图形库。
  graphicsPool = heap_caps_malloc(LV_MEM_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!graphicsPool) {
    graphicsPool = heap_caps_malloc(LV_MEM_SIZE, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!graphicsPool) {
      // 两种内存都分配失败时停止初始化并让出处理器，避免图形库访问空地址。
      Serial.println("LVGL pool unavailable");
      for (;;) delay(1000);
    }
  }
  panelReady = panel.begin();
  panel.setBrightness(140);
  touch.setPins(TP_RST, TP_INT);
  touchReady = touch.begin(Wire, 0x5A, IIC_SDA, IIC_SCL);
  if (touchReady) {
    touch.setMaxCoordinates(LCD_WIDTH, LCD_HEIGHT);
    touch.setMirrorXY(true, true);
  }
  nvsReady = prefs.begin("round-config", false);
  upgrade::init();
  quick::firstBoot = nvsReady && !prefs.isKey("controls") && !prefs.getBool("boot-seen", false);
  auto &s = quick::state;
  uint32_t config = nvsReady ? prefs.getUInt("controls", 65u | (30u << 7)) : (65u | (30u << 7));
  s.bright = std::min(100, int(config & 127));
  s.volume = std::min(100, int((config >> 7) & 127));
  s.skin = std::min(2, int((config >> 14) & 3));
  WiFi.persistent(false);
  // 忽略旧版保存的无线开关，每次启动都由用户主动开启。
  s.wifi = false;
  s.bt = (config >> 17) & 1;
  applySetting(quick::Bright, s.bright);
  applySetting(quick::Volume, s.volume);
  pmuReady = pmu.begin(Wire, AXP2101_SLAVE_ADDRESS, IIC_SDA, IIC_SCL);
  if (pmuReady) {
    pmu.enableBattDetection();
    pmu.enableBattVoltageMeasure();
  }
  if (pmuReady) {
    powerKeyReady = pmu.enableIRQ(XPOWERS_AXP2101_PKEY_SHORT_IRQ);
    takePowerShortPress();
  }
  quick::apply = applySetting;
  quick::store = saveSettings;
  readPower();
  for (int y = 0; y < LCD_HEIGHT; y++) {
    float dy = std::max(0.0f, fabsf(y - (LCD_HEIGHT - 1) * 0.5f) - 1);
    // 保留两像素额外绘制并采用偶数对齐，避免圆形可见边缘缺像素。
    visibleLeft[y] =
        std::max(0, int(LCD_WIDTH * 0.5f - sqrtf(LCD_WIDTH * LCD_WIDTH * 0.25f - dy * dy)) - 2) & ~1;
  }
  constexpr size_t frameBytes = LCD_WIDTH * LCD_HEIGHT * sizeof(lv_color_t);
  shadow = (lv_color_t *)heap_caps_malloc(frameBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  outgoing = (lv_color_t *)heap_caps_malloc(frameBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  // 任一 PSRAM 分配失败就释放两者：保留半个缓存既浪费内存又不能完成翻屏。
  if (!shadow || !outgoing) {
    free(shadow);
    free(outgoing);
    shadow = outgoing = nullptr;
  }
  quick::onSlideStart = startTiming;
  quick::loadCachedSlide = loadSlide;
  quick::canReuseRoot = slideBuffersReady;
  lv_init();
  lv_disp_draw_buf_init(&buffer, pixels, nullptr, LCD_WIDTH * 16);
  lv_disp_drv_init(&driver);
  driver.hor_res = LCD_WIDTH;
  driver.ver_res = LCD_HEIGHT;
  driver.draw_buf = &buffer;
  driver.flush_cb = flush;
  driver.rounder_cb = alignArea;
  lv_disp_drv_register(&driver);
  quick::booting = true;
  bootAt = millis();
  if (quick::lowBattery())
    applySetting(quick::Bright, std::min(15, s.bright));
  quick::draw();
}
// 驱动触摸、按键、遥测、时间和显示刷新。
// 约定：UI 对象只在本任务修改。
// BLE 请求由独立任务执行。
void loop() {
  static uint32_t last, lastPoll, lastContact;
  static int endX, endY, firstX, firstY, samples;
  static bool multiple;
  static uint32_t lastPower;
  uint32_t now = millis();
  linkHistory::tick(currentLogPage(),quick::state.bt && quick::telemetry.online,linkp4::droppedPackets.load());
  lv_tick_inc(now - last);
  last = now;
  // 低电量时留在启动提示，直到电源条件允许。
  // 首次启动只延长展示，不重复写初始化状态。
  if (quick::booting && now - bootAt >= (quick::firstBoot ? 2400u : 1400u) && !quick::lowBattery()) {
    quick::booting = false;
    if (quick::firstBoot)
      prefs.putBool("boot-seen", true);
    auto &s = quick::state;
    applySetting(quick::Bright, s.bright);
    if (s.bt)
      applySetting(quick::Bluetooth, 1);
    linkp4::begin();
    if (upgrade::reopen && portal::open()) {
      quick::state.wifi = true;
      upgrade::reopenedAt = millis();
    }
    quick::draw();
  }
  if (upgrade::tick()) {
    lv_timer_handler();
    delay(10);
    return;
  }
  int input = pollSerial();
  // 台架通过串口临时关闭功放。重启或收到小写命令后恢复，不写入闪存。
  if (input == 'M' || input == 'm') {
    voice::benchMuted = input == 'M';
    if (input == 'M') voice::power(false);
  }
  if (input == 'H' || input == 'J')
    portal::probeHealth(input == 'H');
  // 手动导出与网页相同的内容，热点关闭时也可通过串口读取。
  if (input == 'L') portal::logs(nullptr);
  if (input == 'V')
    linkp4::capabilityProbe = true;
  if (input == 'I')
    probeRtcAddresses();
  static bool ntpStarted = false;
  if (!ntpStarted && quick::state.wifi && WiFi.status() == WL_CONNECTED) {
    configTzTime("CST-8", "ntp.aliyun.com", "pool.ntp.org");
    ntpStarted = true;
  }
  static uint32_t lastClock;
  if (now - lastClock >= 500) {
    lastClock = now;
    portal::tick();
    readClock();
  }
  if ((input == '>' || input == '<') && !quick::pressed) {
    // 从开关区域开始模拟滑动，以实际检验翻页与开关点击的区分。
    const int x = quick::controlPage && quick::optionsPage ? quick::options::x(0) : 233;
    const int y = quick::controlPage ? (quick::optionsPage ? quick::options::y(0) : 214) : 234;
    quick::begin(x, y);
    quick::finish(x + (input == '>' ? -100 : 100), y);
  }
  if (input == '^')
    panelKey(false, false);
  if (input == '~')
    panelKey(true, false);
  // 串口回归走与触屏一致的手势入口，不直接改面板可见状态。
  if ((input == 'U' || input == 'D') && !quick::pressed && !quick::sliding) {
    const bool up = input == 'U';
    quick::begin(233, up ? 320 : 120);
    quick::finish(233, up ? 120 : 320);
  }
  if (input == 'B' || input == 'b') {
    quick::set(quick::Bluetooth, input == 'B');
  }
  if (input == '[' || input == ']')
    trimRound = input == ']';
  if (input == '+' || input == '-')
    quick::set(quick::Wifi, input == '+');
  if (input == '?') {
    linkHistory::report();
    // 每对数字分别是已完整接收和未完整接收的请求次数。
    const auto &counts = requestMetrics;
    Serial.printf("requests regular=%u/%u stats=%u/%u temp=%u/%u links=%u\n",
                  counts.complete[0].load(), counts.failed[0].load(), counts.complete[1].load(),
                  counts.failed[1].load(), counts.complete[2].load(), counts.failed[2].load(),
                  counts.connections.load());
    Serial.printf("largeConfig=%u/%u\n", counts.largeOk.load(), counts.largeFail.load());
    // 只输出累计次数，不保存请求内容、凭据或蓝牙地址。
    const auto failures = [&](RequestFailure cause) {
      return counts.reasons[static_cast<unsigned>(cause)].load(std::memory_order_relaxed);
    };
    Serial.printf("failures send=%u response=%u rejected=%u disabled=%u reset=%u drops=%u disconnected=%u deadline=%u idle=%u\n",
                  failures(RequestFailure::Send), failures(RequestFailure::Response),
                  failures(RequestFailure::Rejected), failures(RequestFailure::Disabled),
                  failures(RequestFailure::Reset), failures(RequestFailure::Drops),
                  failures(RequestFailure::Disconnected), failures(RequestFailure::Deadline),
                  failures(RequestFailure::Idle));
    voice::report();
    // 底层通知拼接与应用队列丢包分开记录，便于定位响应缺字节的阶段。
    extern std::atomic<unsigned> p4JoinedNotifications, p4InvalidNotifications;
    Serial.printf("notify joined=%u invalid=%u\n", p4JoinedNotifications.load(), p4InvalidNotifications.load());
    Serial.printf("portal=%d clients=%u internal=%u block=%u diag=%d\n", portal::server != nullptr,
                  portal::server ? WiFi.softAPgetStationNum() : 0,
                  heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  linkp4::health::wanted.load());
    Serial.printf("wifi=%u mode=%d associated=%u status=%d\n", quick::state.wifi, int(WiFi.getMode()),
                  WiFi.status() == WL_CONNECTED, int(WiFi.status()));
    Serial.printf("input hwboot=%u hwpower=%u contacts=%u rejected=%u gestures=%u at=%u xy=%d,%d,%d,%d samples=%d held=%d key=%s\n",
                  hwBoot, hwPower, contacts, rejectedContacts, gestures, inputAt, lastStartX, lastStartY,
                  lastEndX, lastEndY, lastSamples, int(quick::pressed), lastKey);
    printTiming();
    Serial.printf("motion sequence=%lu busy=%u\n", (unsigned long)motionSequence, unsigned(quick::sliding));
    lv_mem_monitor_t memory{};
    lv_mem_monitor(&memory);
    Serial.printf("heap=%u largest=%u min=%u lvfree=%u lvblock=%u drops=%u\n", ESP.getFreeHeap(),
                  ESP.getMaxAllocHeap(), ESP.getMinFreeHeap(), unsigned(memory.free_size),
                  unsigned(memory.free_biggest_size), linkp4::droppedPackets.load());
    Serial.printf("Overlay mode=%d\n", int(quick::cover()));
    Serial.printf("Board clock %s UTC+8 epoch=%lld\n", quick::boardClock, (long long)time(nullptr));
    const auto &v = quick::telemetry.vehicle;
    // 台架没有真实车速，单独报告是否收到新批次，便于检查退出座椅页后的恢复。
    Serial.printf("vehicleSampled=%u\n", unsigned(quick::telemetry.vehicleSampled));
    Serial.printf("tripDistanceTenthsKm=%d\n", v.distanceTenthsKm);
    Serial.printf("vehicleSoc=%d rangeKm=%d\n", v.soc, v.rangeKm);
    Serial.printf("fflab=%u/%u\n", counts.energyOk.load(), counts.energyInvalid.load());
    Serial.printf("edgeLight=%u opacity=%u test=%u\n", edgeLight::sides, edgeLight::opacity, quick::lightTest);
    Serial.printf("tiresMbar=%d/%d/%d/%d\n", v.pressure[0], v.pressure[1], v.pressure[2], v.pressure[3]);
    Serial.printf("BLE=%s speed=%d gear=%c torque=%.2f pack=%.1f/%.1f ambient=%.1f CANlive=%d/%d/%d\n",
                  quick::telemetry.status, v.speed, v.gear ? v.gear : '-', v.torque, v.high, v.low, v.outside,
                  quick::telemetry.can[0][1], quick::telemetry.can[1][1], quick::telemetry.can[2][1]);
    Serial.printf("options heat=%d summon=%d restart=%d monitor=%d service=%d skin=%06x\n",
                  quick::telemetry.options[0], quick::telemetry.options[1], quick::telemetry.options[2],
                  quick::telemetry.options[3], quick::options::canService(),
                  quick::palette[quick::state.skin]);
    const char *page = linkHistory::pageName(currentLogPage());
    Serial.printf("extra strobe=%d smartshift=%d pending=%u reply=%u notice=%u\n",
                  quick::telemetry.options[quick::options::Strobe],
                  quick::telemetry.options[quick::options::SmartShift],
                  unsigned(quick::options::pendingId.load()), unsigned(quick::telemetry.optionReplyId),
                  unsigned(quick::telemetry.optionNotice));
    Serial.printf("seat supported=%d template=%d intent=%u failed=%u notice=%u trusted=%d ready=%d age=%u\n",
                  quick::telemetry.seat.supported, quick::telemetry.seat.templateSeen,
                  unsigned(seatControl::mailbox.intent.load()), unsigned(seatControl::mailbox.failed.load()),
                  unsigned(quick::telemetry.seat.notice), quick::telemetry.trusted,
                  quick::seat::canStartAdjustment(), uint32_t(millis() - quick::telemetry.seat.sampled));
    Serial.printf("CircularDemo p4-live-" DIAL_TAG " pwrKey=%d panel=%d touch=%d page=%s pmu=%d codec=%d battery=%d power=%d uptime=%llu\n",
                  powerKeyReady, panelReady, touchReady, page, pmuReady, codecReady, quick::power.percent,
                  quick::power.mode, static_cast<unsigned long long>(esp_timer_get_time() / 1000));
  }
  if (now - lastPower >= 2000) {
    lastPower = now;
    readPower();
  }
  if (touchReady && now - lastPoll >= 12) {
    lastPoll = now;
    constexpr int maxContacts = 2; // CST92xx 最多报告两个触摸点。
    int16_t x[maxContacts], y[maxContacts];
    int count = touch.getPoint(x, y, maxContacts);
    uint32_t sampled = millis();
    if (count && quick::sliding) {
      // 触摸芯片要求两次采样才确认按下，首个采样落在动画里也要一直忽略到离屏。
      multiple = true;
      samples = 0;
      lastContact = sampled;
    } else if (count) {
      bool stale = samples && sampled - lastContact > 150;
      lastContact = sampled;
      int px = x[0], py = y[0];
      bool bad = count != 1 || px < 0 || px > LCD_WIDTH || py < 0 || py > LCD_HEIGHT;
      bool jump = samples && (abs(px - endX) > 110 || abs(py - endY) > 110);
      // 多点、长间隔或坐标突跳都取消整次触摸，防止噪声把长按续成持续移动。
      if (bad || stale || jump) {
        if (!multiple)
          ++rejectedContacts;
        multiple = true;
        quick::pressed = false;
        samples = 0;
      }
      if (!multiple) {
        if (!samples) {
          firstX = px;
          firstY = py;
          ++contacts;
        }
        ++samples;
        endX = px;
        endY = py;
        // 要求至少两个连续有效样本才接受按下。
        // 单个孤立点按噪声处理。
        if (samples == 2)
          quick::begin(firstX, firstY);
        if (samples >= 2)
          quick::move(px, py);
      }
    } else if (sampled - lastContact >=
               ((samples >= 2 && abs(endX - firstX) >= 48 && abs(endX - firstX) >= 2 * abs(endY - firstY))
                    ? 36u
                    : 75u)) {
      if (samples >= 2 && !multiple && quick::pressed) {
        ++gestures;
        inputAt = sampled;
        lastStartX = firstX;
        lastStartY = firstY;
        lastEndX = endX;
        lastEndY = endY;
        lastSamples = samples;
        touchStartUs = micros() - (sampled - lastContact) * 1000u;
        quick::finish(endX, endY);
        touchStartUs = 0;
      } else if (samples == 1)
        ++rejectedContacts;
      samples = 0;
      multiple = false;
    }
  }
  // 触摸采样之后立刻检查座椅心跳，随后才处理遥测与绘制，缩短停止意图的发布延迟。
  quick::seat::pollHold(quick::pressed);
  linkp4::poll();
  voice::poll();
  quick::pollCover(now);
  pollKeys(now);
  quick::pollLight(now, input == 'K');
  lv_timer_handler();
  advanceSlide();
  if (!quick::sliding)
    timing.active = false;
  delay(quick::sliding ? 1 : 5);
}
