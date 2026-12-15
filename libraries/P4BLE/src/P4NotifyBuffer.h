#pragma once
// 一次通知可能分散在多个缓冲段中。只在回调执行期间借用返回指针。
// 连续数据直接交给调用者，分段数据必须完整拼接后才能交付。
static uint8_t *p4NotificationBytes(os_mbuf *packet, uint8_t *scratch, uint16_t capacity,
                                    uint16_t &length) {
  length = 0;
  if (!packet) return nullptr;
  const auto total = os_mbuf_len(packet);
  if (total > capacity || total < packet->om_len) return nullptr;
  if (total == packet->om_len) {
    length = total;
    return packet->om_data;
  }
  if (os_mbuf_copydata(packet, 0, total, scratch) != 0) return nullptr;
  length = total;
  return scratch;
}
