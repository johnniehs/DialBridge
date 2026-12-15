#pragma once
#include <atomic>
#include <cstring>
// 每个已开始的请求只归入一种结束原因。计数保存在内存中，重新上电后归零。
enum class RequestFailure : unsigned {
  Send, Response, Rejected, Disabled, Reset, Drops, Disconnected, Deadline, Idle, Count
};
// 工作任务每次退出请求函数时只增加一个计数，尚未结束的请求不计入完成率。
struct RequestMetrics {
  // 各组依次为常规请求、系统统计、温度。完整指长度与结束符通过，不保证业务成功。
  std::atomic<unsigned> complete[3]{}, failed[3]{};
  // 记录成功建立的新连接，避免仅凭两次在线采样推断期间从未断线。
  std::atomic<unsigned> connections{0};
  // 大配置响应单独计数，仍计入常规请求，分析时不要把两组相加。
  std::atomic<unsigned> largeOk{0}, largeFail{0};
  // 仅统计自动轮询的协议识别结果，合法空读数不等于解析失败。
  std::atomic<unsigned> energyOk{0}, energyInvalid{0};
  // 即使串口观察程序暂时离线，仍可通过相邻两次读数计算期间的失败分布。
  std::atomic<unsigned> reasons[static_cast<unsigned>(RequestFailure::Count)]{};
};
static RequestMetrics requestMetrics;

// 自动对象覆盖所有提前返回分支，避免遗漏发送失败、超时和格式错误。
struct RequestResult {
  unsigned group;
  bool largeConfig;
  bool complete = false;
  RequestFailure failure = RequestFailure::Send;
  explicit RequestResult(const char *path)
      : group(!strcmp(path, "/api/system/stats") ? 1u :
              !strcmp(path, "/api/system/chip-temp") ? 2u : 0u),
        largeConfig(!strcmp(path, "/api/feifan/status")) {}
  ~RequestResult() {
    if (!complete)
      requestMetrics.reasons[static_cast<unsigned>(failure)].fetch_add(1, std::memory_order_relaxed);
    auto &count = complete ? requestMetrics.complete[group] : requestMetrics.failed[group];
    count.fetch_add(1, std::memory_order_relaxed);
    if (largeConfig)
      (complete ? requestMetrics.largeOk : requestMetrics.largeFail).fetch_add(1, std::memory_order_relaxed);
  }
};
