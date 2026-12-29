#include "sdkconfig.h"
#include "ai_internal.h"
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"

#if !CONFIG_ESP_HTTP_CLIENT_ENABLE_HTTPS || !CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
#error "robot_ai requires HTTPS and the trusted root certificate bundle."
#endif

#define AI_IO_TIMEOUT_MS 40000
#define AI_DEADLINE_US   INT64_C(90000000)

typedef struct {
    bool chunked;
    bool pcm;
    bool compressed;
} response_headers_t;

static bool mime_equal(const char *v, const char *type)
{
    const size_t n = strlen(type);
    return !strncasecmp(v, type, n) && (!v[n] || v[n] == ';' || v[n] == ' ');
}

static esp_err_t on_header(esp_http_client_event_t *event)
{
    if (event->event_id != HTTP_EVENT_ON_HEADER || !event->header_key || !event->header_value)
        return ESP_OK;
    response_headers_t *h = event->user_data;
    const char *v = event->header_value;
    while (*v == ' ' || *v == '\t') ++v;
    if (!strcasecmp(event->header_key, "Transfer-Encoding")) {
        h->chunked = mime_equal(v, "chunked");
    } else if (!strcasecmp(event->header_key, "Content-Encoding")) {
        h->compressed = !mime_equal(v, "identity");
    } else if (!strcasecmp(event->header_key, "Content-Type")) {
        h->pcm = mime_equal(v, "audio/pcm") || mime_equal(v, "audio/x-pcm") ||
                 mime_equal(v, "audio/raw") || mime_equal(v, "application/pcm") ||
                 mime_equal(v, "application/octet-stream");
    }
    return ESP_OK;
}

// 认证令牌、URL 和 multipart 字段均禁止控制字符、空格及换行。
static bool valid_ascii(const char *s, size_t max)
{
    if (!s || !*s) return false;
    for (size_t i = 0; i <= max; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (!c) return true;
        if (c < 33 || c > 126) return false;
    }
    return false;
}

bool ai_valid_id(const char *s)
{
    return valid_ascii(s, 160);
}

bool ai_siliconflow(const robot_ai_config_t *cfg)
{
    // 比较完整主机名和路径边界，不能仅搜索硅基流动域名子串。
    static const char host[] = "https://api.siliconflow.cn/";
    return cfg && cfg->base_url && !strncasecmp(cfg->base_url, host, sizeof(host) - 1);
}

static esp_err_t receive(esp_http_client_handle_t client, const response_headers_t *headers,
                         bool audio, uint8_t *data, size_t limit, size_t *received,
                         int *status, int64_t deadline)
{
    int64_t declared = esp_http_client_fetch_headers(client);
    if (declared == -ESP_ERR_HTTP_EAGAIN) return ESP_ERR_TIMEOUT;
    if (declared < 0) return ESP_ERR_HTTP_FETCH_HEADER;
    *status = esp_http_client_get_status_code(client);
    if (*status < 200 || *status >= 300) return ESP_ERR_INVALID_RESPONSE;

    // 不采信非音频错误页。没有长度或分块终止标记时无法可靠识别截断的 PCM。
    if (headers->compressed || (audio && !headers->pcm) ||
        (!declared && !headers->chunked)) return ESP_ERR_INVALID_RESPONSE;
    if (declared > (int64_t)limit) return ESP_ERR_INVALID_SIZE;

    size_t used = 0;
    for (;;) {
        if (esp_timer_get_time() > deadline) return ESP_ERR_TIMEOUT;
        // fetch_headers 可能缓存首段正文，即便解析器显示完成也要读到返回 0。
        size_t left = limit - used;
        char probe;
        char *dst = left ? (char *)data + used : &probe;
        int count = left ? (int)(left < 4096 ? left : 4096) : 1;
        int n = esp_http_client_read(client, dst, count);
        if (n == -ESP_ERR_HTTP_EAGAIN) return ESP_ERR_TIMEOUT;
        if (n < 0) return ESP_ERR_HTTP_INCOMPLETE_DATA;
        if (!n) break;
        if ((size_t)n > left) return ESP_ERR_INVALID_SIZE;
        used += (size_t)n;
    }
    if (!used || !esp_http_client_is_complete_data_received(client) ||
        (declared > 0 && (size_t)declared != used)) return ESP_ERR_HTTP_INCOMPLETE_DATA;
    *received = used;
    return ESP_OK;
}

