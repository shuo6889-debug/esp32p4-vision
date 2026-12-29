#include "robot_audio.h"

#include <stdatomic.h>
#include <string.h>
#include "sdkconfig.h"
#include "driver/gpio.h"
#include "ek_i2c.h"
#include "ek_i2s.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if !CONFIG_CODEC_ES8311_SUPPORT || CONFIG_CODEC_I2C_BACKWARD_COMPATIBLE
#error "Enable CONFIG_CODEC_ES8311_SUPPORT and disable CONFIG_CODEC_I2C_BACKWARD_COMPATIBLE"
#endif

// 微雪 ESP32-P4-Module-DEV-KIT，I²S 方向以 P4 为基准。
// https://docs.waveshare.net/ESP32-P4-Module-DEV-KIT/
enum {
    PIN_PA = GPIO_NUM_53,     // 高电平开启功放，独立于编解码器管理
    FRAME_COUNT = ROBOT_AUDIO_SAMPLE_RATE_HZ * 30 / 1000,
    VOLUME_DEFAULT = 70,
    MIC_GAIN_DB_DEFAULT = 24,
};

static const char *TAG = "robot_audio";
static const ek_i2s_config_t i2s_cfg = {
    .port = I2S_NUM_AUTO,
    .rate_hz = ROBOT_AUDIO_SAMPLE_RATE_HZ,
    .bits = 16,
    .dout = GPIO_NUM_9, .ws = GPIO_NUM_10, .din = GPIO_NUM_11,
    .bclk = GPIO_NUM_12, .mclk = GPIO_NUM_13,
};

static struct {
    ek_i2s_t i2s;
    const audio_codec_ctrl_if_t *ctrl;
    const audio_codec_if_t *codec;
    size_t ring_frames;
    int volume;
    bool pa_configured;
    bool enabled;
    bool ready;
} audio;

// 单个静态中转缓冲区避免占用任务栈。录放互斥，不把扬声器信号送回录音流。
static int16_t stereo[FRAME_COUNT][2];
static atomic_flag busy = ATOMIC_FLAG_INIT;

static bool try_lock(void)
{
    return !atomic_flag_test_and_set_explicit(&busy, memory_order_acquire);
}

static esp_err_t finish(esp_err_t err)
{
    atomic_flag_clear_explicit(&busy, memory_order_release);
    return err;
}

// 关闭时无论前一步是否成功都继续清理，向调用者返回最早的错误。
static void save_error(esp_err_t *result, esp_err_t err)
{
    if (*result == ESP_OK) *result = err;
}

static esp_err_t set_rx(bool enable)
{
    if (audio.i2s.rx_running == enable) return ESP_OK;
    // ek_i2s 先配置 TX 主时钟再配置 RX 从通道。保留 TX 的 MCLK/BCLK，
    // 仅在录音期间启动 RX，IDF 6.1 在 enable 时会清空旧接收队列。
    esp_err_t err = enable ? i2s_channel_enable(audio.i2s.rx) : i2s_channel_disable(audio.i2s.rx);
    if (err == ESP_OK) audio.i2s.rx_running = enable;
    return err;
}

static esp_err_t release_audio(void)
{
    esp_err_t result = ESP_OK;
    audio.ready = false;
    if (audio.pa_configured) {
        save_error(&result, gpio_set_level(PIN_PA, 0));
        // gpio_reset_pin 默认上拉。这里先下拉再关闭输出，避免释放时误开功放。
        save_error(&result, gpio_set_pull_mode(PIN_PA, GPIO_PULLDOWN_ONLY));
        save_error(&result, gpio_set_direction(PIN_PA, GPIO_MODE_DISABLE));
        audio.pa_configured = false;
    }
    if (audio.codec) {
        if (audio.enabled) save_error(&result, audio.codec->enable(audio.codec, false));
        audio.enabled = false;
        save_error(&result, audio_codec_delete_codec_if(audio.codec));
        audio.codec = NULL;
    }
    if (audio.ctrl) {
        save_error(&result, audio_codec_delete_ctrl_if(audio.ctrl));
        audio.ctrl = NULL;
    }
    save_error(&result, ek_i2s_close(&audio.i2s));
    memset(stereo, 0, sizeof(stereo));
    return result;
}

static esp_err_t set_volume(int percent)
{
    // 使用底层音量接口的 dB 单位，保留约 4 dB 的余量。0 档同时禁止开启功放。
    const float db = percent == 0 ? -96.0f : -4.0f - (100 - percent) * 0.5f;
    esp_err_t err = audio.codec->set_vol(audio.codec, db);
    if (err == ESP_OK) audio.volume = percent;
    return err;
}

