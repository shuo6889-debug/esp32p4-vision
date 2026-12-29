#pragma once
// 只在电脑测试的临时 include 路径中使用，实际固件使用 IDF 的头文件。
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

typedef int esp_err_t;
enum {
    ESP_OK, ESP_FAIL, ESP_ERR_NVS_NOT_FOUND, ESP_ERR_INVALID_SIZE,
    ESP_ERR_INVALID_ARG, ESP_ERR_NO_MEM, ESP_ERR_INVALID_RESPONSE
};
typedef int nvs_handle_t;
enum { NVS_READONLY, NVS_READWRITE, MALLOC_CAP_SPIRAM=1, MALLOC_CAP_8BIT=2 };

esp_err_t nvs_flash_init_partition(const char *name);
esp_err_t nvs_open_from_partition(const char *part, const char *ns, int mode, nvs_handle_t *handle);
esp_err_t nvs_get_str(nvs_handle_t ns, const char *name, char *value, size_t *size);
esp_err_t nvs_set_blob(nvs_handle_t ns, const char *name, const void *data, size_t size);
esp_err_t nvs_get_blob(nvs_handle_t ns, const char *name, void *data, size_t *size);
esp_err_t nvs_commit(nvs_handle_t ns);
esp_err_t nvs_erase_key(nvs_handle_t ns, const char *name);
void nvs_close(nvs_handle_t ns);
void *heap_caps_malloc(size_t bytes, int caps);
void heap_caps_free(void *p);
