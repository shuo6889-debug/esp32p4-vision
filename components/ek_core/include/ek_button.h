#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ek_button.h
 * @brief 纯软件按键消抖、短按和长按检测。无动态分配，不接管 GPIO。
 * 每 5～10 ms 传入一次逻辑按下状态和单调毫秒数。长按只报一次，松开不再报短按。
 * 使用无符号差值，可跨越 32 位毫秒计数回绕。两次调用间隔应远小于 2^31 ms。
 * S3M 使用 BOOT 按键，复位时不要按住。P4 用外接按键，连接 GPIO5 与 GND。
 *
 * @code
 * #include "ek_button.h"
 * #include "driver/gpio.h"
 * #include "esp_timer.h"
 * #include "esp_log.h"
 * #include "ek_rtos.h"
 * void demo_button(void)
 * {
 * #if CONFIG_IDF_TARGET_ESP32S3
 *     const gpio_num_t pin = GPIO_NUM_0;
 * #else
 *     const gpio_num_t pin = GPIO_NUM_5;
 * #endif
 *     gpio_config_t cfg = { .pin_bit_mask = 1ULL << pin, .mode = GPIO_MODE_INPUT,
 *                           .pull_up_en = GPIO_PULLUP_ENABLE };
 *     ek_button_t key;
 *     ESP_ERROR_CHECK(ek_button_init(&key, 25, 800));
 *     ESP_ERROR_CHECK(gpio_config(&cfg));
 *     for (int i = 0; i < 1000; ++i) {
 *         uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
 *         ek_button_event_t e = ek_button_poll(&key, !gpio_get_level(pin), now);
 *         if (e == EK_BUTTON_SHORT) ESP_LOGI("key", "short");
 *         if (e == EK_BUTTON_LONG) ESP_LOGI("key", "long");
 *         vTaskDelay(ek_ticks(10));
 *     }
 *     ESP_ERROR_CHECK(gpio_reset_pin(pin));
 * }
 * @endcode
 */
typedef enum {
    EK_BUTTON_NONE, EK_BUTTON_DOWN, EK_BUTTON_SHORT, EK_BUTTON_LONG, EK_BUTTON_UP_AFTER_LONG
} ek_button_event_t;

typedef struct {
    uint32_t debounce_ms, long_ms, changed_at, pressed_at;
    bool raw, stable, reported;
} ek_button_t;

/** 初始化为松开。debounce_ms > 0，long_ms 必须大于 debounce_ms。 */
esp_err_t ek_button_init(ek_button_t *key, uint32_t debounce_ms, uint32_t long_ms);
/** pressed=true 代表按下。消抖后产生 DOWN，短按松开产生 SHORT，长按期间产生 LONG，
 *  长按松开产生 UP_AFTER_LONG。每轮至多返回一个事件。每个按键用独立对象。 */
ek_button_event_t ek_button_poll(ek_button_t *key, bool pressed, uint32_t now_ms);

#ifdef __cplusplus
}
#endif
