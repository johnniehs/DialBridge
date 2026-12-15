#pragma once
// 只包含数值和定长字符串，不保留解析对象中的指针。
struct Reading {
  int heap = -1, largest = -1, temp10 = -1000;
  char version[32] = {}, reset[36] = {};
  // 诊断缓存可在无人访问时保留很久，使用开机以来的完整毫秒数避免回绕。
  int64_t statsAt = 0, tempAt = 0;
  uint32_t session = 0;
};

// 只处理网页任务持有的副本，温度与系统统计按各自采样时刻失效。
static void expire(Reading &r, bool online, uint32_t session, int64_t currentMs) {
  if (!online || r.session != session) r = Reading{};
  if (currentMs - r.statsAt > 18000) {
    r.heap = r.largest = -1;
    r.version[0] = r.reset[0] = 0;
  }
  if (currentMs - r.tempAt > 18000) r.temp10 = -1000;
}