static esp_err_t configure_audio(i2c_master_bus_handle_t bus)
{
    esp_err_t err = gpio_set_level(PIN_PA, 0);
    if (err != ESP_OK) return err;
    err = gpio_set_direction(PIN_PA, GPIO_MODE_OUTPUT);
    if (err != ESP_OK) return err;
    audio.pa_configured = true;

    err = ek_i2s_open(&audio.i2s, &i2s_cfg);
    if (err != ESP_OK) return err;
    err = set_rx(false);
    if (err != ESP_OK) return err;
    i2s_chan_info_t info = {0};
    err = i2s_channel_get_info(audio.i2s.tx, &info);
    if (err != ESP_OK) return err;
    audio.ring_frames = info.total_dma_buf_size / sizeof(stereo[0]);
    if (!audio.ring_frames) return ESP_ERR_INVALID_SIZE;

    // ek_i2c 接收 7 位地址 0x18，esp_codec_dev 1.6.2 要求传含读写位的 0x30。
    err = ek_i2c_probe(bus, ES8311_CODEC_DEFAULT_ADDR >> 1, 100);
    if (err != ESP_OK) return err;
    audio_codec_i2c_cfg_t ctrl_cfg = {
        .bus_handle = bus, .addr = ES8311_CODEC_DEFAULT_ADDR, .clock_speed_hz = 100000,
    };
    audio.ctrl = audio_codec_new_i2c_ctrl(&ctrl_cfg);
    if (!audio.ctrl) return ESP_FAIL;

    // 先确认芯片身份，再写初始化寄存器，避免误配共享总线上的其他器件。
    uint8_t hi = 0, lo = 0;
    err = audio.ctrl->read_reg(audio.ctrl, 0xfd, 1, &hi, 1);
    if (err == ESP_OK) err = audio.ctrl->read_reg(audio.ctrl, 0xfe, 1, &lo, 1);
    if (err != ESP_OK) return err;
    if (hi != 0x83 || lo != 0x11) {
        ESP_LOGE(TAG, "Unexpected ES8311 ID 0x%02x%02x", hi, lo);
        return ESP_ERR_INVALID_RESPONSE;
    }

    // 只使用 esp_codec_dev 的控制接口，I²S 传输交给 ek_i2s，避免重复申请控制器。
    es8311_codec_cfg_t cfg = {
        .ctrl_if = audio.ctrl, .codec_mode = ESP_CODEC_DEV_WORK_MODE_BOTH,
        .pa_pin = -1, .master_mode = false, .digital_mic = false,
        .use_mclk = true, .mclk_div = 256, .no_dac_ref = true,
    };
    audio.codec = es8311_codec_new(&cfg);
    if (!audio.codec) return ESP_FAIL;
    esp_codec_dev_sample_info_t format = {
        .bits_per_sample = 16, .channel = 2,
        .sample_rate = ROBOT_AUDIO_SAMPLE_RATE_HZ, .mclk_multiple = 256,
    };
    err = audio.codec->set_fs(audio.codec, &format);
    if (err == ESP_OK) err = audio.codec->enable(audio.codec, true);
    if (err != ESP_OK) return err;
    audio.enabled = true;
    err = audio.codec->mute(audio.codec, true);
    if (err == ESP_OK) err = audio.codec->set_mic_gain(audio.codec, MIC_GAIN_DB_DEFAULT);
    if (err == ESP_OK) err = set_volume(VOLUME_DEFAULT);
    return err;
}

esp_err_t robot_audio_init(i2c_master_bus_handle_t bus)
{
    if (!bus) return ESP_ERR_INVALID_ARG;
    if (!try_lock()) return ESP_ERR_INVALID_STATE;
    if (audio.ready || audio.i2s.rx || audio.i2s.tx) return finish(ESP_ERR_INVALID_STATE);
    esp_err_t err = configure_audio(bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ES8311 init failed (0x%x)", err);
        release_audio();
    } else {
        audio.ready = true;
        ESP_LOGI(TAG, "ES8311 ready, mono PCM 16000 Hz, 16 bit, PA off");
    }
    return finish(err);
}

esp_err_t robot_audio_set_volume(int percent)
{
    if (percent < 0 || percent > 100) return ESP_ERR_INVALID_ARG;
    if (!try_lock()) return ESP_ERR_INVALID_STATE;
    return finish(audio.ready ? set_volume(percent) : ESP_ERR_INVALID_STATE);
}

