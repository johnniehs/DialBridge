#pragma once
namespace hotspot {
// 支持 8 至 63 位可打印英文字符，不允许换行符或前后空格。
static bool valid(const char *s) {
  const size_t n = strlen(s);
  if (n<8 || n>63 || s[0]==' ' || s[n-1]==' ') return false;
  for (size_t i=0;i<n;++i) if (s[i]<32 || s[i]>126) return false;
  return true;
}

// 只有新机没有配置时采用初始值，读取错误时禁止降级成已知密码。
static bool load(char (&out)[64]) {
  Preferences store;
  if (!store.begin("round-config",true)) return false;
  if (!store.isKey("ap-pass")) strcpy(out,"12345678");
  else if (!store.getString("ap-pass",out,sizeof out)) out[0]=0;
  store.end();
  return valid(out);
}

// 原密码和新密码以换行分隔。先验证再写入，关闭并重开热点时生效。
static esp_err_t change(httpd_req_t *r) {
  if (!upgrade::localPost(r) || r->content_len<17 || r->content_len>127)
    return httpd_resp_send_err(r,HTTPD_400_BAD_REQUEST,"format");
  char data[128]{},current[64]{};
  if (!upgrade::receive(r,reinterpret_cast<uint8_t*>(data),r->content_len,millis()) ||
      strlen(data)!=r->content_len) return httpd_resp_send_err(r,HTTPD_400_BAD_REQUEST,"format");
  char *next = strchr(data,'\n');
  if (!next) return httpd_resp_send_err(r,HTTPD_400_BAD_REQUEST,"format");
  *next++ = 0;
  if (!valid(data) || !valid(next) || !strcmp(data,next))
    return httpd_resp_send_err(r,HTTPD_400_BAD_REQUEST,"format");
  if (!load(current) || strcmp(data,current))
    return httpd_resp_send_err(r,HTTPD_400_BAD_REQUEST,"password");
  Preferences store;
  if (!store.begin("round-config",false)) return httpd_resp_send_500(r);
  bool ok = store.putString("ap-pass",next)==strlen(next);
  store.end();
  if (!ok || !load(current) || strcmp(current,next)) return httpd_resp_send_500(r);
  return httpd_resp_sendstr(r,"saved");
}
}
