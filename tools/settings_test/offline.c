// 用内存模拟 NVS 接口，主机直接编译固件中的 settings.c 和 preferences.c。
#include "settings.h"
#include "fake.h"
#include <stdio.h>
#include <string.h>
#undef NDEBUG
#include <assert.h>

static preferences_t saved, pending, input, result;
static const char *legacy[][2]={
    {"ssid","example"}, {"password","test-pass"}, {"base_url","https://old.example.test/v1"},
    {"api_key","fake-token"}, {"stt_model","asr"}, {"chat_model","vision"},
    {"tts_model","speech"}, {"voice","test-voice"}
};
static size_t size_stored;
static unsigned old_present;
static int mode_now=-1;
static bool pending_write, broken_commit, no_mem, bad_readback, broken_init, write_fail;
static unsigned commits, erases, opens, closes, allocations, frees;

void *heap_caps_malloc(size_t size, int caps)
{
    assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(no_mem) return NULL;
    assert(size==sizeof(saved));
    ++allocations;
    return malloc(size);
}

void heap_caps_free(void *p)
{
    for(size_t i=0;i<sizeof(saved);i++) assert(((unsigned char *)p)[i]==0);
    ++frees;
    free(p);
}

esp_err_t nvs_flash_init_partition(const char *part)
{
    assert(!strcmp(part,"settings"));
    return broken_init ? ESP_FAIL : ESP_OK;
}

esp_err_t nvs_open_from_partition(const char *part,const char *ns,int mode,nvs_handle_t *handle)
{
    assert(!strcmp(part,"settings") && !strcmp(ns,"robot") && mode_now==-1);
    if(!size_stored && !old_present && mode==NVS_READONLY) return ESP_ERR_NVS_NOT_FOUND;
    ++opens;
    mode_now=mode;
    *handle=5;
    return ESP_OK;
}

void nvs_close(nvs_handle_t ns)
{
    assert(ns==5 && mode_now!=-1);
    pending_write=false;
    mode_now=-1;
    ++closes;
}

esp_err_t nvs_get_str(nvs_handle_t ns,const char *name,char *value,size_t *size)
{
    assert(ns==5 && mode_now==NVS_READONLY);
    for(unsigned i=0;i<8;i++) if(!strcmp(legacy[i][0],name) && (old_present & (1U<<i))) {
        assert(*size>strlen(legacy[i][1]));
        strcpy(value,legacy[i][1]);
        *size=strlen(value)+1;
        return ESP_OK;
    }
    return ESP_ERR_NVS_NOT_FOUND;
}

esp_err_t nvs_erase_key(nvs_handle_t ns,const char *name)
{
    assert(ns==5 && mode_now==NVS_READWRITE && size_stored==sizeof(saved));
    for(unsigned i=0;i<8;i++) if(!strcmp(legacy[i][0],name) && (old_present & (1U<<i))) {
        ++erases;
        old_present&=~(1U<<i);
        return ESP_OK;
    }
    return ESP_ERR_NVS_NOT_FOUND;
}

esp_err_t nvs_set_blob(nvs_handle_t ns,const char *name,const void *data,size_t size)
{
    assert(ns==5 && mode_now==NVS_READWRITE && !strcmp(name,"cfg_v2"));
    assert(size==sizeof(saved));
    if(write_fail) return ESP_FAIL;
    memcpy(&pending,data,size);
    pending_write=true;
    return ESP_OK;
}

esp_err_t nvs_commit(nvs_handle_t ns)
{
    assert(ns==5 && mode_now==NVS_READWRITE);
    if(broken_commit) return ESP_FAIL;
    if(pending_write) {
        saved=pending;
        size_stored=sizeof(saved);
        pending_write=false;
    }
    ++commits;
    return ESP_OK;
}

esp_err_t nvs_get_blob(nvs_handle_t ns,const char *name,void *data,size_t *size)
{
    assert(ns==5 && mode_now!=-1 && !strcmp(name,"cfg_v2"));
    if(!size_stored) return ESP_ERR_NVS_NOT_FOUND;
    if(*size<size_stored) return ESP_ERR_INVALID_SIZE;
    memcpy(data,&saved,size_stored);
    *size=size_stored;
    if(bad_readback) ((unsigned char *)data)[0]^=1;
    return ESP_OK;
}

static void expect_default(esp_err_t error)
{
    preferences_t def;
    prefs_defaults(&def);
    assert(settings_load(&result)==error && !memcmp(&def,&result,sizeof(def)));
    assert(!result.cloud && !result.wifi && !*result.service[0].key);
}

