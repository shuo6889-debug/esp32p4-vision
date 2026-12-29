#include "ek_i2c.h"
#include "ek_bus_time.h"

static bool valid_address(uint16_t addr)
{
    return addr >= 0x08 && addr <= 0x77;
}

esp_err_t ek_i2c_open(i2c_master_bus_handle_t *bus, int port, int sda, int scl, bool pullup)
{
    if (!bus || port < -1 || port >= (int)SOC_HP_I2C_NUM || sda == scl ||
        !GPIO_IS_VALID_OUTPUT_GPIO(sda) || !GPIO_IS_VALID_OUTPUT_GPIO(scl)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (*bus) return ESP_ERR_INVALID_STATE;
    const i2c_master_bus_config_t cfg = {
        .i2c_port = port,
        .sda_io_num = sda,
        .scl_io_num = scl,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = pullup,
    };
    return i2c_new_master_bus(&cfg, bus);
}

esp_err_t ek_i2c_probe(i2c_master_bus_handle_t bus, uint16_t addr, int timeout_ms)
{
    if (!bus || !valid_address(addr) || timeout_ms <= 0) return ESP_ERR_INVALID_ARG;
    return i2c_master_probe(bus, addr, ek_bus_wait_ms(timeout_ms));
}

esp_err_t ek_i2c_add(i2c_master_bus_handle_t bus, i2c_master_dev_handle_t *dev,
                     uint16_t addr, uint32_t hz)
{
    if (!bus || !dev || !valid_address(addr) || !hz || hz > 400000) return ESP_ERR_INVALID_ARG;
    if (*dev) return ESP_ERR_INVALID_STATE;
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = hz,
    };
    return i2c_master_bus_add_device(bus, &cfg, dev);
}

esp_err_t ek_i2c_transfer(i2c_master_dev_handle_t dev, const uint8_t *tx, size_t tx_len,
                          uint8_t *rx, size_t rx_len, int timeout_ms)
{
    if (!dev || timeout_ms < -1 || (!tx_len && !rx_len) ||
        (tx_len && !tx) || (rx_len && !rx)) {
        return ESP_ERR_INVALID_ARG;
    }
    int ms = ek_bus_wait_ms(timeout_ms);
    if (!rx_len) return i2c_master_transmit(dev, tx, tx_len, ms);
    if (!tx_len) return i2c_master_receive(dev, rx, rx_len, ms);
    return i2c_master_transmit_receive(dev, tx, tx_len, rx, rx_len, ms);
}

esp_err_t ek_i2c_read_reg(i2c_master_dev_handle_t dev, uint8_t reg,
                          uint8_t *data, size_t len, int timeout_ms)
{
    if (!len) return ESP_ERR_INVALID_ARG;
    return ek_i2c_transfer(dev, &reg, 1, data, len, timeout_ms);
}

esp_err_t ek_i2c_write_reg(i2c_master_dev_handle_t dev, uint8_t reg,
                           const uint8_t *data, size_t len, int timeout_ms)
{
    if (!dev || !data || !len || timeout_ms < -1) return ESP_ERR_INVALID_ARG;
    // 两个片段组成一个写事务。驱动同步消费局部变量 reg 和调用方的缓冲区。
    i2c_master_transmit_multi_buffer_info_t parts[] = {
        { .write_buffer = &reg, .buffer_size = 1 },
        { .write_buffer = data, .buffer_size = len },
    };
    return i2c_master_multi_buffer_transmit(dev, parts, 2, ek_bus_wait_ms(timeout_ms));
}

esp_err_t ek_i2c_remove(i2c_master_dev_handle_t *dev)
{
    if (!dev) return ESP_ERR_INVALID_ARG;
    if (!*dev) return ESP_OK;
    esp_err_t err = i2c_master_bus_rm_device(*dev);
    if (err == ESP_OK) *dev = NULL;
    return err;
}

esp_err_t ek_i2c_close(i2c_master_bus_handle_t *bus)
{
    if (!bus) return ESP_ERR_INVALID_ARG;
    if (!*bus) return ESP_OK;
    esp_err_t err = i2c_del_master_bus(*bus);
    if (err == ESP_OK) *bus = NULL;
    return err;
}
