#pragma once
#include "ai_internal.h"
#include "cJSON.h"

// 仅处理协议差异。网络、密钥、图片来源和历史管理都在调用方。
const char *ai_chat_path(const robot_ai_config_t *cfg, char *buf, size_t limit);
cJSON *ai_request_begin(cJSON *root, const robot_ai_config_t *cfg, const char *system);
bool ai_request_turn(cJSON *messages, robot_api_t api, bool assistant,
                     const char *text, const char *image_url);
// cfg == NULL 表示处理 /audio/transcriptions 的响应。
esp_err_t ai_decode_response(char *data, size_t size, const robot_ai_config_t *cfg,
                             char *out, size_t capacity);