int main(int argc,char **argv)
{
    // 文件中只有测试脚本生成的虚构值。逐字节比对 Python 与 C 的布局。
    assert(argc==2 && sizeof(saved)==4599);
    FILE *stream=fopen(argv[1],"rb");
    assert(stream);
    preferences_t def;
    prefs_defaults(&def);
    assert(fread(&input,1,sizeof(input),stream)==sizeof(input));
    assert(!memcmp(&def,&input,sizeof(def)));
    assert(fread(&input,1,sizeof(input),stream)==sizeof(input));
    assert(fgetc(stream)==EOF);
    fclose(stream);
    assert(!prefs_validate(&input) && input.protocol==2 && input.cloud && input.wifi);
    assert(!strcmp(input.ssid,"样例网络") && !strcmp(input.password,"test-only!"));
    assert(input.gain==30 && input.volume==70 && input.light==2 && !input.mirror && !input.context);
    assert(!strcmp(input.service[0].model,"test-gemini") && !strcmp(input.voice,"test-voice"));
    assert(prefs_key_source(&input,0)==0 && prefs_key_source(&input,1)==1 && prefs_key_source(&input,2)==1);
    robot_ai_config_t chat=settings_ai(&input,SVC_CHAT);
    robot_ai_config_t stt=settings_ai(&input,SVC_STT);
    robot_ai_config_t tts=settings_ai(&input,SVC_TTS);
    assert(chat.protocol==ROBOT_API_GEMINI && stt.protocol==ROBOT_API_CHAT && tts.protocol==ROBOT_API_CHAT);
    assert(chat.no_history && !chat.text_only && !strcmp(chat.api_key,"example-a"));
    assert(!strcmp(stt.api_key,"example-b") && !strcmp(tts.api_key,"example-b"));
    assert(!strcmp(stt.base_url,tts.base_url) && strcmp(chat.base_url,stt.base_url));
    assert(settings_ai(NULL,1).base_url==NULL && settings_ai(&input,99).base_url==NULL);
    assert(settings_load(NULL)==ESP_ERR_INVALID_ARG && settings_save(NULL)==ESP_ERR_INVALID_ARG);
    broken_init=true;
    expect_default(ESP_FAIL);
    broken_init=false;
    expect_default(ESP_ERR_NVS_NOT_FOUND);
    old_present=7;
    expect_default(ESP_ERR_NVS_NOT_FOUND);
    old_present=255;
    assert(settings_load(&result)==ESP_OK && result.wifi && result.cloud);
    assert(!strcmp(result.service[0].model,"vision") && !strcmp(result.voice,"test-voice"));
    assert(!strcmp(prefs_key(&result,SVC_TTS),"fake-token") && !result.open);
    assert(!commits && !erases);
    write_fail=true;
    assert(settings_save(&input)==ESP_FAIL && !erases && !commits && old_present==255);
    write_fail=false;
    broken_commit=true;
    assert(settings_save(&input)==ESP_FAIL && !erases && !commits && old_present==255);
    broken_commit=false;
    bad_readback=true;
    assert(settings_save(&input)==ESP_ERR_INVALID_RESPONSE && !erases && old_present==255);
    bad_readback=false;
    assert(settings_save(&input)==ESP_OK && erases==8 && !old_present && commits==3);
    assert(settings_load(&result)==ESP_OK && !memcmp(&result,&input,sizeof(input)));
    no_mem=true;
    assert(settings_save(&def)==ESP_ERR_NO_MEM);
    no_mem=false;
    assert(settings_load(&result)==ESP_OK && !memcmp(&result,&input,sizeof(input)));
    prefs_use(&result,prefs_preset(0,1));
    assert(!*result.service[0].key && !prefs_ready(&result,0));
    assert(settings_save(&result)==ESP_ERR_INVALID_ARG);
    assert(settings_load(&result)==ESP_OK && !memcmp(&result,&input,sizeof(input)));
    saved.version++;
    expect_default(ESP_ERR_INVALID_ARG);
    saved=input;
    memset(saved.service[2].key,'x',sizeof(saved.service[2].key));
    expect_default(ESP_ERR_INVALID_ARG);
    saved=input;
    size_stored--;
    expect_default(ESP_ERR_INVALID_SIZE);
    size_stored+=2;
    expect_default(ESP_ERR_INVALID_SIZE);
    for(unsigned i=0;i<100;i++) {
        input.volume=i;
        assert(settings_save(&input)==ESP_OK);
        assert(settings_load(&result)==ESP_OK && !memcmp(&result,&input,sizeof(input)));
    }
    assert(settings_save(&def)==ESP_OK);
    expect_default(ESP_OK);
    assert(opens==closes && allocations==frees);
    printf("PASS: NVS mock, C/Python layouts, upgrade, failures, 100 changes and reset. %u handles closed.\n",closes);
    return 0;
}
