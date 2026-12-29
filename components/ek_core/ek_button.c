#include "ek_button.h"
esp_err_t ek_button_init(ek_button_t *key, uint32_t debounce_ms, uint32_t long_ms)
{
    if (!key || !debounce_ms || long_ms <= debounce_ms || long_ms > INT32_MAX)
        return ESP_ERR_INVALID_ARG;
    *key = (ek_button_t){.debounce_ms = debounce_ms, .long_ms = long_ms};
    return ESP_OK;
}

ek_button_event_t ek_button_poll(ek_button_t *key, bool pressed, uint32_t now_ms)
{
    if (!key || !key->debounce_ms) return EK_BUTTON_NONE;
    if (pressed != key->raw) {
        key->raw = pressed;
        key->changed_at = now_ms;
    }
    if (key->stable != pressed && now_ms - key->changed_at >= key->debounce_ms) {
        key->stable = pressed;
        if (pressed) {
            key->pressed_at = key->changed_at;
            key->reported = false;
            return EK_BUTTON_DOWN;
        }
        return key->reported ? EK_BUTTON_UP_AFTER_LONG : EK_BUTTON_SHORT;
    }
    // 松开防抖阶段按最后一次下降前的持续时间判断，避免把短按延长成一次长按。
    uint32_t end = pressed ? now_ms : key->changed_at;
    if (key->stable && !key->reported && end - key->pressed_at >= key->long_ms) {
        key->reported = true;
        return EK_BUTTON_LONG;
    }
    return EK_BUTTON_NONE;
}
