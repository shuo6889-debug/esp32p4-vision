#include "ek_uart.h"
#include <limits.h>
#include "ek_bus_time.h"
#include "hal/gpio_types.h"
#include "sdkconfig.h"

esp_err_t ek_uart_open(ek_uart_t *uart, uart_port_t port, int tx, int rx, int baud, int rx_bytes)
{
    if (!uart || (unsigned)port >= SOC_UART_HP_NUM || !GPIO_IS_VALID_OUTPUT_GPIO(tx) ||
        !GPIO_IS_VALID_GPIO(rx) || tx == rx || baud <= 0 || baud > SOC_UART_BITRATE_MAX ||
        rx_bytes <= (int)UART_HW_FIFO_LEN(port)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (uart->opened || uart_is_driver_installed(port)) return ESP_ERR_INVALID_STATE;
#if defined(CONFIG_ESP_CONSOLE_UART_NUM) && CONFIG_ESP_CONSOLE_UART_NUM >= 0
    if (port == CONFIG_ESP_CONSOLE_UART_NUM) return ESP_ERR_INVALID_STATE;
#endif
    const uart_config_t cfg = {
        .baud_rate = baud,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    // 先安装，再改参数和引脚，防止接管已由其他组件安装的端口。
    esp_err_t err = uart_driver_install(port, rx_bytes, 0, 0, NULL, 0);
    if (err != ESP_OK) return err;
    *uart = (ek_uart_t){ .port = port, .opened = true };
    err = uart_param_config(port, &cfg);
    if (err == ESP_OK) err = uart_set_pin(port, tx, rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err != ESP_OK) ek_uart_close(uart);
    return err;
}

esp_err_t ek_uart_read(const ek_uart_t *uart, void *buf, size_t capacity,
                       size_t *got, uint32_t timeout_ms)
{
    if (!got) return ESP_ERR_INVALID_ARG;
    *got = 0;
    if (!uart || !buf || !capacity || capacity > INT_MAX) return ESP_ERR_INVALID_ARG;
    if (!uart->opened) return ESP_ERR_INVALID_STATE;

    // 若直接读 capacity 字节，驱动会在已有部分数据时继续等待缓冲区填满。
    int n = uart_read_bytes(uart->port, buf, 1, ek_bus_ticks(timeout_ms));
    if (n < 0) return ESP_FAIL;
    if (n == 0) return ESP_ERR_TIMEOUT;
    *got = 1;
    if (capacity > 1) {
        n = uart_read_bytes(uart->port, (uint8_t *)buf + 1, capacity - 1, 0);
        if (n < 0) return ESP_FAIL;
        *got += (size_t)n;
    }
    return ESP_OK;
}

esp_err_t ek_uart_write(const ek_uart_t *uart, const void *data, size_t len)
{
    if (!uart || !data || !len || len > INT_MAX) return ESP_ERR_INVALID_ARG;
    if (!uart->opened) return ESP_ERR_INVALID_STATE;
    return uart_write_bytes(uart->port, data, len) == (int)len ? ESP_OK : ESP_FAIL;
}

esp_err_t ek_uart_wait_tx(const ek_uart_t *uart, uint32_t timeout_ms)
{
    if (!uart) return ESP_ERR_INVALID_ARG;
    if (!uart->opened) return ESP_ERR_INVALID_STATE;
    return uart_wait_tx_done(uart->port, ek_bus_ticks(timeout_ms));
}

esp_err_t ek_uart_discard_rx(const ek_uart_t *uart)
{
    if (!uart) return ESP_ERR_INVALID_ARG;
    if (!uart->opened) return ESP_ERR_INVALID_STATE;
    return uart_flush_input(uart->port);
}

esp_err_t ek_uart_close(ek_uart_t *uart)
{
    if (!uart) return ESP_ERR_INVALID_ARG;
    if (!uart->opened) return ESP_OK;
    esp_err_t err = uart_driver_delete(uart->port);
    if (err == ESP_OK) *uart = (ek_uart_t){0};
    return err;
}
