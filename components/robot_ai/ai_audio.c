#include "ai_internal.h"
#include <stdio.h>
#include <string.h>
#include "esp_random.h"

// WAV 使用小端字节序。P4 的单声道 int16_t 数组可以直接作为 data 块写出。
static void le32(uint8_t *dst, uint32_t value)
{
    for (unsigned i = 0; i != 4; ++i) dst[i] = (uint8_t)(value >> (8 * i));
}

esp_err_t ai_upload_wav(const robot_ai_config_t *cfg, const int16_t *pcm, size_t samples,
                        void *reply, size_t limit, size_t *received, int *status)
{
    // 兼容两家服务的文件大小限制，并确保后续乘法与 RIFF 长度不会溢出。
    if (samples > (25000000u - 44u) / 2u) return ESP_ERR_INVALID_SIZE;
    const uint32_t bytes = (uint32_t)samples * 2;
    uint8_t wav[44] = {
        'R','I','F','F', 0,0,0,0, 'W','A','V','E', 'f','m','t',' ',
        16,0,0,0, 1,0, 1,0, 0,0,0,0, 0,0,0,0, 2,0, 16,0, 'd','a','t','a', 0,0,0,0
    };
    le32(wav + 4, bytes + 36);
    le32(wav + 24, 16000);
    le32(wav + 28, 32000);
    le32(wav + 40, bytes);

    char boundary[48], mime[96], header[512], tail[64];
    snprintf(boundary, sizeof(boundary), "----Robot%08lx%08lx%08lx",
             (unsigned long)esp_random(), (unsigned long)esp_random(), (unsigned long)esp_random());
    snprintf(mime, sizeof(mime), "multipart/form-data; boundary=%s", boundary);
    int n = snprintf(header, sizeof(header),
                     "--%s\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\n%s\r\n"
                     "--%s\r\nContent-Disposition: form-data; name=\"file\"; filename=\"mic.wav\"\r\n"
                     "Content-Type: audio/wav\r\n\r\n", boundary, cfg->stt_model, boundary);
    if (n <= 0 || (size_t)n >= sizeof(header)) return ESP_ERR_INVALID_SIZE;
    snprintf(tail, sizeof(tail), "\r\n--%s--\r\n", boundary);
    const ai_part_t parts[] = {
        {header, (size_t)n}, {wav, sizeof(wav)}, {pcm, bytes}, {tail, strlen(tail)}
    };
    return ai_post(cfg, "/audio/transcriptions", mime, parts, 4, false,
                   reply, limit, received, status);
}

// 24 kHz -> 16 kHz，每个输出时刻向前移动 1.5 个输入样本。
// 两组 32 抽头 Blackman 窗低通系数对应整数和半样本相位，截止频率 6850 Hz。
// 各组 Q15 系数之和为 32768，绝对值之和小于 65536，int32_t 累加不会溢出。
static const int16_t fir[2][32] = {
    {2,0,-27,26,81,-142,-121,434,-9,-938,616,1568,-2366,-2107,10014,18706,
     10014,-2107,-2366,1568,616,-938,-9,434,-121,-142,81,26,-27,0,2,0},
    {0,4,-14,-17,77,-3,-222,161,420,-632,-492,1634,-16,-3679,2928,16235,
     16235,2928,-3679,-16,1634,-492,-632,420,161,-222,-3,77,-17,-14,4,0}
};

esp_err_t ai_downsample(const uint8_t *raw, size_t bytes, int16_t *out, size_t capacity,
                        size_t *written)
{
    if (!bytes || (bytes & 1)) return ESP_ERR_INVALID_RESPONSE;
    // 拒绝常见的带容器头或压缩格式，避免将其当作 PCM 送入扬声器。
    if ((bytes >= 12 && !memcmp(raw, "RIFF", 4) && !memcmp(raw + 8, "WAVE", 4)) ||
        (bytes >= 4 && (!memcmp(raw, "OggS", 4) || !memcmp(raw, "fLaC", 4) ||
                        !memcmp(raw, "ID3", 3)))) return ESP_ERR_INVALID_RESPONSE;
    const size_t count = bytes / 2;
    const size_t output_count = (bytes + 2) / 3;
    if (output_count > capacity) return ESP_ERR_INVALID_SIZE;
    for (size_t i = 0; i < output_count; ++i) {
        int first = (int)(i * 3 / 2) - 15;
        int32_t sum = 0;
        for (int tap = 0; tap < 32; ++tap) {
            int k = first + tap;
            // 首尾复制边缘样本，无需扩充缓冲区。
            size_t pos = k < 0 ? 0 : ((size_t)k >= count ? count - 1 : (size_t)k);
            int16_t value = (int16_t)(raw[2 * pos] | ((uint16_t)raw[2 * pos + 1] << 8));
            sum += (int32_t)value * fir[i & 1U][tap];
        }
        int32_t x = (sum + (sum >= 0 ? 16384 : -16384)) / 32768;
        out[i] = (int16_t)(x > INT16_MAX ? INT16_MAX : x < INT16_MIN ? INT16_MIN : x);
    }
    *written = output_count;
    return ESP_OK;
}
