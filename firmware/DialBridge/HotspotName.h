#pragma once
#include <esp_mac.h>

namespace hotspot {
// 每次启动只生成一次，后续由热点、设置页和升级网页共同读取。
static char name[sizeof "DialBridge-0000"];

// 按地址的书写顺序拼成出厂编号，取十进制末四位，避免依赖处理器字节序。
static bool prepareName() {
  if (name[0]) return true;
  uint8_t mac[6];
  // 读不到出厂地址时禁止创建热点，避免多台设备都误用相同的默认名称。
  if (esp_efuse_mac_get_default(mac) != ESP_OK) return false;
  uint64_t id = 0;
  for (uint8_t octet : mac) id = (id << 8) | octet;
  snprintf(name, sizeof name, "DialBridge-%04u", unsigned(id % 10000));
  return true;
}
}
