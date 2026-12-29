#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>
#include "driver/gptimer.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ek_gptimer.h
 * @brief 1 MHz 硬件定时器，支持自由计数或周期中断。单位为微秒。
 * 回调运行于 ISR，只调用 FromISR 等中断安全接口。返回 true 请求切换到高优先级任务。
 * 需由同一固定核上的任务管理开关，关闭前保持参数有效。不要直接修改句柄或在 ISR 中销毁。
 * 示例用通知传递 10 ms 周期事件，独占当前任务的默认通知槽。
 *
 * @code
 * #include "ek_gptimer.h"
 * #include "ek_rtos.h"
 * #include "esp_attr.h"
 * #include "esp_log.h"
 * static bool IRAM_ATTR on_tick(gptimer_handle_t h, const gptimer_alarm_event_data_t *event, void *arg)
 * {
 *     (void)h;
 *     (void)event;
 *     BaseType_t wake = pdFALSE;
 *     vTaskNotifyGiveFromISR((TaskHandle_t)arg, &wake);
 *     return wake == pdTRUE;
 * }
 * void demo_gptimer(void)
 * {
 *     ek_gptimer_t t = {0};
 *     esp_err_t err = ek_gptimer_open(&t, 10000, on_tick, xTaskGetCurrentTaskHandle());
 *     if (err == ESP_OK) err = ek_gptimer_start(&t);
 *     if (err == ESP_OK && !ulTaskNotifyTake(pdTRUE, ek_ticks(500))) err = ESP_ERR_TIMEOUT;
 *     ESP_ERROR_CHECK(ek_gptimer_close(&t));
 *     ESP_LOGI("gptimer", "%s", esp_err_to_name(err));
 * }
 * @endcode
 */
typedef struct {
    gptimer_handle_t handle;
    bool enabled, running;
} ek_gptimer_t;

/** t 初始清零。period_us=0 且 cb=NULL 为自由计数模式。周期模式需要非空回调。
 *  频率过高会挤占 CPU 时间，先用 10000 us 验证。启用缓存安全中断时回调及数据须驻留内部 RAM。 */
esp_err_t ek_gptimer_open(ek_gptimer_t *t, uint32_t period_us, gptimer_alarm_cb_t cb, void *arg);
/** 从零开始计数。必须先停止才能再次启动。 */
esp_err_t ek_gptimer_start(ek_gptimer_t *t);
/** 周期模式读出的是本周期内的计数。 */
esp_err_t ek_gptimer_read(const ek_gptimer_t *t, uint64_t *us);
/** 暂停计数，保留外设和中断资源。 */
esp_err_t ek_gptimer_stop(ek_gptimer_t *t);
/** 依次停止、禁用、删除。若释放失败可重试，已清空时直接成功。 */
esp_err_t ek_gptimer_close(ek_gptimer_t *t);

#ifdef __cplusplus
}
#endif
