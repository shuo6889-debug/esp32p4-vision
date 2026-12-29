#include "ek_timer.h"
#include "ek_rtos.h"

esp_err_t ek_timer_open(esp_timer_handle_t *out, esp_timer_cb_t callback, void *arg)
{
    if (!out || !callback) return ESP_ERR_INVALID_ARG;
    if (*out) return ESP_ERR_INVALID_STATE;
    esp_timer_create_args_t cfg = {
        .callback = callback, .arg = arg, .dispatch_method = ESP_TIMER_TASK,
        .name = "ek_timer", .skip_unhandled_events = true,
    };
    return esp_timer_create(&cfg, out);
}

esp_err_t ek_timer_start(esp_timer_handle_t timer, uint64_t us, bool periodic)
{
    if (!timer || !us || us > INT64_MAX - (uint64_t)esp_timer_get_time()) return ESP_ERR_INVALID_ARG;
    return periodic ? esp_timer_start_periodic(timer, us) : esp_timer_start_once(timer, us);
}

esp_err_t ek_timer_stop(esp_timer_handle_t timer, uint32_t timeout_ms)
{
    if (!timer) return ESP_ERR_INVALID_ARG;
    return esp_timer_stop_blocking(timer, ek_ticks(timeout_ms));
}

esp_err_t ek_timer_close(esp_timer_handle_t *timer)
{
    if (!timer) return ESP_ERR_INVALID_ARG;
    if (!*timer) return ESP_OK;
    esp_err_t err = ek_timer_stop(*timer, UINT32_MAX);
    if (err == ESP_OK) err = esp_timer_delete(*timer);
    if (err == ESP_OK) *timer = NULL;
    return err;
}
