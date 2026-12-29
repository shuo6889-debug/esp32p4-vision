#include "ek_system.h"
#include "sdkconfig.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_timer.h"

esp_err_t ek_system_snapshot(ek_system_info_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    *out = (ek_system_info_t) {
        .target = CONFIG_IDF_TARGET,
        .idf_version = esp_get_idf_version(),
        .reset_reason = esp_reset_reason(),
        .uptime_ms = (uint64_t)esp_timer_get_time() / 1000,
        .free_bytes = heap_caps_get_free_size(MALLOC_CAP_8BIT),
        .minimum_bytes = heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT),
        .largest_block = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
    };
    esp_chip_info(&out->chip);
    return ESP_OK;
}
