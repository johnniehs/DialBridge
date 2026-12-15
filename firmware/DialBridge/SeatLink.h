// 负责把界面座椅意图转换为蓝牙移动、续期和停止请求。
// 每轮优先检查是否必须停止，再考虑新移动，最后才读取能力信息。
// 接口接受移动不等于座椅物理移动；台架无车辆模板时尤其要区分。
#pragma once
// 本文件在 linkp4 内包含。
// 仅 BLE 工作任务读写该状态或发送 GATT。
// seatVisible：UI 发布的座椅页可见性。
// 后台据此优先执行座椅停止或续期。
static std::atomic<bool> seatVisible{false};
struct SeatWorker {
  // active：后台认为仍需停止的意图。
  // sentAt：最近移动发送时间
  // sampled：最近能力查询时间，均为毫秒。
  uint32_t active = 0, sentAt = 0, sampled = 0;
  // visible：工作任务上轮看到的页面可见性，用于检测首次进入。
  bool visible = false;
  // status：待发布给 UI 的座椅能力与操作反馈。
  seatControl::Status status;
};
// seatWorker：只由 BLE 工作任务修改的座椅请求状态，不能从 UI 直接写入。
static SeatWorker seatWorker;
// 在响应流不可信时尽力发送停止。
// 约定：没有确认不声称停止成功。
// 随后断开并依靠车端租期兜底。
static void seatEmergencyStop() {
  if (client && client->isConnected() && command) {
    // 在不可信流上尽力停止。
    // 该流之后不允许再发移动。
    char line[96];
    snprintf(line, sizeof(line), "api %u POST /api/seat/action?action=stop&side=R", ++sequence);
    sendLine(line);
    Serial.println("SEAT emergency-stop sent; confirmation unavailable");
  }
}
// 结束当前连接的座椅控制会话。
// 约定：标记旧意图失败并清空后台状态，防止重连后复播旧动作。
static void cancelSeatSession() {
  if (seatWorker.active)
    seatEmergencyStop();
  auto word = seatControl::mailbox.intent.load();
  if (word & 15u)
    seatControl::mailbox.failed = word;
  seatWorker = SeatWorker{};
}
// 解析座椅能力并标记样本时间。
// 约定：字段缺失保持 -1。
// root 由调用者释放。
static void seatReadStatus(cJSON *root) {
  seatWorker.status.supported = flag(field(root, "supported"));
  seatWorker.status.templateSeen = flag(field(root, "tmplSeen"));
  seatWorker.status.sampled = millis();
}
// 推进停止优先的座椅 BLE 状态机。
// 约定：只由 BLE 工作任务调用。
// 移动和停止使用 350ms 请求期限。
static void serviceSeat(quick::Telemetry &t, String &body) {
  using N = seatControl::Notice;
  auto &box = seatControl::mailbox;
  const uint32_t word = box.intent.load(), now = millis();
  // 先读取连接，再由下方的实时校验重读意图版本，防止跨两次按压拼接数据。
  const uint32_t sourceConnection = box.connection.load();
  const bool visible = seatVisible.load();
  // 首次进入页面时清除上次能力缓存，必须重新取得当前连接的支持状态。
  // 不能把另一轮连接留下的可用标记当作本轮允许操作的依据。
  if (visible && !seatWorker.visible) {
    seatWorker.sampled = 0;
    seatWorker.status = seatControl::Status{};
  }
  seatWorker.visible = visible;
  // 停止分支优先于任何新移动。
  // 离页、心跳过期、意图更新或失去信任都触发停止。
  if (seatWorker.active &&
      (!visible || !box.live(seatWorker.active, now) || word != seatWorker.active || !t.trusted)) {
    const uint32_t previous = seatWorker.active;
    // UI 卡顿恢复后可能收到旧接触的新样本。
    // 已经停止的版本不得恢复，只允许新按下产生动作。
    // 把已停止的 epoch 锁定为失败：UI 卡顿恢复后的旧触摸样本不能重新启动它。
    box.failed = previous;
    int code = request("/api/seat/action?action=stop&side=R", body, true, "", 350);
    // 只有接口状态成功才尝试解析正文；空指针由字段读取函数按未知处理。
    // 解析出的根节点在本分支使用完立即释放，不能把子节点指针保存到下一轮。
    auto root = code == 200 ? cJSON_Parse(body.c_str()) : nullptr;
    const bool confirmed = flag(field(root, "ok")) == 1;
    cJSON_Delete(root);
    Serial.printf("SEAT stop epoch=%u http=%d confirmed=%d\n", previous >> 4, code, confirmed);
    // 停止未确认时不假装成功：尝试紧急停止并断开连接，阻止继续续发移动。
    if (!confirmed) {
      seatEmergencyStop();
      if (client->isConnected())
        client->disconnect();
      seatWorker.status.notice = N::Unconfirmed;
    } else if (seatWorker.status.notice == N::Holding)
      seatWorker.status.notice = N::Stopped;
    // 清除的是后台仍需停止的动作记录，不是伪造车机已经成功停止。
    // 是否确认停止已经在上面的反馈状态中独立记录。
    seatWorker.active = 0;
    seatWorker.sampled = 0;
  } else if (visible && box.live(word, now)) {
    // 即使两块车机都已授权，也不能把上一块的座椅长按转给这一块。
    if (!t.connection || sourceConnection != t.connection ||
        !t.trusted || seatWorker.status.supported != 1) {
      box.failed = word;
      seatWorker.status.notice = N::Rejected;
    } else if (seatWorker.active != word || uint32_t(now - seatWorker.sentAt) >= seatControl::renewMs) {
      const int axis = int(word & 15u) - 1;
      char path[96];
      snprintf(path, sizeof(path), "/api/seat/action?action=move&side=R&mask=%u",
               unsigned(seatControl::masks[axis]));
      // 发送前记录活跃意图：即使用户在等待 HTTP 响应时松手，下轮仍知道需要发停止。
      seatWorker.active = word;
      seatWorker.sentAt = now;
      int code = request(path, body, true, "", 350);
      auto root = code == 200 ? cJSON_Parse(body.c_str()) : nullptr;
      const bool accepted = flag(field(root, "ok")) == 1;
      auto result = field(root, "result");
      Serial.printf("SEAT move epoch=%u mask=%u http=%d accepted=%d result=%s ms=%u\n", word >> 4,
                    unsigned(seatControl::masks[axis]), code, accepted,
                    cJSON_IsString(result) ? result->valuestring : "unknown", uint32_t(millis() - now));
      cJSON_Delete(root);
      seatWorker.status.sampled = millis();
      seatWorker.status.notice = accepted ? N::Holding : code ? N::Rejected : N::Unconfirmed;
      // 拒绝的长按需要用户重新按下。
      // 持续触摸不能造成无休止的自动重试。
      if (!accepted)
        box.failed = word;
      if (!code) {
        seatEmergencyStop();
        client->disconnect();
        seatWorker.active = 0;
      }
    }
  // 只有没有有效移动需要处理时才查询能力，避免状态查询延迟停止和续期。
  // 查询间隔为一千五百毫秒；查询失败后保持未知，不沿用旧支持状态。
  } else if (visible && (!seatWorker.sampled || uint32_t(now - seatWorker.sampled) >= 1500)) {
    seatWorker.sampled = now;
    seatWorker.status.supported = seatWorker.status.templateSeen = -1;
    if (request("/api/seat/stats", body, false, "", 1200) == 200) {
      auto root = cJSON_Parse(body.c_str());
      seatReadStatus(root);
      cJSON_Delete(root);
    }
  }
  t.seat = seatWorker.status;
}
