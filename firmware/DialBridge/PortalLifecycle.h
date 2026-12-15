#pragma once
// 与网页内容分离，便于用模拟驱动验证资源的创建与回收。
namespace portal {
// 空句柄表示没有网页任务，关闭时连同套接字一起销毁。
static httpd_handle_t server;

// 最后一次有客户端连接的计时基准，用于无人连接时自动关闭热点。
static uint32_t idleSince;
// 标记上一次关闭尚未完成，主循环会继续回收资源。
static bool stopping;
// 关闭失败时由主循环重试。达到上限后仍要关闭无线电，避免热点一直对外可见。
static uint8_t dhcpStopFailures;

// 地址分配服务持有独立的 UDP 资源。先停服务，再由无线驱动销毁网络接口。
// 仅在热点模式下读取接口，避免对尚未启动或已经释放的接口重复操作。
static bool stopAddressServer() {
  if (!(WiFi.getMode() & WIFI_MODE_AP)) return true;
  esp_netif_t *ap = WiFi.AP.netif();
  if (!ap) return true;
  const esp_err_t result = esp_netif_dhcps_stop(ap);
  if (result == ESP_OK || result == ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) return true;
  Serial.printf("DHCP stop error=%d attempt=%u\n", int(result), unsigned(dhcpStopFailures + 1));
  return ++dhcpStopFailures >= 3;
}

// 先停止接收网页请求，再停无线驱动。失败时保留句柄以便下一轮重试。
static bool close() {
  int idle = upgrade::Idle;
  if (!upgrade::phase.compare_exchange_strong(idle,upgrade::Closing)) return false;
  upgrade::allowed = false;
  upgrade::reopenedAt = 0;
  stopping = true;
  linkp4::health::wanted = false;
  if (server && httpd_stop(server) != ESP_OK) {
    upgrade::phase = upgrade::Idle;
    return false;
  }
  server = nullptr;
  lastDiagnostic = 0;
  quick::hotspotInfo[0] = 0;
  if (!stopAddressServer()) {
    // 保留停止标志，下一次定时检查继续处理。网页服务已经关闭，不再重复释放。
    upgrade::phase = upgrade::Idle;
    return false;
  }
  dhcpStopFailures = 0;
  stopping = !WiFi.mode(WIFI_OFF);
  upgrade::phase = upgrade::Idle;
  return !stopping;
}

// 每次启动热点重新读取持久化密码，不向网页或串口返回明文。
static bool open() {
  if (server && !stopping) return true;
  if (!close()) return false;
  char password[64];
  // 先取得固定名称和已保存的密码，任一步失败都不启动无线服务。
  if (!hotspot::prepareName() || !hotspot::load(password)) return false;
  IPAddress ip(192,168,8,1);
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.max_open_sockets = 3;
  cfg.lru_purge_enable = true;
  cfg.recv_wait_timeout = cfg.send_wait_timeout = 1;
  cfg.stack_size = 10240;
  cfg.max_uri_handlers = 8;
  if (!WiFi.softAP(hotspot::name,password,6,false,1) ||
      !WiFi.softAPConfig(ip,ip,IPAddress(255,255,255,0)) || WiFi.softAPIP() != ip ||
      httpd_start(&server,&cfg) != ESP_OK) {
    close();
    return false;
  }
  publish();
  httpd_uri_t routes[] = {{"/",HTTP_GET,page,nullptr},{"/state",HTTP_GET,status,nullptr},
    {"/logs",HTTP_GET,logs,nullptr},
    {"/health",HTTP_GET,status,&lastDiagnostic},{"/time",HTTP_POST,syncClock,nullptr},
    {"/ota/info",HTTP_GET,upgrade::info,nullptr},{"/ota/upload",HTTP_POST,upgrade::upload,nullptr},
    {"/wifi/password",HTTP_POST,hotspot::change,nullptr}};
  for (auto &route : routes) {
    if (httpd_register_uri_handler(server,&route) != ESP_OK) {
      close();
      return false;
    }
  }
  strcpy(quick::hotspotInfo,hotspot::name);
  idleSince = millis();
  return true;
}

// 无人连接五分钟自动收起热点；关闭状态不轮询无线驱动。
static void tick() {
  if (stopping) {
    if (close() && quick::state.wifi) {
      quick::state.wifi = false;
      if (quick::opened) quick::draw();
    }
    return;
  }
  if (!server) return;
  publish();
  // 先取网页请求时间，防止跨核并发写入的较新时间被当作超时。
  uint32_t seen = lastDiagnostic.load();
  const uint32_t now = millis();
  if (seen && now - seen >= 6000) lastDiagnostic.compare_exchange_strong(seen,0);
  linkp4::health::wanted = seen && now - seen < 6000;
  if (WiFi.softAPgetStationNum()) idleSince = now;
  else if (now - idleSince >= 300000) quick::set(quick::Wifi,0);
}
}
