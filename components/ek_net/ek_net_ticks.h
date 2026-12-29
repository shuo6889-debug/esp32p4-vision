#pragma once

#include <stdint.h>
#include "freertos/FreeRTOS.h"

// 公开 API 已将输入限制在 INT32_MAX 毫秒。先用 64 位计算，避免长等待乘法溢出。
// 正数向上取整，0 保持为轮询。ESP-IDF 6.1 的 tick 频率上限为 1000 Hz。
static inline TickType_t ek_net_ticks(uint32_t ms)
{
    return (TickType_t)(((uint64_t)ms * configTICK_RATE_HZ + 999) / 1000);
}
