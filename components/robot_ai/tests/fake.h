#pragma once
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#define CONFIG_MBEDTLS_CERTIFICATE_BUNDLE 1
#define CONFIG_ESP_HTTP_CLIENT_ENABLE_HTTPS 1
#define CONFIG_LOG_MAXIMUM_LEVEL 3
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_INVALID_RESPONSE 0x108
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERR_HTTP_EAGAIN 711
#define ESP_ERR_HTTP_FETCH_HEADER 712
#define ESP_ERR_HTTP_INCOMPLETE_DATA 713
#define ESP_ERR_HTTP_WRITE_DATA 714
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define HTTP_METHOD_POST 4
#define HTTP_EVENT_ON_HEADER 1
typedef struct {
    int event_id;
    const char *header_key, *header_value;
    void *user_data;
} esp_http_client_event_t;
typedef struct {
    const char *url;
    int method;
    esp_err_t (*crt_bundle_attach)(void *);
    bool skip_cert_common_name_check;
    int timeout_ms, buffer_size, buffer_size_tx;
    bool disable_auto_redirect;
    int max_authorization_retries;
    esp_err_t (*event_handler)(esp_http_client_event_t *);
    void *user_data;
} esp_http_client_config_t;
typedef void *esp_http_client_handle_t;
int64_t esp_timer_get_time(void);
esp_err_t esp_crt_bundle_attach(void *);
void *heap_caps_malloc(size_t, int);
void heap_caps_free(void *);
uint32_t esp_random(void);
void *esp_http_client_init(const esp_http_client_config_t *);
int esp_http_client_set_header(void *, const char *, const char *);
int esp_http_client_open(void *, int);
int esp_http_client_write(void *, const char *, int);
int64_t esp_http_client_fetch_headers(void *);
int esp_http_client_get_status_code(void *);
int esp_http_client_read(void *, char *, int);
bool esp_http_client_is_complete_data_received(void *);
int esp_http_client_cleanup(void *);
