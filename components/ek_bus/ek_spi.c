#include "ek_spi.h"
#include <limits.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "hal/gpio_types.h"

esp_err_t ek_spi_open(ek_spi_bus_t *bus, spi_host_device_t host, int sclk,
                      int mosi, int miso, int max_bytes)
{
    if (!bus || host < SPI2_HOST || host >= SPI_HOST_MAX ||
        !GPIO_IS_VALID_OUTPUT_GPIO(sclk) || !GPIO_IS_VALID_OUTPUT_GPIO(mosi) ||
        (miso != -1 && !GPIO_IS_VALID_GPIO(miso)) ||
        sclk == mosi || sclk == miso || mosi == miso ||
        max_bytes < 0 || max_bytes > INT_MAX / 8) {
        return ESP_ERR_INVALID_ARG;
    }
    if (bus->opened) return ESP_ERR_INVALID_STATE;
    const spi_bus_config_t cfg = {
        .sclk_io_num = sclk,
        .mosi_io_num = mosi,
        .miso_io_num = miso,
        .quadwp_io_num = -1, .quadhd_io_num = -1,
        .data4_io_num = -1, .data5_io_num = -1,
        .data6_io_num = -1, .data7_io_num = -1,
        .max_transfer_sz = max_bytes,
    };
    esp_err_t err = spi_bus_initialize(host, &cfg, SPI_DMA_CH_AUTO);
    if (err == ESP_OK) {
        *bus = (ek_spi_bus_t){
            .host = host, .sclk = sclk, .mosi = mosi, .miso = miso, .opened = true,
        };
    }
    return err;
}

esp_err_t ek_spi_add(ek_spi_bus_t *bus, ek_spi_dev_t *dev, int cs, int mode, int hz)
{
    if (!bus || !dev || !GPIO_IS_VALID_OUTPUT_GPIO(cs) || cs >= 64 ||
        mode < 0 || mode > 3 || hz <= 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!bus->opened || dev->handle || (bus->cs_mask & (UINT64_C(1) << cs))) {
        return ESP_ERR_INVALID_STATE;
    }
    if (cs == bus->sclk || cs == bus->mosi || cs == bus->miso) return ESP_ERR_INVALID_ARG;
    const spi_device_interface_config_t cfg = {
        .clock_speed_hz = hz,
        .mode = mode,
        .spics_io_num = cs,
        .queue_size = 1,
    };
    spi_device_handle_t handle = NULL;
    esp_err_t err = spi_bus_add_device(bus->host, &cfg, &handle);
    if (err == ESP_OK) {
        *dev = (ek_spi_dev_t){ .bus = bus, .handle = handle, .cs = cs };
        bus->cs_mask |= UINT64_C(1) << cs;
    }
    return err;
}

esp_err_t ek_spi_transfer(const ek_spi_dev_t *dev, const void *tx, void *rx, size_t len)
{
    if (!dev || !tx || !len || len > SIZE_MAX / 8 || tx == rx) return ESP_ERR_INVALID_ARG;
    if (!dev->handle || !dev->bus || !dev->bus->opened) return ESP_ERR_INVALID_STATE;
    if (rx && dev->bus->miso == -1) return ESP_ERR_INVALID_ARG;
    spi_transaction_t t = { .length = len * 8 };
    if (len <= sizeof(t.tx_data)) {
        // 短包直接放在描述符里，避免 DMA 按字写回时覆盖用户短数组的尾部。
        t.flags = SPI_TRANS_USE_TXDATA | (rx ? SPI_TRANS_USE_RXDATA : 0);
        memcpy(t.tx_data, tx, len);
        esp_err_t err = spi_device_transmit(dev->handle, &t);
        if (err == ESP_OK && rx) memcpy(rx, t.rx_data, len);
        return err;
    }

    t.tx_buffer = tx;
    t.rx_buffer = rx;
    if (rx && len % 4 != 0) {
        // 仅给接收缓冲区补齐至整字。总线上仍准确发出 len 个字节。
        size_t max_len = 0;
        esp_err_t err = spi_bus_get_max_transaction_len(dev->bus->host, &max_len);
        if (err != ESP_OK) return err;
        if (len > max_len) return ESP_ERR_INVALID_SIZE;
        t.rx_buffer = heap_caps_malloc((len + 3) & ~(size_t)3, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        if (!t.rx_buffer) return ESP_ERR_NO_MEM;
    }
    esp_err_t err = spi_device_transmit(dev->handle, &t);
    if (t.rx_buffer != rx) {
        if (err == ESP_OK) memcpy(rx, t.rx_buffer, len);
        heap_caps_free(t.rx_buffer);
    }
    return err;
}

esp_err_t ek_spi_remove(ek_spi_dev_t *dev)
{
    if (!dev) return ESP_ERR_INVALID_ARG;
    if (!dev->handle) return ESP_OK;
    esp_err_t err = spi_bus_remove_device(dev->handle);
    if (err == ESP_OK) {
        dev->bus->cs_mask &= ~(UINT64_C(1) << dev->cs);
        *dev = (ek_spi_dev_t){0};
    }
    return err;
}

esp_err_t ek_spi_close(ek_spi_bus_t *bus)
{
    if (!bus) return ESP_ERR_INVALID_ARG;
    if (!bus->opened) return ESP_OK;
    if (bus->cs_mask) return ESP_ERR_INVALID_STATE;
    esp_err_t err = spi_bus_free(bus->host);
    if (err == ESP_OK) *bus = (ek_spi_bus_t){0};
    return err;
}
