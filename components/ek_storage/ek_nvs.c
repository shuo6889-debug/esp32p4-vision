#include "ek_nvs.h"
#include <stdbool.h>
#include "nvs_flash.h"

static bool valid_name(const char *s)
{
    if (!s || !*s) return false;
    for (size_t i = 0; i < NVS_KEY_NAME_MAX_SIZE; ++i) {
        if (!s[i]) return true;
        if ((unsigned char)s[i] > 127) return false;
    }
    return false;
}

esp_err_t ek_nvs_open(const char *ns, nvs_open_mode_t mode, nvs_handle_t *out)
{
    if (!out || *out || !valid_name(ns) ||
        (mode != NVS_READONLY && mode != NVS_READWRITE)) return ESP_ERR_INVALID_ARG;
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) return err;
    nvs_handle_t h;
    err = nvs_open(ns, mode, &h);
    if (err == ESP_OK) *out = h;
    return err;
}

esp_err_t ek_nvs_find(nvs_handle_t h, const char *key, nvs_type_t *type)
{
    if (!h || !valid_name(key)) return ESP_ERR_INVALID_ARG;
    return nvs_find_key(h, key, type);
}

esp_err_t ek_nvs_get_u32(nvs_handle_t h, const char *key, uint32_t *value)
{
    if (!h || !valid_name(key) || !value) return ESP_ERR_INVALID_ARG;
    return nvs_get_u32(h, key, value);
}

esp_err_t ek_nvs_set_u32(nvs_handle_t h, const char *key, uint32_t value)
{
    if (!h || !valid_name(key)) return ESP_ERR_INVALID_ARG;
    return nvs_set_u32(h, key, value);
}

esp_err_t ek_nvs_get_str(nvs_handle_t h, const char *key, char *data, size_t *len)
{
    if (!h || !valid_name(key) || !len) return ESP_ERR_INVALID_ARG;
    return nvs_get_str(h, key, data, len);
}

esp_err_t ek_nvs_set_str(nvs_handle_t h, const char *key, const char *value)
{
    if (!h || !valid_name(key) || !value) return ESP_ERR_INVALID_ARG;
    return nvs_set_str(h, key, value);
}

esp_err_t ek_nvs_get_blob(nvs_handle_t h, const char *key, void *data, size_t *len)
{
    if (!h || !valid_name(key) || !len) return ESP_ERR_INVALID_ARG;
    return nvs_get_blob(h, key, data, len);
}

esp_err_t ek_nvs_set_blob(nvs_handle_t h, const char *key, const void *data, size_t len)
{
    if (!h || !valid_name(key) || !data || !len) return ESP_ERR_INVALID_ARG;
    return nvs_set_blob(h, key, data, len);
}

esp_err_t ek_nvs_erase_key(nvs_handle_t h, const char *key)
{
    if (!h || !valid_name(key)) return ESP_ERR_INVALID_ARG;
    return nvs_erase_key(h, key);
}

esp_err_t ek_nvs_commit(nvs_handle_t h)
{
    if (!h) return ESP_ERR_INVALID_ARG;
    return nvs_commit(h);
}

esp_err_t ek_nvs_close(nvs_handle_t *h)
{
    if (!h) return ESP_ERR_INVALID_ARG;
    if (*h) nvs_close(*h);
    *h = 0;
    return ESP_OK;
}
