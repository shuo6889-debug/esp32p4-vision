#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>
#include "esp_timer.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ek_timer.h
 * @brief 微秒级 esp_timer 单次/周期定时器。回调在共享的 esp_timer 任务执行。
 * 回调只宜投递消息、发通知，避免等待、长日志和网络操作。示例在 20 ms 后通知调用任务。
 * 回调依赖的指针、任务和队列要保留至 close 成功。一个句柄由一个任务管理。
 *
 * @code
 * #include "ek_timer.h"
 * #include "ek_rtos.h"
 * #include "esp_log.h"
 * static void on_timeout(void *arg) { xTaskNotifyGive((TaskHandle_t)arg); }
 * void demo_timer(void)
 * {
 *     esp_timer_handle_t t = NULL;
 *     ESP_ERROR_CHECK(ek_timer_open(&t, on_timeout, xTaskGetCurrentTaskHandle()));
 *     esp_err_t e = ek_timer_start(t, 20000, false);
 *     if (e == ESP_OK && !ulTaskNotifyTake(pdTRUE, ek_ticks(1000))) e = ESP_ERR_TIMEOUT;
 *     ESP_ERROR_CHECK(ek_timer_close(&t));
 *     ESP_LOGI("timer", "%s", esp_err_to_name(e));
 * }
 * @endcode
 */
/** *out 初始为 NULL。创建后处于停止状态。回调参数 arg 可为 NULL。 */
esp_err_t ek_timer_open(esp_timer_handle_t *out, esp_timer_cb_t callback, void *arg);
/** 延迟或周期单位为微秒。periodic=true 时跳过休眠期间积压的周期。重设前先 stop。 */
esp_err_t ek_timer_start(esp_timer_handle_t timer, uint64_t us, bool periodic);
/** 从普通任务停止并等待正在执行的回调结束。超时不能销毁上下文，可再调一次。 */
esp_err_t ek_timer_stop(esp_timer_handle_t timer, uint32_t timeout_ms);
/** 等待回调完成再删除，成功则置空。不可在回调或 ISR 中调用。 */
esp_err_t ek_timer_close(esp_timer_handle_t *timer);

#ifdef __cplusplus
}
#endif
