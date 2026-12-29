#pragma once
#include "robot_ai.h"
#include <stdbool.h>
#include "esp_heap_caps.h"

// 大块音频、图片和响应仅放在 PSRAM，分配失败时不挤占网络栈需要的内部 RAM。
static inline void *ai_alloc(size_t bytes)
{
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

typedef struct {
    const void *data;
    size_t size;
} ai_part_t;

bool ai_valid_id(const char *s);
bool ai_siliconflow(const robot_ai_config_t *cfg);

// body 分段写出，避免为 WAV 再复制一次录音。reply 最多写入 limit 个字节，不补 NUL。
esp_err_t ai_post(const robot_ai_config_t *cfg, const char *path, const char *content_type,
                  const ai_part_t *body, size_t parts, bool audio,
                  void *reply, size_t limit, size_t *received, int *status);

esp_err_t ai_upload_wav(const robot_ai_config_t *cfg, const int16_t *pcm, size_t samples,
                        void *reply, size_t limit, size_t *received, int *status);
esp_err_t ai_downsample(const uint8_t *raw, size_t bytes, int16_t *out, size_t capacity,
                        size_t *written);
