#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// 配置格式与 configure.py 中的 pack_settings 一致。所有字段按字节排列，无指针及平台相关枚举。
// 增删存储字段要同时升级版本和迁移函数。宏长度包含串尾的 0。
enum { SVC_CHAT, SVC_STT, SVC_TTS, SVC_COUNT };
enum { PREF_VERSION=2, PREF_URL=257, PREF_ID=161, PREF_KEY=1025, PREF_PROTOCOLS=4 };
typedef struct {
    char url[PREF_URL], model[PREF_ID], key[PREF_KEY];
} endpoint_t;
typedef struct {
    uint8_t version, wifi, open, cloud, protocol, vision, tts, context;
    uint8_t volume, gain, light, mirror;
    char ssid[33], password[64];
    endpoint_t service[SVC_COUNT];
    char voice[PREF_ID];
} preferences_t;
_Static_assert(sizeof(preferences_t)==4599,"prefs schema mismatch");

typedef struct {
    int service;
    const char *name, *url, *model;
    unsigned protocol, vision;
    const char *voice;
} preset_t;

extern const char *const prefs_protocols[PREF_PROTOCOLS];
const preset_t *prefs_preset(int service, int index);
int prefs_preset_count(int service);
const char *prefs_name(const preferences_t *p, int service);
void prefs_use(preferences_t *p, const preset_t *opt);
void prefs_defaults(preferences_t *p);
// 仅当根地址完全相同，语音服务才能借用现有令牌。没有密钥时返回空串。
const char *prefs_key(const preferences_t *p, int service);
int prefs_key_source(const preferences_t *p, int service);
bool prefs_ready(const preferences_t *p, int service);
const char *prefs_validate(const preferences_t *p);  // 成功返回 NULL，失败返回可直接显示的中文提示
bool prefs_url_ok(const char *url);
bool prefs_ascii(const char *text);
void prefs_wipe(void *buf, size_t n);