esp_err_t robot_audio_set_mic_gain(int db)
{
    if (db < 0 || db > 42 || db % 6 != 0) return ESP_ERR_INVALID_ARG;
    if (!try_lock()) return ESP_ERR_INVALID_STATE;
    return finish(audio.ready ? audio.codec->set_mic_gain(audio.codec, db) : ESP_ERR_INVALID_STATE);
}

esp_err_t robot_audio_record(int16_t *pcm, size_t capacity_samples,
                             size_t *written_samples, bool (*stop)(void))
{
    if (!written_samples) return ESP_ERR_INVALID_ARG;
    *written_samples = 0;
    if (!pcm || !capacity_samples || capacity_samples > SIZE_MAX / sizeof(*pcm)) return ESP_ERR_INVALID_ARG;
    if (!try_lock()) return ESP_ERR_INVALID_STATE;
    if (!audio.ready) return finish(ESP_ERR_INVALID_STATE);

    esp_err_t err = gpio_set_level(PIN_PA, 0);
    if (err == ESP_OK) err = set_rx(false);  // 若上次停止异常，先强制丢弃旧状态
    if (err == ESP_OK) err = set_rx(true);
    while (err == ESP_OK && *written_samples < capacity_samples) {
        if (stop && stop()) break;
        size_t n = capacity_samples - *written_samples;
        if (n > FRAME_COUNT) n = FRAME_COUNT;
        size_t got = 0;
        err = ek_i2s_read(&audio.i2s, stereo, n * sizeof(stereo[0]), &got, 40);
        // SDPOUT 左声道为板载模拟麦克风，右声道未用。超时仍保留完整采样点。
        size_t frames = got / sizeof(stereo[0]);
        for (size_t i = 0; i < frames; ++i) pcm[*written_samples + i] = stereo[i][0];
        *written_samples += frames;
        if (err == ESP_OK && frames != n) err = ESP_ERR_INVALID_SIZE;
    }
    save_error(&err, set_rx(false));
    memset(stereo, 0, sizeof(stereo));
    return finish(err);
}

static esp_err_t write_frames(size_t frames)
{
    size_t sent = 0;
    size_t bytes = frames * sizeof(stereo[0]);
    esp_err_t err = ek_i2s_write(&audio.i2s, stereo, bytes, &sent, 100);
    if (err == ESP_OK && sent != bytes) return ESP_ERR_INVALID_SIZE;
    return err;
}

static esp_err_t write_silence(void)
{
    // 写入一整圈 DMA 缓冲和一个额外分块。开播前清掉残留数据，结束时等尾音送完。
    memset(stereo, 0, sizeof(stereo));
    size_t remaining = audio.ring_frames + FRAME_COUNT;
    while (remaining) {
        size_t n = remaining > FRAME_COUNT ? FRAME_COUNT : remaining;
        esp_err_t err = write_frames(n);
        if (err != ESP_OK) return err;
        remaining -= n;
    }
    return ESP_OK;
}

esp_err_t robot_audio_play(const int16_t *pcm, size_t samples)
{
    if ((!pcm && samples) || samples > SIZE_MAX / sizeof(*pcm)) return ESP_ERR_INVALID_ARG;
    if (!try_lock()) return ESP_ERR_INVALID_STATE;
    if (!audio.ready) return finish(ESP_ERR_INVALID_STATE);
    if (!samples || !audio.volume) return finish(ESP_OK);
    esp_err_t err = write_silence();
    if (err == ESP_OK) err = audio.codec->mute(audio.codec, false);
    if (err == ESP_OK) err = gpio_set_level(PIN_PA, 1);
    size_t offset = 0;
    while (err == ESP_OK && offset < samples) {
        size_t n = samples - offset;
        if (n > FRAME_COUNT) n = FRAME_COUNT;
        for (size_t i = 0; i < n; ++i) {
            stereo[i][0] = stereo[i][1] = pcm[offset + i];
        }
        err = write_frames(n);
        offset += n;
    }
    if (err == ESP_OK) err = write_silence();
    save_error(&err, gpio_set_level(PIN_PA, 0));
    save_error(&err, audio.codec->mute(audio.codec, true));
    return finish(err);
}

esp_err_t robot_audio_deinit(void)
{
    if (!try_lock()) return ESP_ERR_INVALID_STATE;
    return finish(release_audio());
}
