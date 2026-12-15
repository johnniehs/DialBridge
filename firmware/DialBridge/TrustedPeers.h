#pragma once
#include <cstring>
#include <cctype>

namespace trust {
// 一个地址占十七个字符，两个地址之间用逗号分隔，末尾预留结束符。
struct Peers {
  char first[18]{};
  char second[18]{};

  // 逐位校验蓝牙地址，拒绝空地址、广播地址和不完整的字符串。
  static bool valid(const char *s) {
    if (!s || strlen(s) != 17 || !strcmp(s,"00:00:00:00:00:00") || same(s,"ff:ff:ff:ff:ff:ff"))
      return false;
    for (int i = 0; i < 17; ++i)
      if (i % 3 == 2 ? s[i] != ':' : !isxdigit((unsigned char)s[i]))
        return false;
    return true;
  }

  // 操作系统和蓝牙库对十六进制字母的大小写约定可能不同。
  static bool same(const char *a, const char *b) {
    while (*a && tolower((unsigned char)*a) == tolower((unsigned char)*b)) {
      ++a;
      ++b;
    }
    return !*a && !*b;
  }

  // 原版保存单地址。只有用户批准第二台后才写入双地址，不在启动时改写闪存。
  bool decode(const char *raw) {
    *this = {};
    size_t n = strlen(raw);
    if (n != 17 && (n != 35 || raw[17] != ','))
      return false;
    Peers candidate{};
    memcpy(candidate.first, raw, 17);
    if (n == 35)
      memcpy(candidate.second, raw + 18, 17);
    if (!valid(candidate.first) || (n == 35 && (!valid(candidate.second) ||
        same(candidate.first, candidate.second))))
      return false;
    *this = candidate;
    return true;
  }

  // 只用完整地址核对，界面上的尾号仅供用户辨认。
  bool contains(const char *addr) const {
    return valid(addr) && (same(first, addr) || same(second, addr));
  }

  // 两个名额都已使用时，只有用户看到并确认的最早授权地址才允许被替换。
  bool add(const char *addr, const char *expected) {
    if (!valid(addr) || contains(addr) || !same(second[0] ? first : "", expected))
      return false;
    if (second[0])
      strcpy(first, second);
    strcpy(first[0] ? second : first, addr);
    return true;
  }

  // 单键提交，避免断电时两条记录分别更新导致设备丢失。
  void encode(char (&out)[36]) const {
    strcpy(out, first);
    if (second[0]) {
      out[17] = ',';
      strcpy(out + 18, second);
    }
  }
};

// 两遍扫描共用一个计数器，无须在内存中复制整份广播列表。
struct Scan {
  int matches = 0, recognized = 0;
  bool previousVisible = false;

  // 第一遍统计相同服务的候选数，以及其中已有授权的数量。
  void count(bool previous, bool trusted) {
    ++matches;
    previousVisible |= previous;
    if (trusted)
      ++recognized;
  }

  // 第二遍决定是否尝试此设备。出现多个同优先级候选时保持等待。
  bool select(bool previous, bool trusted) const {
    if (previousVisible)
      return previous;
    if (recognized)
      return recognized == 1 && trusted;
    return matches == 1;
  }
};
}
