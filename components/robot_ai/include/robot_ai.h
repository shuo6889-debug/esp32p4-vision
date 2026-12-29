/**
 * @file robot_ai.h
 * @brief 手机或电脑无需常驻。设备通过 HTTPS 完成语音转写、看图问答和语音合成。
 *
 * 使用顺序
 * 1. 启用 PSRAM、HTTPS 和根证书包。联网并校时后，在单个普通任务中串行调用。
 * 2. 麦克风录制 16 kHz 单声道有符号 16 位 PCM，调用 robot_ai_transcribe。
 * 3. 将问题和本轮 JPEG 交给 robot_ai_chat；纯文字提问传 NULL、0。
 * 4. 用 robot_ai_speak 取得 16 kHz 单声道 PCM。只播放成功返回的有效样本数。
 * 5. 更换用户、账号或服务地址前调用 robot_ai_clear 清空最近两轮文字上下文。
 *
 * 这些函数会上传传入的内容。请先告知使用者并取得同意，注明声音为 AI 合成。
 * 不记录密钥、请求体、响应正文或对话。网络请求不自动重试，防止重复计费。
 * 所有配置、输入和输出均由调用方持有，调用期间必须有效且相互独立。
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// 仅对话使用下面的协议。语音识别和合成各自使用独立的兼容接口与令牌。
typedef enum {
    ROBOT_API_CHAT = 0,    // /chat/completions，Bearer
    ROBOT_API_RESPONSES,   // /responses，Bearer，禁止服务端保存本次响应
    ROBOT_API_GEMINI,      // /models/{模型}:generateContent，x-goog-api-key
    ROBOT_API_CLAUDE,      // /messages，x-api-key
    ROBOT_API_COUNT
} robot_api_t;

typedef struct {
    const char *base_url;   /**< 可信服务的 HTTPS 根路径，如 https://api.siliconflow.cn/v1，无尾斜杠。 */
    const char *api_key;    /**< 只传令牌，不带 Bearer 前缀。不要把真实密钥写进源码或日志。 */
    const char *stt_model;  /**< 支持 /audio/transcriptions 的模型 ID。 */
    const char *chat_model; /**< 当前协议的模型或接入点 ID。Gemini 只写模型名，不含 models/。 */
    const char *tts_model;  /**< 支持 /audio/speech、24 kHz PCM 输出的语音合成模型 ID。 */
    const char *voice;      /**< 必须与 tts_model 匹配。硅基流动预置音色形如 模型ID:alex。 */
    robot_api_t protocol;   /**< 对话的协议。用指定初始化器，省略时沿用 Chat Completions。 */
    bool text_only;         /**< 纯文本模型设 true，会在发起请求前拒绝传图。 */
    bool no_history;        /**< true 不发送历史，也不保存本次问答。用于连通性测试。 */
} robot_ai_config_t;

/** @brief 将 PCM 封装成 WAV 并上传。samples 为单声道样本数，capacity 为 UTF-8 缓冲区字节数，含 NUL。 */
esp_err_t robot_ai_transcribe(const robot_ai_config_t *cfg, const int16_t *pcm, size_t samples,
                              char *text, size_t capacity);

/**
 * @brief 问答。可选 JPEG 最大 3 MiB，question 最长 2048 字节，capacity 含结尾 NUL。
 * 仅在获得完整回答后更新历史。保留最近两轮文字，不保留图像或录音。
 * 容量不足返回 ESP_ERR_INVALID_SIZE，服务端截断、空内容或异常响应返回 ESP_ERR_INVALID_RESPONSE。
 */
esp_err_t robot_ai_chat(const robot_ai_config_t *cfg, const char *question, const uint8_t *jpeg,
                       size_t jpeg_len, char *reply, size_t capacity);

/** @brief 清空组件中的对话历史，不影响服务端或调用方自己保存的内容。 */
void robot_ai_clear(void);

/** 只发送固定测试文字，不读取会话、相机或麦克风。会产生一次真实的对话请求。 */
esp_err_t robot_ai_test(const robot_ai_config_t *cfg);

/**
 * @brief 请求 24 kHz 原始 PCM，经低通滤波重采样为 16 kHz 单声道 S16LE。
 * capacity_samples 和 written_samples 的单位均为样本；例如 15 秒需要 240000 个样本。
 * 失败时 *written_samples 为 0，不得播放输出缓冲区中的旧内容。
 */
esp_err_t robot_ai_speak(const robot_ai_config_t *cfg, const char *text, int16_t *pcm,
                        size_t capacity_samples, size_t *written_samples);

/** @brief 最近一次请求的 HTTP 状态码。参数错误或尚未收到响应头时返回 0。 */
int robot_ai_last_status(void);

#ifdef __cplusplus
}
#endif
