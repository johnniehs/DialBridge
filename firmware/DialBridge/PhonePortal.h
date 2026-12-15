#pragma once
#include <esp_http_server.h>
#include <esp_netif.h>
#include "PortalPage.h"
#include "OtaUpdate.h"
#include "HotspotPassword.h"

namespace portal {
// 网页任务仅复制这些数值，绝不访问图形对象和蓝牙连接。
struct Snapshot {
  int battery, power, speed, can[6];
  unsigned color, drops, session;
  bool online;
  char gear;
};
static Snapshot current;
// 网页任务更新时间，显示任务读取它来启停诊断。
static std::atomic<uint32_t> lastDiagnostic{0};
static portMUX_TYPE guard = portMUX_INITIALIZER_UNLOCKED;
// 由显示任务调用，先在锁外组织数据，再一次性发布。
static void publish() {
  const auto &t = quick::telemetry;
  Snapshot s{};
  s.battery = quick::power.percent;
  s.power = quick::power.mode;
  s.color = quick::palette[quick::state.skin];
  s.drops = linkp4::droppedPackets.load();
  s.session = t.session;
  s.online = quick::state.bt && t.online;
  bool valid = s.online && t.vehicleSampled && !runtimePolicy::vehicleExpired(t.vehicleSampledAt, millis());
  s.speed = valid ? t.vehicle.speed : -1;
  s.gear = valid && t.vehicle.gear && strchr("PRND", t.vehicle.gear) ? t.vehicle.gear : '-';
  for (int i = 0; i < 6; ++i) s.can[i] = valid ? t.can[i/2][i%2] : -1;
  portENTER_CRITICAL(&guard);
  current = s;
  portEXIT_CRITICAL(&guard);
}

// 页面直接从闪存发送，手机负责解压、绘图和保存趋势。
static esp_err_t page(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
  return httpd_resp_send(req, reinterpret_cast<const char *>(portalPage), sizeof portalPage);
}

// 固定长度响应避免每次刷新都创建动态字符串。
static int formatStatus(char (&json)[512], bool diagnostics) {
  if (diagnostics) lastDiagnostic.store(millis());
  portENTER_CRITICAL(&guard);
  Snapshot s = current;
  portEXIT_CRITICAL(&guard);

  portENTER_CRITICAL(&linkp4::health::guard);
  auto r = linkp4::health::latest;
  portEXIT_CRITICAL(&linkp4::health::guard);
  linkp4::health::expire(r, s.online, s.session, esp_timer_get_time() / 1000);
  // 同时返回固件版本和本次开机编号，浏览器可辨别同版本重启与真正升级。
  return snprintf(json, sizeof json,
    R"({"firmware":%u,"boot":%u,"clock":%lld,"color":"#%06x","battery":%d,"power":%d,"online":%d,"speed":%d,"gear":"%c","heap":%u,"drops":%u,"can":[%d,%d,%d,%d,%d,%d],"pheap":%d,"largest":%d,"temp":%d,"stamp":%lld,"version":"%s","reset":"%s"})",
    DIAL_VERSION,unsigned(upgrade::bootId),
    (long long)time(nullptr), s.color, s.battery, s.power, s.online, s.speed, s.gear,
    ESP.getFreeHeap(), s.drops, s.can[0],s.can[1],s.can[2],s.can[3],s.can[4],s.can[5],
    r.heap,r.largest,r.temp10,(long long)r.tempAt,r.version,r.reset);
}

// 网页和串口共用数据格式，串口回退仅用于区分无线连接故障与车机取数故障。
static esp_err_t status(httpd_req_t *req) {
  char json[512];
  int n = formatStatus(json,req->user_ctx != nullptr);
  if (n < 0 || n >= int(sizeof json)) return httpd_resp_send_500(req);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_send(req, json, n);
}

// 仅允许本地页面通过自定义请求头校时。传入统一时间戳，时区在显示端处理。
static esp_err_t syncClock(httpd_req_t *req) {
  char host[32], stamp[11];
  if (req->content_len || httpd_req_get_hdr_value_str(req,"Host",host,sizeof host) != ESP_OK ||
      (strcmp(host,"192.168.8.1") && strcmp(host,"192.168.8.1:80")) ||
      httpd_req_get_hdr_value_str(req,"X-Clock",stamp,sizeof stamp) != ESP_OK ||
      strlen(stamp) != 10 || strspn(stamp,"0123456789") != 10)
    return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"invalid");
  long long seconds = atoll(stamp);
  if (seconds < 1704067200LL || seconds >= 4102444800LL)
    return httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"range");
  timeval tv{time_t(seconds),0};
  if (settimeofday(&tv,nullptr)) return httpd_resp_send_500(req);
  return httpd_resp_sendstr(req,"ok");
}

}
#include "PortalLifecycle.h"

namespace portal {
// 仅由串口手动触发。使用固定的本机只读地址，验证服务、快照与蓝牙取数链路。
// 不连接外部网络，不打印热点密码，正常运行期间不创建额外套接字。
static void probeHealth(bool diagnostics) {
  if (!server || stopping || quick::pressed || quick::seat::isVisible()) {
    Serial.println("Portal probe unavailable");
    return;
  }
  char line[512];
  NetworkClient local;
  if (!local.connect(IPAddress(127,0,0,1), 80, 120)) {
    const int error = errno;
    int n = formatStatus(line,false);
    if (n > 0 && n < int(sizeof line)) Serial.printf("Portal snapshot errno=%d %s\n",error,line);
    else Serial.println("Portal probe connect failed");
    return;
  }
  const char *query = diagnostics ?
      "GET /health HTTP/1.1\r\nHost: 192.168.8.1\r\nConnection: close\r\n\r\n" :
      "GET /state HTTP/1.1\r\nHost: 192.168.8.1\r\nConnection: close\r\n\r\n";
  const size_t length = strlen(query);
  if (local.write((const uint8_t *)query, length) != length) {
    Serial.println("Portal probe send failed");
    return;
  }
  // 分块读取，避免单字节循环和接收缓冲尚未就绪时提前退出。
  // 除正文外给固定响应头预留空间，超时后不把半包当作完整响应。
  char response[896];
  size_t used = 0;
  const uint32_t started = millis();
  while (millis() - started < 400 && used < sizeof(response)-1) {
    if (!local.available()) {
      delay(1);
      continue;
    }
    const int n = local.read((uint8_t *)response+used, sizeof(response)-1-used);
    if (n <= 0) break;
    used += n;
    if (response[used-1] == '}') break;
  }
  local.stop();
  response[used] = 0;
  const char *body = strstr(response,"\r\n\r\n");
  int code = 0;
  sscanf(response,"HTTP/%*d.%*d %d",&code);
  if (code == 200 && body && body[4] == '{' && response[used-1] == '}') {
    Serial.printf("Portal probe %s\n",body+4);
  } else {
    int n = formatStatus(line,false);
    if (n > 0 && n < int(sizeof line))
      Serial.printf("Portal snapshot http=%d bytes=%u %s\n",code,unsigned(used),line);
  }
}
}
