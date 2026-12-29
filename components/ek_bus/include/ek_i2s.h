#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "driver/i2s_std.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ek_i2s.h
 * @brief I²S 标准 Philips 主机，左右双声道，支持单独录音、单独播放和全双工。
 *
 * 状态对象先清零，打开后禁止复制。仅在任务中调用，每个方向由一个任务处理，
 * 关闭前先停止读写。数据按左右声道交错存放，每帧两个采样值。16 位用 int16_t
 * 数组，32 位用 int32_t 数组。24 位麦克风常用 32 位时隙，按器件手册提取有效位。
 * 超时以毫秒为单位，作用于驱动的每次 DMA 等待，正值至少等一个 tick，
 * 0 表示轮询。发生 ESP_ERR_TIMEOUT 时仍须检查已处理的字节数。
 *
 * 示例接收外部数字麦克风的 128 帧数据，BCLK=4、WS=5，S3 的 DIN=6，P4 的 DIN=2。
 * 按板子原理图核对引脚，根据麦克风的 L/R 选择脚读取对应声道。
 * 微雪 ESP32-P4-Module-DEV-KIT 板载 ES8311 使用 MCLK=13、BCLK=12、WS=10、
 * DIN=11、DOUT=9。若改用板载麦克风，还需通过 I²C 配置 ES8311 的采样率、
 * 位宽、增益及 ADC 通路。本示例只操作外接数字麦克风，未初始化板载编解码器。
 * @code
 * #include "ek_i2s.h"
 * #include "esp_log.h"
 * #include "sdkconfig.h"
 *
 * void demo_i2s(void)
 * {
 *     ek_i2s_t audio = {0};
 *     const ek_i2s_config_t cfg = {
 *         .port = I2S_NUM_AUTO, .rate_hz = 16000, .bits = 32,
 *         .bclk = 4, .ws = 5, .dout = -1, .mclk = -1,
 * #if CONFIG_IDF_TARGET_ESP32P4
 *         .din = 2,
 * #else
 *         .din = 6,
 * #endif
 *     };
 *     int32_t samples[128][2];
 *     size_t bytes = 0;
 *     esp_err_t err = ek_i2s_open(&audio, &cfg);
 *     if (err == ESP_OK) err = ek_i2s_read(&audio, samples, sizeof(samples), &bytes, 200);
 *     if (err == ESP_OK && bytes >= sizeof(samples[0])) {
 *         ESP_LOGI("i2s", "frames=%u, first L=%ld R=%ld",
 *                  (unsigned)(bytes / sizeof(samples[0])),
 *                  (long)samples[0][0], (long)samples[0][1]);
 *     } else {
 *         ESP_LOGW("i2s", "%s, bytes=%u", esp_err_to_name(err), (unsigned)bytes);
 *     }
 *     ESP_ERROR_CHECK_WITHOUT_ABORT(ek_i2s_close(&audio));
 * }
 * @endcode
 */

/** 所有可选引脚不用时必须显式填 -1，GPIO0 是实际引脚。 */
typedef struct {
    int port;          /**< I2S_NUM_AUTO 自动分配，或指定 I2S_NUM_0 等端口。 */
    uint32_t rate_hz;  /**< 采样频率，封装支持 8000~192000 Hz，实际频率受时钟源约束。 */
    int bits;          /**< 每个声道 16 位或 32 位。 */
    int bclk;          /**< 位时钟输出。 */
    int ws;            /**< 字选择时钟输出，频率等于采样率。 */
    int din;           /**< 数据输入，-1 禁用录音。 */
    int dout;          /**< 数据输出，-1 禁用播放。 */
    int mclk;          /**< 主时钟输出，默认 256 倍采样率，外设不需要时传 -1。 */
} ek_i2s_config_t;

/** 由组件维护的通道和格式状态。 */
typedef struct {
    i2s_chan_handle_t tx, rx;
    bool tx_running, rx_running;
    size_t frame_bytes;
} ek_i2s_t;

/** 分配并启动通道，至少配置一个数据方向。全双工时收发共用 BCLK 和 WS。 */
esp_err_t ek_i2s_open(ek_i2s_t *audio, const ek_i2s_config_t *cfg);

/** 录音。目标容量 len 为整帧的字节数，*got 返回实际读取字节数。 */
esp_err_t ek_i2s_read(const ek_i2s_t *audio, void *buf, size_t len, size_t *got, int timeout_ms);

/** 播放。只播放时设 din=-1、dout 为数据输出脚。len 必须是整帧的字节数。
 *  *sent 为已写入 DMA 缓冲的字节数，最后一帧可能尚未发出。持续播放请循环调用，
 *  超时只重试剩余部分。播放结束时可继续写入至少一整环静音样本再关闭，
 *  默认环大小为 6 × 240 帧。 */
esp_err_t ek_i2s_write(const ek_i2s_t *audio, const void *buf, size_t len, size_t *sent, int timeout_ms);

/** 立即停止并释放收发通道，可重复调用。仍在 DMA 队列中的播放数据将被丢弃。 */
esp_err_t ek_i2s_close(ek_i2s_t *audio);

#ifdef __cplusplus
}
#endif
