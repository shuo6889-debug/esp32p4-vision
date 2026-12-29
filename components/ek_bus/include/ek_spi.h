#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "driver/spi_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ek_spi.h
 * @brief SPI 主机，多设备，硬件低有效 CS，MSB 先行，按字节同步全双工传输。
 *
 * bus、dev 在首次使用前置零，打开后禁止按值复制或移动。多设备可共用总线，
 * 每个设备使用独立的 CS。仅从任务调用，同一个设备的操作由应用层串行化。
 * 增删设备或关闭前应先停止相关任务。返回 ESP_OK 或 ESP-IDF 错误码。
 *
 * 以下示例在 ESP32-S3/P4 上读取一枚外接 SPI NOR 的 JEDEC ID。
 * DNESP32S3M 用 SPI3 和 GPIO14/15/16/21，避开板载 SD 卡、LCD 共用的 SPI2。
 * 微雪 ESP32-P4-Module-DEV-KIT 用 SPI2 和 GPIO20/21/22/23。
 * 顺序为 SCLK、MOSI、MISO、CS。使用前核对板子及外接设备占用情况。
 * 读命令与占位字节必须在同一次传输内发出，CS 才会在期间一直有效。
 * @code
 * #include "ek_spi.h"
 * #include "esp_log.h"
 * #include "sdkconfig.h"
 *
 * void demo_spi(void)
 * {
 *     ek_spi_bus_t bus = {0};
 *     ek_spi_dev_t dev = {0};
 *     const uint8_t tx[] = {0x9f, 0, 0, 0};
 *     uint8_t rx[sizeof(tx)] = {0};
 * #if CONFIG_IDF_TARGET_ESP32P4
 *     const spi_host_device_t host = SPI2_HOST;
 *     const int clk = 20, mosi = 21, miso = 22, cs = 23;
 * #else
 *     const spi_host_device_t host = SPI3_HOST;
 *     const int clk = 14, mosi = 15, miso = 16, cs = 21;
 * #endif
 *     esp_err_t err = ek_spi_open(&bus, host, clk, mosi, miso, 0);
 *     if (err == ESP_OK) err = ek_spi_add(&bus, &dev, cs, 0, 1000000);
 *     if (err == ESP_OK) err = ek_spi_transfer(&dev, tx, rx, sizeof(tx));
 *     if (err == ESP_OK) {
 *         ESP_LOGI("spi", "JEDEC = %02x %02x %02x",
 *                  (unsigned)rx[1], (unsigned)rx[2], (unsigned)rx[3]);
 *     } else {
 *         ESP_LOGE("spi", "%s", esp_err_to_name(err));
 *     }
 *     ESP_ERROR_CHECK_WITHOUT_ABORT(ek_spi_remove(&dev));
 *     ESP_ERROR_CHECK_WITHOUT_ABORT(ek_spi_close(&bus));
 * }
 * @endcode
 */

/** 总线状态由组件维护。所有从设备移除前，bus 必须保持有效。 */
typedef struct {
    spi_host_device_t host;
    int sclk, mosi, miso;
    uint64_t cs_mask;
    bool opened;
} ek_spi_bus_t;

/** 设备的挂载状态，由组件维护。 */
typedef struct {
    ek_spi_bus_t *bus;
    spi_device_handle_t handle;
    int cs;
} ek_spi_dev_t;

/** 初始化通用 SPI 控制器并启用 DMA。host 推荐 SPI2_HOST，禁止使用 SPI1_HOST。
 *  仅写时 miso 可传 -1。max_bytes 为单次事务的预留字节数，0 取驱动默认值。
 *  实际上限仍受芯片约束，超过上限的操作由驱动拒绝，不自动切分。 */
esp_err_t ek_spi_open(ek_spi_bus_t *bus, spi_host_device_t host, int sclk,
                      int mosi, int miso, int max_bytes);

/** 挂载设备。cs 为独立输出脚，mode 取 0~3，hz 为目标时钟，按器件时序选择。
 *  SPI 没有通用 ACK，函数返回成功只能说明主机配置或传输完成。 */
esp_err_t ek_spi_add(ek_spi_bus_t *bus, ek_spi_dev_t *dev, int cs, int mode, int hz);

/** 传输 len 字节。tx 必填，读操作自行填充占位字节，rx 可传 NULL 丢弃回读。
 *  发送和接收区不要重叠。函数会阻塞到传输结束，驱动没有可配置的事务超时。
 *  高频调用推荐使用 4 字节对齐且长度为 4 的倍数的 DMA 缓冲区，减少临时分配。 */
esp_err_t ek_spi_transfer(const ek_spi_dev_t *dev, const void *tx, void *rx, size_t len);

/** 卸载设备并清空状态，已卸载时返回 ESP_OK。 */
esp_err_t ek_spi_remove(ek_spi_dev_t *dev);

/** 最后一个设备卸载后释放总线，仍挂载设备时返回 ESP_ERR_INVALID_STATE。 */
esp_err_t ek_spi_close(ek_spi_bus_t *bus);

#ifdef __cplusplus
}
#endif
