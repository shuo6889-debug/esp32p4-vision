#include "ek_i2s.h"
#include <limits.h>
#include "ek_bus_time.h"

static bool valid_pins(const ek_i2s_config_t *cfg)
{
    if (!GPIO_IS_VALID_OUTPUT_GPIO(cfg->bclk) || !GPIO_IS_VALID_OUTPUT_GPIO(cfg->ws) ||
        (cfg->din == -1 && cfg->dout == -1) ||
        (cfg->din != -1 && !GPIO_IS_VALID_GPIO(cfg->din)) ||
        (cfg->dout != -1 && !GPIO_IS_VALID_OUTPUT_GPIO(cfg->dout)) ||
        (cfg->mclk != -1 && !GPIO_IS_VALID_OUTPUT_GPIO(cfg->mclk))) {
        return false;
    }
    const int pins[] = { cfg->bclk, cfg->ws, cfg->din, cfg->dout, cfg->mclk };
    for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); ++i) {
        if (pins[i] == -1) continue;
        for (size_t j = 0; j < i; ++j) {
            if (pins[i] == pins[j]) return false;
        }
    }
    return true;
}

esp_err_t ek_i2s_open(ek_i2s_t *audio, const ek_i2s_config_t *cfg)
{
    if (!audio || !cfg || !valid_pins(cfg) || cfg->rate_hz < 8000 || cfg->rate_hz > 192000 ||
        (cfg->bits != 16 && cfg->bits != 32)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (audio->tx || audio->rx) return ESP_ERR_INVALID_STATE;

    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(cfg->port, I2S_ROLE_MASTER);
    chan.auto_clear_after_cb = true;  // 播放任务缺数据时，避免循环播出过期的样本。
    const i2s_data_bit_width_t width = cfg->bits == 16 ?
        I2S_DATA_BIT_WIDTH_16BIT : I2S_DATA_BIT_WIDTH_32BIT;
    const i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(cfg->rate_hz),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(width, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .bclk = cfg->bclk, .ws = cfg->ws, .mclk = cfg->mclk,
            .din = cfg->din, .dout = cfg->dout,
        },
    };
    i2s_chan_handle_t tx = NULL, rx = NULL;
    esp_err_t err = i2s_new_channel(&chan, cfg->dout == -1 ? NULL : &tx,
                                    cfg->din == -1 ? NULL : &rx);
    if (err != ESP_OK) return err;
    *audio = (ek_i2s_t){ .tx = tx, .rx = rx, .frame_bytes = 2 * (cfg->bits / 8) };

    // 双向通道要先完成两侧配置再开启时钟，失败时按实际运行状态回收。
    if (tx) err = i2s_channel_init_std_mode(tx, &std_cfg);
    if (err == ESP_OK && rx) err = i2s_channel_init_std_mode(rx, &std_cfg);
    if (err == ESP_OK && tx) {
        err = i2s_channel_enable(tx);
        audio->tx_running = err == ESP_OK;
    }
    if (err == ESP_OK && rx) {
        err = i2s_channel_enable(rx);
        audio->rx_running = err == ESP_OK;
    }
    if (err != ESP_OK) ek_i2s_close(audio);
    return err;
}

esp_err_t ek_i2s_read(const ek_i2s_t *audio, void *buf, size_t len, size_t *got, int timeout_ms)
{
    if (!got) return ESP_ERR_INVALID_ARG;
    *got = 0;
    if (!audio || !buf || timeout_ms < 0) return ESP_ERR_INVALID_ARG;
    if (!audio->rx_running || !audio->frame_bytes) return ESP_ERR_INVALID_STATE;
    if (!len || len > INT_MAX || len % audio->frame_bytes) return ESP_ERR_INVALID_SIZE;
    return i2s_channel_read(audio->rx, buf, len, got, ek_bus_wait_ms(timeout_ms));
}

esp_err_t ek_i2s_write(const ek_i2s_t *audio, const void *buf, size_t len, size_t *sent, int timeout_ms)
{
    if (!sent) return ESP_ERR_INVALID_ARG;
    *sent = 0;
    if (!audio || !buf || timeout_ms < 0) return ESP_ERR_INVALID_ARG;
    if (!audio->tx_running || !audio->frame_bytes) return ESP_ERR_INVALID_STATE;
    if (!len || len > INT_MAX || len % audio->frame_bytes) return ESP_ERR_INVALID_SIZE;
    return i2s_channel_write(audio->tx, buf, len, sent, ek_bus_wait_ms(timeout_ms));
}

static esp_err_t close_channel(i2s_chan_handle_t *ch, bool *running)
{
    if (!*ch) return ESP_OK;
    if (*running) {
        esp_err_t err = i2s_channel_disable(*ch);
        if (err != ESP_OK) return err;
        *running = false;
    }
    esp_err_t err = i2s_del_channel(*ch);
    if (err == ESP_OK) *ch = NULL;
    return err;
}

esp_err_t ek_i2s_close(ek_i2s_t *audio)
{
    if (!audio) return ESP_ERR_INVALID_ARG;
    esp_err_t rx_err = close_channel(&audio->rx, &audio->rx_running);
    esp_err_t tx_err = close_channel(&audio->tx, &audio->tx_running);
    if (!audio->tx && !audio->rx) *audio = (ek_i2s_t){0};
    return rx_err != ESP_OK ? rx_err : tx_err;
}
