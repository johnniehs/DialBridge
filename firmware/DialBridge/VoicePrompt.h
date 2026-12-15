#pragma once
#include <driver/i2s_std.h>
#include "VoiceEvents.h"

// 两段录音直接从闪存读取，播放时不复制整段。
extern const uint8_t connectingVoice[], connectedVoice[];
extern const unsigned connectingSize, connectedSize;
namespace voice {
// 只有界面任务改变事件和待播提示，最多保留一条最新提示。
static VoiceEvents events;
static VoiceEvents::Cue pending;
// 播放任务只接管发送通道和功放，不访问界面或共享的外设控制总线。
static i2s_chan_handle_t output;
// 由播放任务结束前写入，界面任务仅在空闲时检查，防止重复停止已关闭的通道。
static bool running;
// 仅由界面任务维护，连接中断时不能继续播放已连接提示。
static VoiceEvents::Cue playing;
// 回收失败后限制重试频率，不在每一帧调用驱动。
static uint32_t retryAt;
static std::atomic<bool> busy{false}, cancel{false};
// 计数用于串口回归，分别记录完整播完、主动取消和硬件异常。
static std::atomic<unsigned> searches{0}, connections{0}, stopped{0}, errors{0};
static std::atomic<bool> amplifier{false};
// 台架静音不改用户音量。仍让音频任务发送原有数据，便于检查通道是否完整回收。
static std::atomic<bool> benchMuted{false};
// 每次实际开启功放都记录，避免串口低频采样漏掉很短的出声窗口。
static std::atomic<unsigned> powerOns{0};
static std::atomic<unsigned> channels{0};

// 控制板载功放。每次释放音频时钟之前先关闭功放，减少停播杂音。
static void power(bool on) {
  on = on && !benchMuted.load();
  if (on) ++powerOns;
  digitalWrite(PA, on ? HIGH : LOW);
  amplifier = on;
}

// 单一清理出口。未启动的通道直接删除，已经启动的通道先停止再删除。
static void release() {
  power(false);
  if (!output) return;
  if (running && i2s_channel_disable(output) != ESP_OK) {
    ++errors;
    retryAt = millis();
    return;
  }
  running = false;
  if (i2s_del_channel(output) == ESP_OK) {
    output = nullptr;
    channels = 0;
  } else {
    // 保留句柄，禁止覆盖后遗失未释放的驱动资源。
    ++errors;
    retryAt = millis();
  }
}

// 按照官方示例的时钟和音频格式设置播放路径，不创建麦克风接收通道。
static bool setupCodec() {
  static constexpr uint8_t init[][2] = {
    {0x00,0x1f},{0x00,0x00},{0x00,0x80},
    {0x01,0x3f},{0x02,0x00},{0x03,0x10},{0x04,0x10},{0x05,0x00},
    {0x06,0x03},{0x07,0x00},{0x08,0xff},{0x09,0x0c},{0x0a,0x0c},
    {0x0d,0x01},{0x0e,0x02},{0x12,0x00},{0x13,0x10},{0x37,0x08}
  };
  for (const auto &pair : init) {
    Wire.beginTransmission(0x18);
    Wire.write(pair, 2);
    if (Wire.endTransmission() != 0) return false;
  }
  return volume(quick::state.volume);
}

// 一次性播放任务。分块发送可在关闭蓝牙或静音时及时退出，写超时不会卡住主循环。
static void play(void *arg) {
  const bool online = uintptr_t(arg) == VoiceEvents::Online;
  const auto *data = online ? connectedVoice : connectingVoice;
  const unsigned size = online ? connectedSize : connectingSize;
  unsigned sent = 0;
  if (!cancel.load()) power(true);
  delay(20);
  while (sent < size && !cancel.load()) {
    const size_t chunk = std::min(1024u, size - sent);
    size_t written = 0;
    if (i2s_channel_write(output, data + sent, chunk, &written, 120) != ESP_OK || written != chunk)
      break;
    sent += written;
  }
  // 三块各八毫秒的发送缓冲需要排空，避免切掉最后一个音节。
  if (sent == size) delay(35);
  release();
  if (cancel.load()) ++stopped;
  else if (sent != size) ++errors;
  else if (online) ++connections;
  else ++searches;
  busy = false;
  vTaskDelete(nullptr);
}

// 只在有提示音时申请三块小缓冲和一个临时任务。任一步失败都退回静音状态。
static void start(VoiceEvents::Cue cue) {
  if (output) return;
  playing = cue;
  i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
  channel.dma_desc_num = 3;
  channel.dma_frame_num = 128;
  channel.auto_clear = true;
  if (i2s_new_channel(&channel, &output, nullptr) != ESP_OK) {
    ++errors;
    return;
  }
  channels = 1;
  i2s_std_config_t cfg = {};
  cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000);
  cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  cfg.gpio_cfg.mclk = gpio_num_t(PIN_ES7210_MCLK);
  cfg.gpio_cfg.bclk = gpio_num_t(PIN_ES7210_BCLK);
  cfg.gpio_cfg.ws = gpio_num_t(PIN_ES7210_LRCK);
  cfg.gpio_cfg.dout = gpio_num_t(PIN_ES8311_DOUT);
  cfg.gpio_cfg.din = I2S_GPIO_UNUSED;
  if (i2s_channel_init_std_mode(output, &cfg) != ESP_OK || i2s_channel_enable(output) != ESP_OK) {
    ++errors;
    release();
    return;
  }
  running = true;
  codecReady = setupCodec();
  cancel = false;
  busy = true;
  if (!codecReady || xTaskCreate(play, "Voice", 3072, reinterpret_cast<void *>(uintptr_t(cue)),
                                2, nullptr) != pdPASS) {
    ++errors;
    release();
    busy = false;
  }
}

// 由界面任务检查连接变化。静音和低电量时丢弃提示，恢复音量后不补播旧消息。
static void poll() {
  // 即使已静音或蓝牙已关闭，也必须完成上一轮清理。忙碌时句柄归播放任务独占。
  if (!busy.load() && output && uint32_t(millis() - retryAt) >= 1000) release();
  const bool enabled = !quick::booting && quick::state.bt;
  const bool online = quick::telemetry.online;
  if (!online && playing == VoiceEvents::Online) cancel = true;
  const auto next = events.poll(enabled, online, millis());
  if (!enabled || !quick::state.volume || quick::lowBattery()) {
    pending = VoiceEvents::Silent;
    cancel = true;
    return;
  }
  if (next != VoiceEvents::Silent) pending = next;
  if (!online && pending == VoiceEvents::Online) pending = VoiceEvents::Silent;
  if (!busy.load() && !output && pending != VoiceEvents::Silent) {
    const auto cue = pending;
    pending = VoiceEvents::Silent;
    start(cue);
  }
}

// 记录累计播报次数和当前资源状态，不打印音频内容。
static void report() {
  Serial.printf("audio muted=%u powerOns=%u\n", unsigned(benchMuted.load()), powerOns.load());
  Serial.printf("voice volume=%d searching=%u connected=%u busy=%d channels=%u amp=%d stopped=%u errors=%u\n",
                int(quick::state.volume), searches.load(), connections.load(), int(busy.load()),
                channels.load(), int(amplifier.load()), stopped.load(), errors.load());
}
}
