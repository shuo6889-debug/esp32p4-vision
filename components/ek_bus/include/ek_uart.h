#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "driver/uart.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ek_uart.h
 * @brief UART 8N1 全双工，无流控，接收使用环形缓冲。仅在任务上下文调用。
 *
 * 第一次打开前将对象清零，使用期间不要复制。每个端口只允许一个接收者，
 * 关闭前停止所有收发。仅处理原始字节流，分帧、校验及重发由应用自行实现。
 *
 * S3 示例使用 TX=17、RX=18，微雪 ESP32-P4-Module-DEV-KIT 使用 TX=26、RX=27。
 * 先核对原理图及控制台分配，勿占用 P4 与 C6 互联的 GPIO14~19。对接 USB 转串口
 * 模块时使用兼容的逻辑电平，TX 对 RX、RX 对 TX，并共地。串口终端设置为
 * 115200 8N1。在 5 秒内输入一段数据，示例把首批收到的字节原样回传一次。
 * @code
 * #include "ek_uart.h"
 * #include "esp_log.h"
 * #include "sdkconfig.h"
 *
 * void demo_uart(void)
 * {
 *     ek_uart_t uart = {0};
 *     uint8_t buf[128];
 *     size_t got = 0;
 * #if CONFIG_IDF_TARGET_ESP32P4
 *     const int tx = 26, rx = 27;
 * #else
 *     const int tx = 17, rx = 18;
 * #endif
 *     esp_err_t err = ek_uart_open(&uart, UART_NUM_1, tx, rx, 115200, 1024);
 *     if (err == ESP_OK) err = ek_uart_read(&uart, buf, sizeof(buf), &got, 5000);
 *     if (err == ESP_OK) err = ek_uart_write(&uart, buf, got);
 *     if (err == ESP_OK) err = ek_uart_wait_tx(&uart, 200);
 *     if (err != ESP_OK) ESP_LOGW("uart", "%s", esp_err_to_name(err));
 *     ESP_ERROR_CHECK_WITHOUT_ABORT(ek_uart_close(&uart));
 * }
 * @endcode
 */

/** 状态由组件内部维护。 */
typedef struct {
    uart_port_t port;
    bool opened;
} ek_uart_t;

/** 独占一个普通 UART 端口，tx/rx 分别为发送和接收 GPIO，baud 为波特率。
 *  rx_bytes 为接收缓冲字节数，需大于 UART_HW_FIFO_LEN(port)。
 *  已被安装驱动的端口或当前 UART 控制台返回 ESP_ERR_INVALID_STATE。 */
esp_err_t ek_uart_open(ek_uart_t *uart, uart_port_t port, int tx, int rx, int baud, int rx_bytes);

/** 等待首字节，随后立即取出当前可用数据，最多读取 capacity 字节，不追加 '\0'。
 *  timeout_ms 为首字节等待毫秒数，0 表示轮询。正值向上取整到系统 tick。
 *  收到至少一个字节返回 ESP_OK，超时返回 ESP_ERR_TIMEOUT，*got 为实际字节数。 */
esp_err_t ek_uart_read(const ek_uart_t *uart, void *buf, size_t capacity,
                       size_t *got, uint32_t timeout_ms);

/** 阻塞写 len 字节至发送 FIFO，不设置写入超时。若需等待最后一位发出，
 *  请紧接着调用 ek_uart_wait_tx。字符串可传 strlen(s)，避免发送末尾的 '\0'。 */
esp_err_t ek_uart_write(const ek_uart_t *uart, const void *data, size_t len);

/** 等待发送完成，timeout_ms 以毫秒计，超时返回 ESP_ERR_TIMEOUT。 */
esp_err_t ek_uart_wait_tx(const ek_uart_t *uart, uint32_t timeout_ms);

/** 丢弃输入缓存中的所有数据，仅用于主动重新同步帧边界。 */
esp_err_t ek_uart_discard_rx(const ek_uart_t *uart);

/** 释放驱动并清空状态。允许重复关闭，关闭过程不会主动等待剩余字节发送完成。 */
esp_err_t ek_uart_close(ek_uart_t *uart);

#ifdef __cplusplus
}
#endif
