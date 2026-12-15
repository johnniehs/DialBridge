// 保存一次水平滑动的起点，并在释放时判断方向。
// 位移太短或纵向分量过大时保持原页面。
// 只负责手势判断，不负责创建、删除或动画切换页面。
#pragma once
#include <cstdlib>

class PageSwipe {
public:
  // 记录一个水平翻页手势的起点。
  // 约定：坐标单位为像素。
  // 下一次 finish 或 cancel 结束这次追踪。
  void begin(int x, int y) {
    active = true;
    originX = x;
    originY = y;
  }
  // 丢弃尚未完成的翻页手势。
  // 约定：只清除追踪标志，不改变当前页。
  void cancel() {
    active = false;
  }
  // 查询是否正在追踪触摸。
  // 约定：只读访问，不推进手势状态。
  bool tracking() const {
    return active;
  }
  // 按距离和方向决定是否选择行程页。
  // 约定：不足 48 像素或过于倾斜时保留传入的 trip 值。
  bool finish(int x, int y, bool trip) {
    // 没有记录按下起点时，孤立的释放事件不能触发翻页。
    // 直接返回调用者传入的当前页状态。
    if (!active)
      return trip;
    // 先结束追踪，再计算结果，保证同一次释放不会被重复消费。
    cancel();
    int dx = x - originX, dy = y - originY;
    // 横向至少移动四十八像素，并且横向距离至少为纵向的两倍。
    // 这样排除轻点、手抖及明显上下滑动，减少开关点击被误判为翻页。
    if (std::abs(dx) < 48 || std::abs(dx) < 2 * std::abs(dy))
      return trip;
    return dx < 0;
  }

private:
  // active：是否正在追踪一个尚未释放的手势。
  bool active = false;
  // originX/originY：起始坐标，单位像素，不随移动样本更新。
  int originX = 0, originY = 0;
};
