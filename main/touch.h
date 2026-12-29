#pragma once

#include <stdbool.h>
#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化 ST7123 触摸，借用已有的 I²C 主总线（SDA=7、SCL=8）。
 *
 * 先由 LCD 驱动完成面板上电、复位和初始化，然后调用 touch_init(bus)。
 * 使用 7 位设备地址 0x55，SCL 为 400 kHz，无独立复位、IRQ 和坐标翻转。
 * 三个接口在任务中串行使用，共享总线的生命周期由调用者负责。
 */
esp_err_t touch_init(i2c_master_bus_handle_t bus);

/**
 * @brief 轮询第一个有效触点，建议间隔 10～20 ms。
 * ESP_OK 时 down 表示当前是否按下。只有按下时 x、y 有效，左上角为原点，
 * x 范围 0～479，y 范围 0～799。未按下时坐标清零。
 * I²C 失败时返回驱动错误，调用方应跳过本次更新，避免误判为松手。
 */
esp_err_t touch_read(bool *down, int *x, int *y);

/** 只移除触摸设备，不关闭主总线。可重复调用。 */
esp_err_t touch_deinit(void);

#ifdef __cplusplus
}
#endif
