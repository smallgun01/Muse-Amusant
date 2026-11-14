#pragma once
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <cstdint>
using portMUX_TYPE = int;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)0)
#define portEXIT_CRITICAL(x) ((void)0)
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define pdPASS 1
#define ESP_OK 0
#define HTTP_METHOD_POST 1
inline size_t strlcpy(char *d, const char *s, size_t n) {
    size_t l = strlen(s); if (n) { size_t c = std::min(l, n - 1); memcpy(d, s, c); d[c] = 0; } return l;
}
inline void mbedtls_platform_zeroize(void *p, size_t n) { memset(p, 0, n); }
inline void *heap_caps_malloc(size_t n, int) { return malloc(n); }
inline void heap_caps_free(void *p) { free(p); }
inline int64_t esp_timer_get_time() { static int64_t t = 0; return ++t; }
struct cJSON { std::map<std::string, std::string> items; };
inline cJSON *cJSON_CreateObject() { return new cJSON; }
inline cJSON *cJSON_AddStringToObject(cJSON *j, const char *k, const char *v) {
    j->items[k] = v; return j;
}
inline void cJSON_Delete(cJSON *j) { delete j; }
inline std::string json_quote(const std::string &s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (c == '\n') out += "\\n";
        else out += c;
    }
    return out + "\"";
}
inline char *cJSON_PrintUnformatted(cJSON *j) {
    std::string out = "{"; bool first = true;
    for (auto &p : j->items) { if (!first) out += ","; first = false; out += json_quote(p.first) + ":" + json_quote(p.second); }
    out += "}"; char *p = static_cast<char *>(malloc(out.size() + 1)); memcpy(p, out.c_str(), out.size() + 1); return p;
}
inline void cJSON_free(void *p) { free(p); }
inline int esp_crt_bundle_attach(void *) { return 0; }
struct esp_http_client_config_t {
    const char *url{}; int method{}; int timeout_ms{}; bool disable_auto_redirect{};
    int (*crt_bundle_attach)(void *){};
};
struct FakeClient { bool read = false; };
using esp_http_client_handle_t = FakeClient *;
inline int fake_status = 200;
inline bool fake_secure = false;
inline int fake_timeout_ms = 0;
inline std::string fake_body, fake_url, fake_key;
inline esp_http_client_handle_t esp_http_client_init(esp_http_client_config_t *c) {
    fake_timeout_ms = c->timeout_ms;
    fake_secure = c->disable_auto_redirect && c->crt_bundle_attach && c->timeout_ms > 0;
    fake_url = c->url; fake_body.clear(); fake_key.clear(); return new FakeClient;
}
inline int esp_http_client_set_header(FakeClient *, const char *key, const char *v) {
    if (!strcmp(key, "xi-api-key")) fake_key = v; return ESP_OK;
}
inline int esp_http_client_open(FakeClient *, int) { return ESP_OK; }
inline int esp_http_client_write(FakeClient *, const char *p, int n) { fake_body.append(p, n); return n; }
inline int esp_http_client_fetch_headers(FakeClient *) { return 0; }
inline int esp_http_client_get_status_code(FakeClient *) { return fake_status; }
inline int esp_http_client_read(FakeClient *c, char *p, int n) {
    if (c->read) return 0; c->read = true; int take = std::min(n, 4); memcpy(p, "MP3!", take); return take;
}
inline bool esp_http_client_is_complete_data_received(FakeClient *) { return true; }
inline void esp_http_client_cleanup(FakeClient *c) { delete c; }
inline int xTaskCreate(void (*fn)(void *), const char *, int, void *arg, int, void *) { fn(arg); return pdPASS; }
inline void vTaskDelete(void *) {}
