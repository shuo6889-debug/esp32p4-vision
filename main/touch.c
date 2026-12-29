#include "touch.h"
#include <stdint.h>
#include "ek_i2c.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// 协议参考乐鑫 esp_lcd_touch_st7123，按轮询方式读取，无需连接 INT 或单独复位。
// https://github.com/espressif/esp-iot-solution/tree/master/components/display/lcd_touch/esp_lcd_touch_st7123
enum {
    TOUCH_ADDR = 0x55,
    TOUCH_CLOCK_HZ = 400000,
    TOUCH_WIDTH = 480,
    TOUCH_HEIGHT = 800,
    REG_MAX_X = 0x0005,      // 连续五字节为最大 X、最大 Y、触点槽位数
    REG_INFO = 0x0010,
    REG_POINTS = 0x0014,
    SLOT_BYTES = 7,
    MAX_SLOTS = 10,
};

static i2c_master_dev_handle_t s_touch;
static uint8_t s_slots;

static esp_err_t read_register(uint16_t reg, uint8_t *dst, size_t size)
{
    // 寄存器地址是 16 位大端。使用写地址 + 重复起始 + 读数据的一次事务。
    const uint8_t addr[] = { (uint8_t)(reg >> 8), (uint8_t)reg };
    return ek_i2c_transfer(s_touch, addr, sizeof(addr), dst, size, 30);
}

esp_err_t touch_init(i2c_master_bus_handle_t bus)
{
    if (!bus) return ESP_ERR_INVALID_ARG;
    if (s_touch) return ESP_ERR_INVALID_STATE;
    esp_err_t err = ek_i2c_add(bus, &s_touch, TOUCH_ADDR, TOUCH_CLOCK_HZ);
    if (err != ESP_OK) return err;

    // LCD 启动后触摸固件可能尚未就绪，短暂重试。缓存的是硬件上限，并非当前手指数。
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (attempt) vTaskDelay(pdMS_TO_TICKS(25) + 1);
        err = ek_i2c_probe(bus, TOUCH_ADDR, 30);
        if (err != ESP_OK) continue;
        uint8_t info[5];
        err = read_register(REG_MAX_X, info, sizeof(info));
        if (err != ESP_OK) continue;
        if (!info[4] || info[4] > MAX_SLOTS) {
            err = ESP_ERR_INVALID_RESPONSE;
            continue;
        }
        s_slots = info[4];
        ESP_LOGI("touch", "ST7123 @0x55 max=%dx%d slots=%d",
                 (info[0] << 8) | info[1], (info[2] << 8) | info[3], s_slots);
        return ESP_OK;
    }
    touch_deinit();
    return err;
}

esp_err_t touch_read(bool *down, int *x, int *y)
{
    if (!down || !x || !y) return ESP_ERR_INVALID_ARG;
    *down = false;
    *x = *y = 0;
    if (!s_touch || !s_slots) return ESP_ERR_INVALID_STATE;

    uint8_t flags;
    esp_err_t err = read_register(REG_INFO, &flags, 1);
    if (err != ESP_OK) return err;
    if (!(flags & 0x08)) return ESP_OK;  // bit 3 为 with_coord

    uint8_t reports[MAX_SLOTS * SLOT_BYTES];
    err = read_register(REG_POINTS, reports, s_slots * SLOT_BYTES);
    if (err != ESP_OK) return err;
    bool invalid = false;
    for (unsigned i = 0; i < s_slots; ++i) {
        const uint8_t *p = &reports[i * SLOT_BYTES];
        if (!(p[0] & 0x80)) continue;    // bit 7 为 valid，bit 6 保留
        const int px = ((p[0] & 0x3f) << 8) | p[1];
        const int py = (p[2] << 8) | p[3];
        if (px >= TOUCH_WIDTH || py >= TOUCH_HEIGHT) { invalid = true; continue; }
        *x = px;
        *y = py;
        *down = true;
        return ESP_OK;
    }
    // 若报告了按下但坐标全部越界，不能将异常数据解释成松手发送。
    return invalid ? ESP_ERR_INVALID_RESPONSE : ESP_OK;
}

esp_err_t touch_deinit(void)
{
    esp_err_t err = ek_i2c_remove(&s_touch);
    if (err == ESP_OK) s_slots = 0;
    return err;
}
