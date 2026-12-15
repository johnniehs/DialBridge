#pragma once
#include <cstring>
#include <cstddef>

namespace p4transport {
// 调用方已匹配请求编号。这里只接收三位状态码、空格和十进制正文长度。
// 按通知给出的实际长度读取，避免字符串中的零字节隐藏尾部数据。
inline bool responseFields(const char *data, size_t size, bool probe, int &code, int &expected) {
  if (!data || size < 5 || data[3] != ' ') return false;
  int status = 0;
  for (size_t i = 0; i < 3; ++i) {
    if (data[i] < '0' || data[i] > '9') return false;
    status = status * 10 + (data[i] - '0');
  }
  // 普通请求保留完整错误状态供调用者判断，恢复探测只接受成功响应。
  if (status < 100 || status > 599 || (probe && status != 200)) return false;
  int length = 0;
  const int limit = probe ? 8192 : 65536;
  for (size_t i = 4; i < size; ++i) {
    if (data[i] < '0' || data[i] > '9') return false;
    // 上一轮已限制长度，下一次乘十仍在整数范围内。
    length = length * 10 + (data[i] - '0');
    if (length > limit) return false;
  }
  // 恢复探测必须读到真实正文，空响应无法证明分片通道已经恢复。
  if (probe && !length) return false;
  // 所有字段通过才提交，失败时不能留下半个响应头。
  code = status;
  expected = length;
  return true;
}

// 记录可选系统统计最后一条通知是否完整匹配本次结束行。绝不能据此接受残缺正文。
inline bool statsEnd(const char *data, size_t size, const char *header, size_t missing) {
  if (!data || !header || !missing || size > 32) return false;
  while (size && (data[size-1]=='\r' || data[size-1]=='\n')) --size;
  const size_t prefix = strlen(header);
  return size == prefix+3 && !memcmp(data,header,prefix) && !memcmp(data+prefix,"end",3);
}
}
