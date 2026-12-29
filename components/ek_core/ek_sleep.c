#include "ek_sleep.h"
static esp_err_t run_sleep(uint32_t ms, int deep, uint32_t *causes)
{
    if (!ms) return ESP_ERR_INVALID_ARG;
    esp_err_t err = esp_sleep_enable_timer_wakeup((uint64_t)ms * 1000);
    if (err != ESP_OK) return err;
    err = deep ? esp_deep_sleep_try_to_start() : esp_light_sleep_start();
    if (err == ESP_OK && causes) *causes = esp_sleep_get_wakeup_causes();
    esp_err_t cleanup = esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
    return err == ESP_OK ? cleanup : err;
}

esp_err_t ek_sleep_light_ms(uint32_t ms, uint32_t *causes)
{
    return run_sleep(ms, 0, causes);
}

esp_err_t ek_sleep_deep_ms(uint32_t ms)
{
    return run_sleep(ms, 1, NULL);
}
