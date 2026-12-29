/**
 * @file robot_audio.h
 * @brief 微雪 ESP32-P4-Module-DEV-KIT A 套餐的 ES8311 录音和扬声器播放。
 *
 * 统一使用 16 kHz、有符号 16 位单声道 PCM，不包含 WAV 文件头。
 * 函数中的长度都按采样点计数，录制 1 秒需 16000 个 int16_t，合计 32000 字节。
 * 准备长录音缓冲区时推荐从 PSRAM 分配。调用期间缓冲区归本模块独占。
 * 同时只允许一个操作，重入返回 ESP_ERR_INVALID_STATE。请在普通工作任务中调用，
 * 不在摄像头回调、中断或界面刷新任务中执行阻塞录放。
 *
 * 已有共享 I²C 总线时，在初始化摄像头前后均可调用 robot_audio_init(bus)。
 * 确保设备增删时没有其他任务正在操作总线。喇叭接板上扬声器接口。
 *
 * @code
 * #include "robot_audio.h"
 *
 * esp_err_t voice_test(i2c_master_bus_handle_t bus)
 * {
 *     static int16_t pcm[ROBOT_AUDIO_SAMPLE_RATE_HZ];  // 1 秒测试，避免放在线程栈上
 *     size_t used = 0;
 *     esp_err_t err = robot_audio_init(bus);
 *     if (err != ESP_OK) return err;
 *     err = robot_audio_set_volume(65);
 *     if (err == ESP_OK) err = robot_audio_record(pcm, ROBOT_AUDIO_SAMPLE_RATE_HZ, &used, NULL);
 *     if (err == ESP_OK && used) err = robot_audio_play(pcm, used);
 *     esp_err_t cleanup = robot_audio_deinit();
 *     return err == ESP_OK ? cleanup : err;
 * }
 * @endcode
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ROBOT_AUDIO_SAMPLE_RATE_HZ 16000

/** 借用 GPIO7/8 的 I²C 主总线。成功后保持静音和功放关闭，重复初始化返回 ESP_ERR_INVALID_STATE。 */
esp_err_t robot_audio_init(i2c_master_bus_handle_t bus);

/**
 * 采集板载麦克风。容量必须大于 0，*written_samples 返回本次有效点数。
 * stop 为 NULL 时录到缓冲区满。否则在开始前及每约 30 ms 调用一次，返回 true 即成功停止。
 * 回调应快速返回，不得重入音频接口。出现读取错误时仍返回已收到的完整采样点数。
 */
esp_err_t robot_audio_record(int16_t *pcm, size_t capacity_samples,
                             size_t *written_samples, bool (*stop)(void));

/** 阻塞播放 samples 个单声道采样。播放完毕或中途失败都会关闭功放。采样数为 0 时直接成功。 */
esp_err_t robot_audio_play(const int16_t *pcm, size_t samples);

/** 初始化后、播放前设置音量，范围 0～100，默认 70。0 关闭声音，播放调用直接返回。 */
esp_err_t robot_audio_set_volume(int percent);

/** 调整模拟麦克风增益。接受 0、6、12、18、24、30、36、42 dB，默认 24 dB。失真时请降低增益。 */
esp_err_t robot_audio_set_mic_gain(int db);

/** 停用编解码器并释放 I²S 和 ES8311 设备，保留共享 I²C 总线。允许重复调用。 */
esp_err_t robot_audio_deinit(void);

#ifdef __cplusplus
}
#endif