esp_err_t ai_post(const robot_ai_config_t *cfg, const char *path, const char *content_type,
                  const ai_part_t *body, size_t parts, bool audio,
                  void *reply, size_t limit, size_t *received, int *status)
{
    *received = 0;
    if (!valid_ascii(cfg->api_key, 1024) || !valid_ascii(cfg->base_url, 256) ||
        strncmp(cfg->base_url, "https://", 8) || !cfg->base_url[8] || cfg->base_url[8] == '/' ||
        strpbrk(cfg->base_url, "@?#\\") || cfg->base_url[strlen(cfg->base_url) - 1] == '/')
        return ESP_ERR_INVALID_ARG;

    size_t total = 0;
    for (size_t i = 0; i < parts; ++i) {
        if (body[i].size > INT_MAX - total) return ESP_ERR_INVALID_SIZE;
        total += body[i].size;
    }

    // IDF 6.1 的 HTTP_CLIENT 在 DEBUG 日志中包含完整请求头，须在发送前限制日志级别。
#if CONFIG_LOG_MAXIMUM_LEVEL >= 4
#ifdef CONFIG_LOG_DYNAMIC_LEVEL_CONTROL
    esp_log_level_set("HTTP_CLIENT", ESP_LOG_WARN);
    if (esp_log_level_get("HTTP_CLIENT") >= ESP_LOG_DEBUG) return ESP_ERR_INVALID_STATE;
#else
    return ESP_ERR_INVALID_STATE;
#endif
#endif
    char url[512]; // 原生 Gemini 把模型名放在路径中，根地址最多 256 字节。
    int n = snprintf(url, sizeof(url), "%s%s", cfg->base_url, path);
    if (n < 0 || (size_t)n >= sizeof(url)) return ESP_ERR_INVALID_SIZE;
    response_headers_t headers = {0};
    esp_http_client_config_t config = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .skip_cert_common_name_check = false,
        .timeout_ms = AI_IO_TIMEOUT_MS,
        .buffer_size = 4096,
        .buffer_size_tx = 2048,
        .disable_auto_redirect = true,
        .max_authorization_retries = -1,
        .event_handler = on_header,
        .user_data = &headers,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return ESP_FAIL;

    const bool claude = cfg->protocol == ROBOT_API_CLAUDE;
    const bool gemini = cfg->protocol == ROBOT_API_GEMINI;
    const size_t token_len = strlen(cfg->api_key) + 8;
    char *auth = ai_alloc(token_len);
    esp_err_t err = ESP_ERR_NO_MEM;
    if (auth) {
        snprintf(auth, token_len, "%s%s", claude || gemini ? "" : "Bearer ", cfg->api_key);
        const char *header = claude ? "x-api-key" : gemini ? "x-goog-api-key" : "Authorization";
        err = esp_http_client_set_header(client, header, auth);
        // set_header 已复制值。清掉临时缓冲区中的令牌。
        for (size_t i = 0; i < token_len; ++i) ((volatile char *)auth)[i] = 0;
        heap_caps_free(auth);
    }
    if (err == ESP_OK && claude)
        err = esp_http_client_set_header(client, "anthropic-version", "2023-06-01");
    if (err == ESP_OK) err = esp_http_client_set_header(client, "Content-Type", content_type);
    if (err == ESP_OK) err = esp_http_client_set_header(client, "Accept-Encoding", "identity");
    int64_t deadline = esp_timer_get_time() + AI_DEADLINE_US;
    if (err == ESP_OK) err = esp_http_client_open(client, (int)total);
    for (size_t i = 0; err == ESP_OK && i < parts; ++i) {
        size_t sent = 0;
        while (sent < body[i].size) {
            if (esp_timer_get_time() > deadline) {
                err = ESP_ERR_TIMEOUT;
                break;
            }
            size_t left = body[i].size - sent;
            int block = (int)(left > 8192 ? 8192 : left);
            int written = esp_http_client_write(client, (const char *)body[i].data + sent, block);
            if (written <= 0 || written > block) {
                err = ESP_ERR_HTTP_WRITE_DATA;
                break;
            }
            sent += (size_t)written;
        }
    }
    if (err == ESP_OK) {
        err = receive(client, &headers, audio, reply, limit, received, status, deadline);
    }
    esp_err_t cleanup = esp_http_client_cleanup(client);
    return err == ESP_OK ? cleanup : err;
}
