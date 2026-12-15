#pragma once
#include <esp_ota_ops.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>
#include <Preferences.h>
#include "OtaPublicKey.h"
#include "FirmwareVersion.h"
#include "HotspotName.h"

namespace upgrade {
// 网页任务负责写入，显示任务负责处理显示和重启，不跨任务操作图形控件。
enum Phase { Idle, Receiving, Checking, Restart, Closing };
static std::atomic<int> phase{Idle};
static std::atomic<uint32_t> restartAt{0}, percent{0};
static std::atomic<bool> allowed{false}; // 主循环确认供电和界面状态后才允许上传。
static std::atomic<uint32_t> lastReadyAt{0}; // 主循环停止更新状态后，禁止复用旧的上传许可。
static uint32_t bootId; // 每次启动随机生成，供浏览器排除旧页面的响应。
static bool reopen; // 升级后仅自动恢复一次热点。
static uint32_t reopenedAt; // 自动恢复的热点即使有客户端也会限时关闭。
static char runningHash[65]; // 当前运行分区的应用摘要，首次查询后复用。
constexpr size_t prefix = 160, chunk = 4096;
constexpr char target[16] = "DialBridge-S3-1";

// 上电时消费升级标记。正常开机不会因为上次开启过热点就自动联网。
static void init() {
  bootId = esp_random();
  Preferences store;
  if (store.begin("dial-ota", true)) {
    reopen = store.getUInt("next", 0) == esp_ota_get_running_partition()->address;
    const bool pending = store.isKey("next");
    store.end();
    if (pending && store.begin("dial-ota", false)) {
      if (!store.remove("next")) reopen = false;
      store.end();
    } else if (pending) reopen = false;
  }
}

// 外接供电时可升级；仅靠电池时保留三成电量余量。
static bool powerOk() {
  return quick::power.mode == 1 || quick::power.mode == 2 || quick::power.mode == 4 ||
         quick::power.percent >= 30;
}

// 由主循环调用。升级中禁止进入车机控制。
static bool tick() {
  static bool showing = false;
  const auto stage = phase.load();
  if (stage == Restart && millis() - restartAt.load() >= 1800 && digitalRead(0) == HIGH)
    ESP.restart();
  // 只有设置页稳定、手指已松开且供电足够时才允许升级。
  const bool ready = quick::state.wifi && quick::opened && !quick::controlPage && !quick::sliding &&
                     !quick::pressed && powerOk() && stage == Idle;
  if (ready) lastReadyAt = millis();
  if (allowed.load() != ready) allowed = ready;
  if (quick::state.wifi && quick::opened && (stage != Idle || showing)) {
    char line[36];
    if (stage == Receiving) snprintf(line,sizeof line,"OTA  %u%%",unsigned(percent.load()));
    else if (stage == Checking) strcpy(line,"OTA  CHECK");
    else if (stage == Restart) strcpy(line,"OTA  OK");
    else strcpy(line,hotspot::name);
    showing = stage != Idle;
    if (strcmp(quick::hotspotInfo,line)) {
      strcpy(quick::hotspotInfo,line);
      if (!quick::pressed) quick::draw();
    }
  }
  if (stage == Idle && reopenedAt && millis()-reopenedAt >= 180000) {
    reopenedAt = 0;
    if (quick::state.wifi) quick::set(quick::Wifi,0);
  }
  return stage == Receiving || stage == Checking || stage == Restart;
}

// 页面只读实际运行镜像。摘要从活动分区校验得到，不能用上传文件名替代。
static esp_err_t info(httpd_req_t *r) {
  auto part = esp_ota_get_running_partition();
  if (!runningHash[0]) {
    uint8_t digest[32];
    if (esp_partition_get_sha256(part,digest) != ESP_OK) return httpd_resp_send_500(r);
    for (int i=0;i<32;++i) snprintf(runningHash+2*i,3,"%02x",digest[i]);
  }
  char json[200];
  snprintf(json,sizeof json,"{\"version\":%u,\"boot\":%u,\"slot\":\"%s\",\"hash\":\"%s\",\"ssid\":\"%s\"}",
           DIAL_VERSION,unsigned(bootId),part->label,runningHash,hotspot::name);
  httpd_resp_set_type(r,"application/json");
  httpd_resp_set_hdr(r,"Cache-Control","no-store");
  return httpd_resp_sendstr(r,json);
}

// 固定长度读取，防止拆包导致头部解析不全。超时和断开都按失败处理。
static bool receive(httpd_req_t *r,uint8_t *buf,size_t n,uint32_t started) {
  unsigned timeouts = 0;
  while (n) {
    if (millis()-started > 180000) return false;
    int got = httpd_req_recv(r,reinterpret_cast<char*>(buf),n);
    // 手机切换无线信道时允许两次短暂停顿，累计时长仍受整包上限约束。
    if (got == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= 2) continue;
    if (got <= 0) return false;
    // 收到有效数据后重新计算连续超时次数，整包的计时起点仍保持不变。
    timeouts = 0;
    buf += got;
    n -= got;
  }
  return true;
}

// 先校验签名覆盖的型号、版本、长度和摘要。签名后保留字节必须全部为零。
static bool signedHeader(const uint8_t *h,size_t size) {
  uint32_t version, length;
  memcpy(&version,h+16,4);
  memcpy(&length,h+20,4);
  if (memcmp(h,target,16) || version < DIAL_VERSION || length != size || h[56]<8 || h[56]>72) return false;
  for (unsigned i=57u+h[56];i<prefix;i++) if (h[i]) return false;
  uint8_t digest[32];
  mbedtls_pk_context key;
  mbedtls_pk_init(&key);
  bool ok = !mbedtls_sha256(h,56,digest,0) &&
            !mbedtls_pk_parse_public_key(&key,otaPublicKey,sizeof otaPublicKey) &&
            !mbedtls_pk_verify(&key,MBEDTLS_MD_SHA256,digest,32,h+57,h[56]);
  mbedtls_pk_free(&key);
  return ok;
}

// 每次只在内存保存一块。任何提前退出都释放缓冲和未完成的写入句柄。
struct Transfer {
  uint8_t *buf = static_cast<uint8_t*>(malloc(chunk));
  esp_ota_handle_t handle = 0;
  bool writing = false;
  ~Transfer() {
    if (writing) esp_ota_abort(handle);
    free(buf);
  }
};

// 先核对收到的全部字节，再从备用分区独立回读。两次都与签名内的摘要比较。
static bool stream(Transfer &t,httpd_req_t *r,const esp_partition_t *part,size_t size,
                   const uint8_t *expected,uint32_t start,bool readback) {
  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  bool ok = !mbedtls_sha256_starts(&sha,0);
  for (size_t offset=0;ok && offset<size;) {
    const size_t n = std::min(chunk,size-offset);
    if (readback) ok = esp_partition_read(part,offset,t.buf,n) == ESP_OK;
    else {
      if (offset) ok = receive(r,t.buf,n,start);
      if (ok) ok = esp_ota_write(t.handle,t.buf,n) == ESP_OK;
    }
    if (ok) ok = !mbedtls_sha256_update(&sha,t.buf,n);
    offset += n;
    if (!readback) percent = offset*100/size;
    if ((offset & 65535u)==0) delay(1);
  }
  uint8_t digest[32];
  if (ok) ok = !mbedtls_sha256_finish(&sha,digest) && !memcmp(digest,expected,32);
  mbedtls_sha256_free(&sha);
  return ok;
}

// 只向另一个应用槽写入，全部校验完成后才切换下次启动地址。
static const char *install(httpd_req_t *r) {
  const auto *part = esp_ota_get_next_update_partition(nullptr);
  if (!part || part->address == esp_ota_get_running_partition()->address ||
      r->content_len < prefix+65536 || r->content_len > prefix+part->size) return "size";
  const size_t size = r->content_len-prefix;
  const uint32_t start = millis();
  uint8_t h[prefix];
  if (!receive(r,h,prefix,start) || !signedHeader(h,size)) return "signature";
  Transfer t;
  if (!t.buf || !receive(r,t.buf,chunk,start)) return "receive";
  if (t.buf[0]!=0xe9 || t.buf[12]!=9 || t.buf[13] || t.buf[23]!=1 ||
      memcmp(t.buf+32,"\x32\x54\xcd\xab",4)) return "target";
  if (esp_ota_begin(part,OTA_WITH_SEQUENTIAL_WRITES,&t.handle)!=ESP_OK) return "begin";
  t.writing = true;
  if (!stream(t,r,part,size,h+24,start,false)) return "transfer";
  phase = Checking;
  t.writing = false; // 结束函数即使校验失败也会消耗句柄。
  if (esp_ota_end(t.handle)!=ESP_OK || !stream(t,r,part,size,h+24,start,true)) return "verify";
  Preferences store;
  if (!store.begin("dial-ota",false)) return "storage";
  bool saved = store.putUInt("next",part->address)==4;
  store.end();
  if (!saved || esp_ota_set_boot_partition(part)!=ESP_OK) return "boot";
  return nullptr;
}

// 只允许热点本地网页提交二进制请求，拒绝跨站表单与其他主机名。
static bool localPost(httpd_req_t *r) {
  char host[32],type[40],origin[40];
  return httpd_req_get_hdr_value_str(r,"Host",host,sizeof host)==ESP_OK &&
      (!strcmp(host,"192.168.8.1") || !strcmp(host,"192.168.8.1:80")) &&
      httpd_req_get_hdr_value_str(r,"Origin",origin,sizeof origin)==ESP_OK &&
      !strcmp(origin,"http://192.168.8.1") &&
      httpd_req_get_hdr_value_str(r,"Content-Type",type,sizeof type)==ESP_OK &&
      !strcmp(type,"application/octet-stream");
}

// 网页直接上传文件，不需要长按按键或一次性验证码。
static esp_err_t upload(httpd_req_t *r) {
  // 主循环超过一秒没有更新许可时拒绝上传，防止屏板状态已变化却仍可写入。
  if (!localPost(r) || !allowed.load() || uint32_t(millis()-lastReadyAt.load()) > 1000)
    return httpd_resp_send_err(r,HTTPD_400_BAD_REQUEST,"not-ready");
  int idle = Idle;
  if (!phase.compare_exchange_strong(idle,Receiving)) return httpd_resp_send_err(r,HTTPD_400_BAD_REQUEST,"busy");
  percent = 0;
  const char *failure = install(r);
  if (failure) {
    phase = Idle;
    httpd_resp_send_err(r,HTTPD_400_BAD_REQUEST,failure);
    return ESP_FAIL;
  }
  restartAt = millis();
  phase = Restart;
  return httpd_resp_sendstr(r,"verified");
}
}
