#pragma once

#include "esp_err.h"
#include <stdint.h>
#include <stddef.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ek_rtos.h
 * @brief FreeRTOS 任务和定长消息队列。示例把 42 按值传给消费方。
 * 只在任务上下文调用。跨任务时传输结构体建议按值复制，传指针要另行约定所有权。
 * 队列使用结束后由唯一持有方清理，生产者、消费者及等待者都必须先停止访问。
 *
 * @code
 * #include "ek_rtos.h"
 * #include "esp_log.h"
 * void demo_rtos(void)
 * {
 *     QueueHandle_t q = NULL;
 *     uint32_t tx = 42, rx = 0;
 *     ESP_ERROR_CHECK(ek_queue_open(&q, 4, sizeof(tx)));
 *     esp_err_t err = ek_queue_send(q, &tx, 0);
 *     if (err == ESP_OK) err = ek_queue_recv(q, &rx, 100);
 *     if (err == ESP_OK) ESP_LOGI("queue", "rx=%lu", (unsigned long)rx);
 *     else ESP_LOGE("queue", "%s", esp_err_to_name(err));
 *     ek_queue_close(&q);
 * }
 * @endcode
 */
/** ms=0 不等待，UINT32_MAX 映射到 portMAX_DELAY，其余向上取整并饱和。
 *  tick 有调度相位误差，需要精确触发时用硬件定时器。 */
TickType_t ek_ticks(uint32_t ms);

/** 动态创建不绑核的普通任务。stack_bytes 为字节数，任务结束时调用 vTaskDelete(NULL)。
 *  arg 必须在使用期间有效，out 可为 NULL。示例见 ek_button.h 的轮询，可移入任务。
 *  如 ek_task_start("poll", poll_task, ctx, 4096, 4, &handle)。 */
esp_err_t ek_task_start(const char *name, TaskFunction_t entry, void *arg,
                        uint32_t stack_bytes, UBaseType_t priority, TaskHandle_t *out);

/** *out 初始化为 NULL。depth 是最大消息条数，item_bytes 是单条消息大小（字节）。 */
esp_err_t ek_queue_open(QueueHandle_t *out, size_t depth, size_t item_bytes);
/** 复制一条消息。item 必须至少有 item_bytes 字节。队满等待结束返回 ESP_ERR_TIMEOUT。 */
esp_err_t ek_queue_send(QueueHandle_t q, const void *item, uint32_t timeout_ms);
/** 接收并移除一条消息。item 必须可写，容量与创建时一致。队空超时返回 ESP_ERR_TIMEOUT。 */
esp_err_t ek_queue_recv(QueueHandle_t q, void *item, uint32_t timeout_ms);
/** 释放队列并置空，不释放消息中的指针。 */
void ek_queue_close(QueueHandle_t *q);

#ifdef __cplusplus
}
#endif
