#include "ek_gptimer.h"
esp_err_t ek_gptimer_open(ek_gptimer_t *t, uint32_t period_us, gptimer_alarm_cb_t cb, void *arg)
{
    if (!t || (period_us != 0) != (cb != NULL)) return ESP_ERR_INVALID_ARG;
    if (t->handle) return ESP_ERR_INVALID_STATE;
    const gptimer_config_t cfg = {
        .clk_src = GPTIMER_CLK_SRC_DEFAULT, .direction = GPTIMER_COUNT_UP,
        .resolution_hz = 1000000,
    };
    esp_err_t e = gptimer_new_timer(&cfg, &t->handle);
    if (e != ESP_OK) return e;
    if (cb) {
        const gptimer_event_callbacks_t cbs = { .on_alarm = cb };
        const gptimer_alarm_config_t alarm = {
            .alarm_count = period_us, .reload_count = 0, .flags.auto_reload_on_alarm = true,
        };
        e = gptimer_register_event_callbacks(t->handle, &cbs, arg);
        if (e == ESP_OK) e = gptimer_set_alarm_action(t->handle, &alarm);
    }
    if (e == ESP_OK) e = gptimer_enable(t->handle);
    if (e == ESP_OK) t->enabled = true;
    else ek_gptimer_close(t);
    return e;
}

esp_err_t ek_gptimer_start(ek_gptimer_t *t)
{
    if (!t) return ESP_ERR_INVALID_ARG;
    if (!t->enabled || t->running) return ESP_ERR_INVALID_STATE;
    esp_err_t e = gptimer_set_raw_count(t->handle, 0);
    if (e == ESP_OK) e = gptimer_start(t->handle);
    if (e == ESP_OK) t->running = true;
    return e;
}

esp_err_t ek_gptimer_read(const ek_gptimer_t *t, uint64_t *us)
{
    if (!t || !us) return ESP_ERR_INVALID_ARG;
    if (!t->enabled) return ESP_ERR_INVALID_STATE;
    return gptimer_get_raw_count(t->handle, us);
}

esp_err_t ek_gptimer_stop(ek_gptimer_t *t)
{
    if (!t) return ESP_ERR_INVALID_ARG;
    if (!t->running) return ESP_OK;
    esp_err_t e = gptimer_stop(t->handle);
    if (e == ESP_OK) t->running = false;
    return e;
}

esp_err_t ek_gptimer_close(ek_gptimer_t *t)
{
    if (!t) return ESP_ERR_INVALID_ARG;
    if (!t->handle) return ESP_OK;
    esp_err_t e = ek_gptimer_stop(t);
    if (e == ESP_OK && t->enabled) {
        e = gptimer_disable(t->handle);
        if (e == ESP_OK) t->enabled = false;
    }
    if (e == ESP_OK) e = gptimer_del_timer(t->handle);
    if (e == ESP_OK) *t = (ek_gptimer_t){0};
    return e;
}
