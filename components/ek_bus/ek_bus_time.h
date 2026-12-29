#pragma once

#include <stdint.h>
#include "freertos/FreeRTOS.h"

// UART 的底层接口按 tick 等待。用 64 位计算，非零等待向上取整，避免退化为轮询。
static inline TickType_t ek_bus_ticks(uint32_t ms)
{
    return (TickType_t)(((uint64_t)ms * configTICK_RATE_HZ + 999) / 1000);
}

// I2C 和 I2S 直接接收毫秒，内部会截断到 tick。正值至少给一个 tick。
static inline int ek_bus_wait_ms(int ms)
{
    const int min_ms = (1000 + configTICK_RATE_HZ - 1) / configTICK_RATE_HZ;
    return ms > 0 && ms < min_ms ? min_ms : ms;
}
