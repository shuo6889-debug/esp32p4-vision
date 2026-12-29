#include "settings.h"
#include <string.h>
#include "esp_heap_caps.h"
#include "nvs_flash.h"
#include "nvs.h"

#define PART "settings"
#define NAMESPACE "robot"
#define BLOB "cfg_v2"
_Static_assert((int)ROBOT_API_COUNT==(int)PREF_PROTOCOLS,"AI protocols need matching UI");
static const char *const old_keys[]={"ssid","password","base_url","api_key",
                                     "stt_model","chat_model","tts_model","voice"};

robot_ai_config_t settings_ai(const preferences_t *p, int service)
{
    if(!p || (unsigned)service>=SVC_COUNT) return (robot_ai_config_t){0};
    return (robot_ai_config_t){
        .base_url=p->service[service].url, .api_key=prefs_key(p,service),
        .chat_model=p->service[SVC_CHAT].model, .stt_model=p->service[SVC_STT].model,
        .tts_model=p->service[SVC_TTS].model, .voice=p->voice,
        .protocol=service==SVC_CHAT ? (robot_api_t)p->protocol : ROBOT_API_CHAT,
        .text_only=!p->vision, .no_history=!p->context
    };
}

static esp_err_t read_legacy(nvs_handle_t ns, preferences_t *p)
{
    // 兼容旧版 configure.py 写入的八个字符串。原有模型及密钥不被擅自替换。
    endpoint_t *chat=&p->service[SVC_CHAT];
    char *fields[]={p->ssid,p->password,chat->url,chat->key,p->service[SVC_STT].model,
                    chat->model,p->service[SVC_TTS].model,p->voice};
    const size_t sizes[]={sizeof(p->ssid),sizeof(p->password),PREF_URL,PREF_KEY,
                          PREF_ID,PREF_ID,PREF_ID,PREF_ID};
    for(unsigned i=0;i<sizeof(fields)/sizeof(fields[0]);++i) {
        size_t len=sizes[i];
        memset(fields[i],0,len);
        esp_err_t e=nvs_get_str(ns,old_keys[i],fields[i],&len);
        if(e!=ESP_OK) return e;
    }
    memcpy(p->service[SVC_STT].url,chat->url,PREF_URL);
    memcpy(p->service[SVC_TTS].url,chat->url,PREF_URL);
    p->cloud=p->wifi=1;
    p->open=!p->password[0];
    return ESP_OK;
}

esp_err_t settings_load(preferences_t *out)
{
    if(!out) return ESP_ERR_INVALID_ARG;
    prefs_defaults(out);
    esp_err_t e=nvs_flash_init_partition(PART);
    if(e!=ESP_OK) return e;
    nvs_handle_t ns;
    e=nvs_open_from_partition(PART,NAMESPACE,NVS_READONLY,&ns);
    if(e!=ESP_OK) return e;
    size_t size=sizeof(*out);
    e=nvs_get_blob(ns,BLOB,out,&size);
    if(e==ESP_ERR_NVS_NOT_FOUND) e=read_legacy(ns,out);
    else if(e==ESP_OK && size!=sizeof(*out)) e=ESP_ERR_INVALID_SIZE;
    nvs_close(ns);
    if(e==ESP_OK && prefs_validate(out)) e=ESP_ERR_INVALID_ARG;
    if(e!=ESP_OK) prefs_defaults(out);
    return e;
}

esp_err_t settings_save(const preferences_t *p)
{
    if(prefs_validate(p)) return ESP_ERR_INVALID_ARG;
    preferences_t *tmp=heap_caps_malloc(sizeof(*tmp),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!tmp) return ESP_ERR_NO_MEM;
    nvs_handle_t ns;
    esp_err_t e=nvs_open_from_partition(PART,NAMESPACE,NVS_READWRITE,&ns);
    if(e==ESP_OK) {
        e=nvs_set_blob(ns,BLOB,p,sizeof(*p));
        if(e==ESP_OK) e=nvs_commit(ns);
        size_t size=sizeof(*tmp);
        if(e==ESP_OK) e=nvs_get_blob(ns,BLOB,tmp,&size);
        if(e==ESP_OK && (size!=sizeof(*p) || memcmp(tmp,p,size))) e=ESP_ERR_INVALID_RESPONSE;
        // 只有新记录已提交并核对后，才移除本应用旧格式字段，不动其他命名空间。
        if(e==ESP_OK) {
            bool changed=false;
            for(unsigned i=0;i<sizeof(old_keys)/sizeof(old_keys[0]);i++)
                if(nvs_erase_key(ns,old_keys[i])==ESP_OK) changed=true;
            if(changed) e=nvs_commit(ns);
        }
        nvs_close(ns);
    }
    prefs_wipe(tmp,sizeof(*tmp));
    heap_caps_free(tmp);
    return e;
}
