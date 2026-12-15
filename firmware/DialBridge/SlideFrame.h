#pragma once
#include <cstdint>
#include <cstring>

// 方向指画面在屏幕上的移动方向，和手指的滑动方向一致。
namespace slideFrame {
enum class Motion : uint8_t { Left, Right, Up, Down };

// 仪表、设置面板和车机子页共用相同的缓出曲线。按实际耗时推进，慢帧不追赶。
inline int offset(uint32_t elapsedUs, int size) {
  if (elapsedUs >= 218000u) return size;
  const float remaining = (218000u - elapsedUs) / 240000.f;
  return int((1.f - remaining * remaining) * size + 0.5f);
}

// 将矩形屏幕的一行拼入复用的发送缓冲。位移从零到屏幕宽度或高度，首尾不越界。
// 纵向滚动时每行来自单张图，无需临时整帧，也不需要逐像素处理。
template<class Pixel>
inline void copyRow(Pixel *dest, const Pixel *oldFrame, const Pixel *newFrame,
                    int width, int height, int y, int shift, Motion motion) {
  if (motion == Motion::Up || motion == Motion::Down) {
    const int source = motion == Motion::Up ? y + shift : y - shift;
    if (source < 0)
      memcpy(dest, newFrame + (source + height) * width, width * sizeof(Pixel));
    else if (source >= height)
      memcpy(dest, newFrame + (source - height) * width, width * sizeof(Pixel));
    else
      memcpy(dest, oldFrame + source * width, width * sizeof(Pixel));
    return;
  }
  // 水平滚动把左图的右半段与右图的左半段拼接，零长度时不读取源指针。
  const bool left = motion == Motion::Left;
  const int first = left ? width - shift : shift;
  const int row = y * width;
  if (first)
    memcpy(dest, (left ? oldFrame : newFrame) + row + (width - first), first * sizeof(Pixel));
  if (first < width)
    memcpy(dest + first, (left ? newFrame : oldFrame) + row, (width - first) * sizeof(Pixel));
}
}
