#include "ek_rtos.h"
TickType_t ek_ticks(uint32_t ms)
{
    if (ms == UINT32_MAX) return portMAX_DELAY;
    uint64_t ticks = ((uint64_t)ms * configTICK_RATE_HZ + 999) / 1000;
    return ticks < portMAX_DELAY ? (TickType_t)ticks : portMAX_DELAY - 1;
}

esp_err_t ek_task_start(const char *name, TaskFunction_t entry, void *arg,
                        uint32_t stack_bytes, UBaseType_t priority, TaskHandle_t *out)
{
    if (!name || !*name || !entry || stack_bytes < configMINIMAL_STACK_SIZE ||
        priority >= configMAX_PRIORITIES) return ESP_ERR_INVALID_ARG;
    return xTaskCreate(entry, name, stack_bytes, arg, priority, out) == pdPASS
        ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t ek_queue_open(QueueHandle_t *out, size_t depth, size_t item_bytes)
{
    if (!out || !depth || !item_bytes || depth > (SIZE_MAX - sizeof(StaticQueue_t)) / item_bytes)
        return ESP_ERR_INVALID_ARG;
    if (*out) return ESP_ERR_INVALID_STATE;
    *out = xQueueCreate(depth, item_bytes);
    return *out ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t ek_queue_send(QueueHandle_t q, const void *item, uint32_t timeout_ms)
{
    if (!q || !item) return ESP_ERR_INVALID_ARG;
    return xQueueSend(q, item, ek_ticks(timeout_ms)) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t ek_queue_recv(QueueHandle_t q, void *item, uint32_t timeout_ms)
{
    if (!q || !item) return ESP_ERR_INVALID_ARG;
    return xQueueReceive(q, item, ek_ticks(timeout_ms)) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

void ek_queue_close(QueueHandle_t *q)
{
    if (q && *q) {
        vQueueDelete(*q);
        *q = NULL;
    }
}
