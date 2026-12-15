// 负责从写入请求进入读回验证，并生成对应反馈。
// 每个反馈绑定请求编号，避免上一次操作的迟到响应覆盖本次提示。
// 超时只说明结果未确认，既不能认定开启，也不能认定关闭。
#pragma once
// 在 quick 的 Telemetry 定义后包含。
// 状态只由 BLE 工作任务更新。
struct OptionReply {
  // id：回复所属请求编号。
  // changedAt：当前反馈阶段开始的毫秒时间。
  uint32_t id = 0, changedAt = 0;
  // notice：反馈阶段，如验证中、已关闭或未确认。
  OptionNotice notice = OptionNotice::None;
  // index：正在等待读回的选项索引。
  // -1 表示没有待验证字段。
  int index = -1;
  // desired：该请求期望的车端布尔值，仅用于比较，不当作实际读数。
  bool desired = false;

  // 记录一个无需继续读回的结果提示。
  // 约定：绑定请求编号和毫秒时间。
  // 清除上一次等待的选项索引。
  void start(uint32_t requestId, OptionNotice result, uint32_t now) {
    id = requestId;
    notice = result;
    changedAt = now;
    index = -1;
  }

  // 进入等待车端读回的状态。
  // 约定：option 与 value 是期望匹配的字段和值。
  // 不能仅凭 POST 成功显示完成。
  void verify(uint32_t requestId, int option, bool value, uint32_t now) {
    start(requestId, OptionNotice::Verifying, now);
    index = option;
    desired = value;
  }

  // 把匹配请求的验证结果写入遥测快照。
  // 约定：旧请求被取消即清空。
  // 4.5 秒未匹配显示未确认。
  void report(Telemetry &sample, uint32_t pending, uint32_t now) {
    // 先检查数组上界再访问遥测字段，异常索引直接重置整项反馈。
    // 负一是合法的无待验证状态，不应在这里当作损坏索引。
    if (index >= options::Count) {
      *this = OptionReply{};
      return;
    }
    if (index >= 0) {
      // 用户离页、取消或发起新请求后，旧编号不再属于当前界面。
      // 丢弃的是旧反馈，不代表能够撤回已经送到车机的写入。
      if (pending != id) {
        *this = OptionReply{};
        return;
      }
      // 先检查验证期限，再比较读回值；超过期限不把迟到结果冒充及时确认。
      // 读回值为负一时代表未知，自然不会匹配期望的零或一。
      if (now - changedAt >= 4500u)
        start(id, OptionNotice::Unconfirmed, now);
      else if (sample.options[index] == int(desired))
        start(id, desired ? OptionNotice::Enabled : OptionNotice::Disabled, now);
    }
    // 操作结束后的提示只保留四秒，避免旧成功提示长期挂在新读数旁边。
    // 清除提示不会改变遥测中的实际开关值。
    if (index < 0 && now - changedAt >= 4000u)
      notice = OptionNotice::None;
    if (notice != OptionNotice::None) {
      sample.optionReplyId = id;
      sample.optionNotice = notice;
    }
  }
};
