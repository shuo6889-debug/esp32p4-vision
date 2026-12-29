#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ek_i2c.h
 * @brief I²C 同步主机。先创建总线，再为每个 7 位地址挂载设备，最后反向释放。
 *
 * SDA、SCL 各接上拉电阻，按电容及速率选择阻值。S3 和 P4 使用不同示例配置，
 * 先按原理图核对。仅在任务中调用，不能在该总线上注册异步回调。多个任务执行
 * 一组有先后关系的事务时，应用层对整组操作加锁，增删设备、关闭总线也要互斥。
 * 所有长度均为字节数。timeout_ms 为驱动每次等待的毫秒数，建议 50~100，
 * 正值至少按一个系统 tick 等待，-1 表示永久等待。探测时请用有限超时。
 * 成功返回 ESP_OK，传输中 NACK 通常返回 ESP_ERR_INVALID_RESPONSE。
 *
 * 微雪 ESP32-P4-Module-DEV-KIT 探测板上 ES8311，读取芯片 ID 高字节，预期 0x83。
 * 该总线还连接触摸和摄像头。若已有 BSP 初始化该总线，请复用已有 bus，
 * 略过 open 和 close。S3 示例假定外接地址为 0x68 的 MPU6050。
 * @code
 * #include "ek_i2c.h"
 * #include "esp_log.h"
 * #include "sdkconfig.h"
 *
 * void demo_i2c(void)
 * {
 *     i2c_master_bus_handle_t bus = NULL;
 *     i2c_master_dev_handle_t dev = NULL;
 *     uint8_t id = 0;
 * #if CONFIG_IDF_TARGET_ESP32P4
 *     const int sda = 7, scl = 8, addr = 0x18, reg = 0xfd;
 * #else
 *     const int sda = 8, scl = 9, addr = 0x68, reg = 0x75;
 * #endif
 *     esp_err_t err = ek_i2c_open(&bus, -1, sda, scl, false);
 *     if (err == ESP_OK) err = ek_i2c_probe(bus, addr, 100);
 *     if (err == ESP_OK) err = ek_i2c_add(bus, &dev, addr, 100000);
 *     if (err == ESP_OK) err = ek_i2c_read_reg(dev, reg, &id, 1, 100);
 *     if (err == ESP_OK) {
 *         ESP_LOGI("i2c", "ID = 0x%02x", (unsigned)id);
 *     } else {
 *         ESP_LOGE("i2c", "%s", esp_err_to_name(err));
 *     }
 *     ESP_ERROR_CHECK_WITHOUT_ABORT(ek_i2c_remove(&dev));
 *     ESP_ERROR_CHECK_WITHOUT_ABORT(ek_i2c_close(&bus));
 * }
 * @endcode
 */

/** 创建主机。*bus 初始为 NULL，port 取 -1 自动分配或指定普通端口号，不含 LP I2C。
 *  sda/scl 必须可输出。pullup 打开片内弱上拉，常规设计建议使用外部上拉。 */
esp_err_t ek_i2c_open(i2c_master_bus_handle_t *bus, int port, int sda, int scl, bool pullup);

/** 发送写地址检测 ACK。无响应返回 ESP_ERR_NOT_FOUND，超时需检查上拉和总线状态。 */
esp_err_t ek_i2c_probe(i2c_master_bus_handle_t bus, uint16_t addr, int timeout_ms);

/** *dev 初始为 NULL。addr 传 0x08~0x77 原始地址，去掉读写位且不左移。
 *  hz 为该设备的 SCL 频率，常用 100000 或 400000。挂载过程不访问硬件从机。 */
esp_err_t ek_i2c_add(i2c_master_bus_handle_t bus, i2c_master_dev_handle_t *dev,
                     uint16_t addr, uint32_t hz);

/** 同步收发。仅写时 rx=NULL、rx_len=0，仅读时 tx=NULL、tx_len=0。
 *  同时提供两段则使用 repeated START，适合写多字节地址后连续读取。
 *  例如 16 位大端寄存器地址 0x1234 可传 tx={0x12,0x34}、tx_len=2。 */
esp_err_t ek_i2c_transfer(i2c_master_dev_handle_t dev, const uint8_t *tx, size_t tx_len,
                          uint8_t *rx, size_t rx_len, int timeout_ms);

/** 先写一个 8 位寄存器地址，再通过 repeated START 读取 len 字节，len 必须大于 0。 */
esp_err_t ek_i2c_read_reg(i2c_master_dev_handle_t dev, uint8_t reg,
                          uint8_t *data, size_t len, int timeout_ms);

/** 一个事务内依次发送 8 位寄存器地址和 len 字节数据，len 必须大于 0。
 *  例如写一个字节可用 uint8_t val = 1; ek_i2c_write_reg(dev, 0x10, &val, 1, 100); */
esp_err_t ek_i2c_write_reg(i2c_master_dev_handle_t dev, uint8_t reg,
                           const uint8_t *data, size_t len, int timeout_ms);

/** 卸载设备，成功后将 *dev 清空。对已清空的句柄重复调用安全。 */
esp_err_t ek_i2c_remove(i2c_master_dev_handle_t *dev);

/** 所有设备都卸载后释放总线，成功后将 *bus 清空，允许重复关闭。 */
esp_err_t ek_i2c_close(i2c_master_bus_handle_t *bus);

#ifdef __cplusplus
}
#endif
