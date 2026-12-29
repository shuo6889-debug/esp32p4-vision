/**
 * @file ek_http.h
 * @brief 同步 HTTP(S) 客户端，适合短 JSON、状态查询和小包上报。
 *
 * 前提是已有 IP 和 DNS。HTTPS 先校时，启用 CONFIG_ESP_HTTP_CLIENT_ENABLE_HTTPS，
 * 并启用 CONFIG_MBEDTLS_CERTIFICATE_BUNDLE 或提供自己的根证书。不要禁用主机名校验。
 * 每次请求独立创建并清理客户端，不跟随重定向。仅在普通任务调用，TLS 任务的栈
 * 可从 8192 字节起测，用栈高水位和实测负载调整。避免在默认事件任务中执行。
 *
 * @code
 * #include "ek_http.h"
 * #include "esp_log.h"
 *
 * void demo_http(void)
 * {
 *     static char body[2048];  // 本示例不可并发复用这块缓冲区
 *     ek_http_response_t rsp = { .data = body, .capacity = sizeof(body) };
 *     ek_http_config_t cfg = { .url = "https://example.com/", .timeout_ms = 5000 };
 *     esp_err_t err = ek_http_get(&cfg, &rsp);
 *     if (err != ESP_OK) {
 *         ESP_LOGE("http_demo", "GET 失败 %s", esp_err_to_name(err));
 *         return;
 *     }
 *     ESP_LOGI("http_demo", "状态码 %d，正文 %zu 字节", rsp.status, rsp.length);
 *     if (rsp.status >= 200 && rsp.status < 300) {
 *         // 仅在确认响应类型和成功状态后解析正文。二进制按 rsp.length 读取。
 *     }
 *     // 发送 JSON 时替换为自己的接口，再启用下面的调用。复用 rsp 会覆盖上次响应。
 *     // cfg.url = "https://your-server.example/report";
 *     // const char json[] = "{\"temperature\":25}";
 *     // err = ek_http_post(&cfg, "application/json", json, sizeof(json) - 1, &rsp);
 *     // if (err != ESP_OK || rsp.status / 100 != 2) ESP_LOGW("http_demo", "上报失败");
 * }
 * @endcode
 */
#pragma once

#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 请求参数在函数返回前保持有效。明文 HTTP 仅适用于不含敏感数据的通信。 */
typedef struct {
    const char *url;      /**< 完整 URL，以小写 https:// 或 http:// 开头。 */
    int timeout_ms;       /**< 每次网络操作的超时，必须大于 0。整次请求可耗时更长。 */
    const char *ca_pem;   /**< NUL 结尾的 PEM 根证书。HTTPS 留空用证书包，HTTP 必须为 NULL。 */
} ek_http_config_t;

/** 由调用方提供 data 和 capacity。不得让 data 与 URL、证书、POST 正文共用存储区。 */
typedef struct {
    char *data;       /**< 可写缓冲区，额外预留 1 字节存 NUL。 */
    size_t capacity;  /**< 缓冲区总字节数，范围 1～INT_MAX。 */
    size_t length;    /**< 输出的正文字节数，不含附加的 NUL。 */
    int status;       /**< 已解析的 HTTP 状态码，尚未收到响应头时为 0。 */
} ek_http_response_t;

/**
 * @brief 发送 GET 请求并读取响应，支持 Content-Length 和 chunked 编码。
 * @return ESP_OK 表示传输完成，业务层仍需检查 rsp->status，例如 404 同样可能传输成功。
 *         超过 capacity-1 字节返回 ESP_ERR_INVALID_SIZE。失败时正文可能不完整，不可使用。
 *         无法验证 HTTPS 服务器时返回错误，不会自动切换到明文传输。
 */
esp_err_t ek_http_get(const ek_http_config_t *cfg, ek_http_response_t *rsp);

/**
 * @brief 发送 POST，返回值和响应规则与 GET 相同。不自动重试，避免重复提交。
 * @param content_type 非空 MIME 类型，如 "application/json"。
 * @param data 正文，支持二进制。长度为 0 时可为 NULL。
 * @param size 正文字节数，最大 INT_MAX。发送文本时通常不含结尾的 NUL。
 */
esp_err_t ek_http_post(const ek_http_config_t *cfg, const char *content_type,
                       const void *data, size_t size, ek_http_response_t *rsp);

#ifdef __cplusplus
}
#endif
