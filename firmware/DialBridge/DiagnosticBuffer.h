#pragma once
// 诊断数据单独使用板载外部内存。原始报文和字段索引合并分配、统一回收。
// 只在蓝牙任务中使用，不改变其他任务的内存分配方式。
#define JSMN_STATIC
#define JSMN_STRICT
#define JSMN_PARENT_LINKS
#include <jsmn.h>
#undef JSMN_PARENT_LINKS
#undef JSMN_STRICT
#undef JSMN_STATIC

struct DiagnosticBuffer {
  // 记录中的最大样本约六千字节，预留接口扩展余量。
  static constexpr size_t capacity = 12288;
  static constexpr size_t maxTokens = 768;
  char bytes[capacity + 1];
  jsmntok_t tokens[maxTokens];
  size_t used = 0;
  bool skipped = false;

  // 兼容收包器的清空及预留操作。超长报文只计数，仍然消费完整帧以保持连接同步。
  void clear() { used = 0; skipped = false; }
  bool reserve(size_t expected) { skipped = expected > capacity; return true; }
  size_t length() const { return used; }
  bool concat(const char *part, size_t count) {
    if (!skipped) {
      if (used > capacity || count > capacity - used) return false;
      memcpy(bytes + used, part, count);
    }
    used += count;
    return true;
  }

  // 字段名与枚举值必须完整匹配，避免前缀碰撞。
  bool equals(const jsmntok_t &t, const char *value) const {
    const size_t len = t.end - t.start;
    return len == strlen(value) && !memcmp(bytes + t.start, value, len);
  }

  // 仅复制允许的版本号和复位标识字符，不能把原始报文直接拼到网页响应里。
  void name(char *out, size_t limit, const jsmntok_t &t) const {
    size_t len = t.end - t.start;
    if (t.type != JSMN_STRING || len >= limit) return;
    for (int i=t.start; i<t.end; ++i) {
      const unsigned char c = bytes[i];
      if (!isalnum(c) && !strchr("-_.", c)) return;
    }
    memcpy(out, bytes + t.start, len);
    out[len] = 0;
  }

  // 转换库还接受十六进制和不完整的小数。先按接口约定核对十进制格式。
  bool decimal(const jsmntok_t &t) const {
    int i = t.start;
    const int end = t.end;
    auto digit = [&]() { return i < end && bytes[i] >= '0' && bytes[i] <= '9'; };
    if (i < end && bytes[i] == '-') ++i;
    if (!digit()) return false;
    if (bytes[i] == '0') ++i;
    else while (digit()) ++i;
    if (i < end && bytes[i] == '.') {
      ++i;
      if (!digit()) return false;
      while (digit()) ++i;
    }
    if (i < end && (bytes[i] == 'e' || bytes[i] == 'E')) {
      ++i;
      if (i < end && (bytes[i] == '+' || bytes[i] == '-')) ++i;
      if (!digit()) return false;
      while (digit()) ++i;
    }
    return i == end;
  }

  // 七个已知字段各用一位，重复字段可能互相矛盾，整份响应不再采用。
  enum Field : unsigned {
    Heap = 1, Version = 2, LargestBlock = 4, ResetReason = 8,
    Ok = 16, Seen = 32, ChipTemperature = 64
  };
  unsigned fieldBit(const jsmntok_t &key) const {
    switch (bytes[key.start]) {
      case 'f': return equals(key,"freeHeap") ? Heap : equals(key,"fwVersion") ? Version : 0;
      case 'l': return equals(key,"largestHeapBlock") ? LargestBlock : equals(key,"lastResetReasonName") ? ResetReason : 0;
      case 'o': return equals(key,"ok") ? Ok : 0;
      case 's': return equals(key,"seen") ? Seen : 0;
      case 'c': return equals(key,"chipTempC") ? ChipTemperature : 0;
      default: return 0;
    }
  }

  // 内存计数只接受非负十进制整数，拒绝溢出和带单位的字符串。
  int byteCount(const jsmntok_t &t) const {
    if (t.type != JSMN_PRIMITIVE || t.end == t.start) return -1;
    int value = 0;
    for (int i=t.start; i<t.end; ++i) {
      int digit = bytes[i] - '0';
      if (digit < 0 || digit > 9 || value > (2147483647 - digit) / 10) return -1;
      value = value * 10 + digit;
    }
    return value;
  }

  // 只读取根对象的直接属性。重启历史等嵌套对象中的同名字段不能覆盖当前值。
  bool parse(Reading &out, bool stats) {
    if (skipped || !used || used > capacity || memchr(bytes, 0, used)) return false;
    bytes[used] = 0;
    jsmn_parser parser;
    jsmn_init(&parser);
    int count = jsmn_parse(&parser, bytes, used, tokens, maxTokens);
    if (count < 1 || tokens[0].type != JSMN_OBJECT || tokens[count-1].end > tokens[0].end)
      return false;
    unsigned fields = 0;
    bool ok = false, seen = false;
    int temp = -1000;
    for (int i=1; i<count; ++i) {
      const auto &key = tokens[i];
      if (key.parent != 0) continue;
      if (key.type != JSMN_STRING || key.size != 1 || i+1 >= count || tokens[i+1].parent != i) return false;
      const unsigned bit = fieldBit(key);
      if (fields & bit) return false;
      fields |= bit;
      const auto &v = tokens[i+1];
      // 只允许逗号连接相邻字段，末项后必须直接结束根对象。
      int pos = v.end + (v.type == JSMN_STRING ? 1 : 0);
      while (pos < tokens[0].end && isspace((unsigned char)bytes[pos])) ++pos;
      if (pos >= tokens[0].end || (bytes[pos] != ',' && bytes[pos] != '}')) return false;
      if (bytes[pos] == ',') {
        ++pos;
        while (pos < tokens[0].end && isspace((unsigned char)bytes[pos])) ++pos;
        if (pos >= tokens[0].end || bytes[pos] != '"') return false;
      }
      if (v.type == JSMN_PRIMITIVE && !equals(v,"true") && !equals(v,"false") &&
          !equals(v,"null") && !decimal(v)) return false;
      if (stats) {
        if (bit == Heap) out.heap = byteCount(v);
        else if (bit == LargestBlock) out.largest = byteCount(v);
        else if (bit == Version) name(out.version,sizeof out.version,v);
        else if (bit == ResetReason) name(out.reset,sizeof out.reset,v);
      } else if (v.type == JSMN_PRIMITIVE) {
        if (bit == Ok) ok = equals(v,"true");
        else if (bit == Seen) seen = equals(v,"true");
        else if (bit == ChipTemperature && v.end-v.start <= 20) {
          char *end = nullptr;
          const double n = strtod(bytes+v.start,&end);
          if (end == bytes+v.end && n > -100 && n < 200) temp = int(lround(n*10));
        }
      }
    }
    if (!stats && ok && seen) out.temp10 = temp;
    return true;
  }
};
