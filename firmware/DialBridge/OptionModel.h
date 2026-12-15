// 集中定义车机选项编号、读写路径和本地操作规则。
// 选项编号用于数组索引和请求匹配，调整顺序时必须同步所有使用方。
// 路径字符串是车机协议的一部分，不能因注释语言调整而翻译。
#pragma once
// 本文件在 quick 内包含，遥测、渲染和 BLE 分派共用同一组选项编号。
namespace options {
enum Index { Heat, Summon, Restart, Monitor, Strobe, SmartShift, Count };
// actionBase：扩展选项在统一动作队列中的起始编号，前三项留给第一页开关。
constexpr int actionBase = 3;
// serviceAction：维护模式动作编号，位于普通开关编号之后，不是数组下标。
constexpr int serviceAction = actionBase + Count;
// 查询当前固件对某个选项的单向写入规则。
// 约定：这是本地行为约束，不代表 P4 接口本身只能关闭。
constexpr bool offOnly(int index) {
  //modify by hs
  //return index == Summon || index == Restart || index == Monitor;
  return false;
}
// 取得远光爆闪或智能换挡的读回路径。
// 约定：其他选项返回 nullptr，由各自的读取路径处理。
constexpr const char *statsPath(int index) {
  return index == Strobe ? "/api/lighting/stats" : index == SmartShift ? "/api/smartshift/stats" : nullptr;
}
// 取得扩展双向开关的写入路径。
// 约定：enabled 为目标值。
// 未知索引返回 nullptr，不能发送空路径。
constexpr const char *writePath(int index, bool enabled) {
  return index == Strobe
             ? (enabled ? "/api/lighting/update?highBeamStrobe=1" : "/api/lighting/update?highBeamStrobe=0")
         : index == SmartShift
             ? (enabled ? "/api/smartshift/update?enabled=1" : "/api/smartshift/update?enabled=0")
             : nullptr;
}
} // 命名空间结束
