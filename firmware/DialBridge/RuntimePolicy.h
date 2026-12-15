// 集中定义通信会话、命令寿命和车辆快照时效，供固件与主机测试共同使用。
// 时间差采用无符号减法，允许毫秒计数器正常回绕。
#pragma once
#include <cstdint>
#include <cstring>
namespace runtimePolicy {
// 以本轮发布时刻为起点。无符号差值可跨越毫秒计数回绕，超时后不能下溢。
inline uint32_t remainingIdleMs(uint32_t started, uint32_t now) {
  const uint32_t elapsed = now - started;
  return elapsed < 450u ? 450u - elapsed : 0u;
}

// vehicleLifetimeMs：整批车辆读数的最大本地年龄，不替代各接口的车端时效检查。
constexpr uint32_t vehicleLifetimeMs = 5000;
// 判断整批车辆数据是否过期；边界时刻即失效，不能再驱动行驶动画。
inline bool vehicleExpired(uint32_t sampledAt, uint32_t now) {
  // 后台可能在 UI 本轮取时之后刚发布数据；这几毫秒的先后差不能误判为超长过期。
  const uint32_t age = now - sampledAt;
  return age >= vehicleLifetimeMs && age < 0x80000000u;
}
// 检查命令的会话、页面与排队时间；调用方仍需校验权限及实际读回状态。
inline bool currentConnection(uint32_t source, uint32_t active) {
  // 零表示没有成功建立过连接，即使两个编号都为零也不能放行。
  return source != 0 && source == active;
}

// 毫秒时间差与会话号分别拦截超时和主动关闭蓝牙之前的命令。
inline bool commandCurrent(uint32_t queuedSession, uint32_t currentSession, uint32_t queuedAt,
                           uint32_t now, uint32_t lifetimeMs, bool pageVisible) {
  return queuedSession == currentSession && pageVisible && uint32_t(now - queuedAt) < lifetimeMs;
}
// 兼容 P4 的完整英文挡位名和单字母；空指针及未知字符串保持未知。
inline char gear(const char *name) {
  if (!name)
    return 0;
  if (!strcmp(name, "P") || !strcmp(name, "PARK"))
    return 'P';
  if (!strcmp(name, "R") || !strcmp(name, "REVERSE"))
    return 'R';
  if (!strcmp(name, "N") || !strcmp(name, "NEUTRAL"))
    return 'N';
  if (!strcmp(name, "D") || !strcmp(name, "DRIVE"))
    return 'D';
  return 0;
}
} // 命名空间结束
