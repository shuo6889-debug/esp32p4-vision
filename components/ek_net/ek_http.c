#include "sdkconfig.h"
#include "ek_http.h"
#include <limits.h>
#include <stdbool.h>
#include <string.h>
#include "esp_http_client.h"
#ifdef CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
#include "esp_crt_bundle.h"
#endif

static esp_err_t read_response(esp_http_client_handle_t client, ek_http_response_t *rsp)
{
    int64_t declared = esp_http_client_fetch_headers(client);
    if (declared == -ESP_ERR_HTTP_EAGAIN) return ESP_ERR_TIMEOUT;
    if (declared < 0) return ESP_ERR_HTTP_FETCH_HEADER;
    rsp->status = esp_http_client_get_status_code(client);
    if (rsp->status < 100 || rsp->status > 599) return ESP_ERR_INVALID_RESPONSE;
    if (rsp->status == 204 || rsp->status == 304) return ESP_OK;
    if (declared >= (int64_t)rsp->capacity) return ESP_ERR_INVALID_SIZE;

    // fetch_headers 可能已经缓存了部分正文。即使解析器已读完，也须把缓存取出。
    // 对未知长度的响应多试读一个字节，以区分“刚好装满”和“截断”。
    for (;;) {
        const size_t remaining = rsp->capacity - 1 - rsp->length;
        char extra;
        char *dst = remaining ? rsp->data + rsp->length : &extra;
        int n = esp_http_client_read(client, dst, remaining ? (int)remaining : 1);
        if (n == -ESP_ERR_HTTP_EAGAIN) return ESP_ERR_TIMEOUT;
        if (n < 0) return ESP_FAIL;
        if (n == 0) {
            if (!esp_http_client_is_complete_data_received(client) ||
                (declared > 0 && (int64_t)rsp->length != declared)) {
                return ESP_ERR_HTTP_INCOMPLETE_DATA;
            }
            return ESP_OK;
        }
        if (!remaining) return ESP_ERR_INVALID_SIZE;
        rsp->length += (size_t)n;
        rsp->data[rsp->length] = '\0';
    }
}

static esp_err_t request(const ek_http_config_t *cfg, const char *content_type,
                         const void *body, size_t size, ek_http_response_t *rsp)
{
    if (!rsp || !rsp->data || !rsp->capacity || rsp->capacity > INT_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    rsp->data[0] = '\0';
    rsp->status = 0;
    rsp->length = 0;
    if (!cfg || !cfg->url || cfg->timeout_ms <= 0 || size > INT_MAX ||
        (size && !body) || strpbrk(cfg->url, "\r\n")) return ESP_ERR_INVALID_ARG;

    const bool tls = strncmp(cfg->url, "https://", 8) == 0;
    if (!tls && (strncmp(cfg->url, "http://", 7) != 0 || cfg->ca_pem)) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_http_client_config_t config = {
        .url = cfg->url,
        .method = content_type ? HTTP_METHOD_POST : HTTP_METHOD_GET,
        .timeout_ms = cfg->timeout_ms,
        .disable_auto_redirect = true,
        .max_authorization_retries = -1,
    };
    if (tls) {
#ifndef CONFIG_ESP_HTTP_CLIENT_ENABLE_HTTPS
        return ESP_ERR_NOT_SUPPORTED;
#else
        if (cfg->ca_pem) {
            if (!*cfg->ca_pem) return ESP_ERR_INVALID_ARG;
            config.cert_pem = cfg->ca_pem;
        } else {
#ifdef CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
            config.crt_bundle_attach = esp_crt_bundle_attach;
#else
            return ESP_ERR_NOT_SUPPORTED;
#endif
        }
#endif
    }

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return ESP_FAIL;
    esp_err_t err = ESP_OK;
    if (content_type) err = esp_http_client_set_header(client, "Content-Type", content_type);
    if (err == ESP_OK) err = esp_http_client_open(client, (int)size);
    size_t offset = 0;
    while (err == ESP_OK && offset < size) {
        int n = esp_http_client_write(client, (const char *)body + offset, (int)(size - offset));
        if (n <= 0) err = ESP_ERR_HTTP_WRITE_DATA;
        else offset += (size_t)n;
    }
    if (err == ESP_OK) err = read_response(client, rsp);
    // cleanup 内部会关闭连接，超长响应到此即丢弃，无需继续下载。
    esp_err_t cleanup = esp_http_client_cleanup(client);
    return err == ESP_OK ? cleanup : err;
}

esp_err_t ek_http_get(const ek_http_config_t *cfg, ek_http_response_t *rsp)
{
    return request(cfg, NULL, NULL, 0, rsp);
}

esp_err_t ek_http_post(const ek_http_config_t *cfg, const char *content_type,
                       const void *data, size_t size, ek_http_response_t *rsp)
{
    if (!content_type || !*content_type || strpbrk(content_type, "\r\n")) {
        return ESP_ERR_INVALID_ARG;
    }
    return request(cfg, content_type, data, size, rsp);
}
