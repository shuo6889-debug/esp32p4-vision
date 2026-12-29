// 在普通电脑运行。所有 HTTP 输入、输出均在本进程内，不使用网络或真实 API 密钥。
#include "robot_ai.h"
#include "cJSON.h"
#include <stdio.h>
#include <math.h>
static int checks;
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        ++checks;                                                                                  \
        if (!(x)) {                                                                                \
            fprintf(stderr, "FAIL %d %s\n", __LINE__, #x);                                         \
            exit(2);                                                                               \
        }                                                                                          \
    } while (0)

// 用伪造的响应头和正文模拟 ESP-IDF。每次只写或读一小部分，以验证循环收发。
static esp_http_client_config_t client;
static char request[1024 * 1024], url[512], mime[128];
static const void *payload;
static int status, count, written, declared, length, consumed, live, created, cleaned;
static bool auth, chunk, done, timeout, version;
static int auth_count;
static const char *expected_header="Authorization";
static const char *content_type;
void *heap_caps_malloc(size_t size, int flags)
{
    CHECK(flags == 3);
    void *p = malloc(size);
    if (p)
        live++;
    return p;
}
void heap_caps_free(void *p)
{
    if (p)
        live--;
    free(p);
}
static uint32_t rnd;
uint32_t esp_random(void)
{
    return ++rnd;
}
int64_t esp_timer_get_time(void)
{
    return 0;
}
int esp_crt_bundle_attach(void *p)
{
    (void)p;
    return 0;
}
void *esp_http_client_init(const esp_http_client_config_t *cfg)
{
    CHECK(cfg->crt_bundle_attach == esp_crt_bundle_attach && cfg->disable_auto_redirect &&
          cfg->max_authorization_retries == -1);
    CHECK(!cfg->skip_cert_common_name_check && cfg->method == HTTP_METHOD_POST &&
          cfg->timeout_ms > 0);
    created++;
    client = *cfg;
    CHECK(strlen(cfg->url) < sizeof(url));
    strcpy(url, cfg->url);
    auth = version = false;
    auth_count=0;
    return &client;
}
int esp_http_client_set_header(void *c, const char *k, const char *v)
{
    if (!strcmp(k,"Authorization") || !strcmp(k,"x-api-key") || !strcmp(k,"x-goog-api-key")) {
        ++auth_count;
        auth = !strcmp(k,expected_header) && !strcmp(v,!strcmp(k,"Authorization") ?
                                               "Bearer only-this-fake-key" : "only-this-fake-key");
    }
    if (!strcmp(k,"anthropic-version")) version=!strcmp(v,"2023-06-01");
    if (!strcmp(k, "Content-Type")) {
        CHECK(strlen(v) < sizeof(mime));
        strcpy(mime, v);
    }
    return 0;
}
int esp_http_client_open(void *c, int n)
{
    CHECK(n < sizeof(request));
    CHECK(auth && auth_count==1);
    CHECK(version == !strcmp(expected_header,"x-api-key"));
    count = n;
    written = 0;
    return 0;
}
int esp_http_client_write(void *c, const char *p, int n)
{
    if (n > 83)
        n = 83;
    CHECK(n > 0 && written + n <= count);
    memcpy(request + written, p, n);
    written += n;
    request[written] = 0;
    return n;
}
static void deliver(const char *k, const char *v)
{
    esp_http_client_event_t e = {HTTP_EVENT_ON_HEADER, k, v, client.user_data};
    client.event_handler(&e);
}
int64_t esp_http_client_fetch_headers(void *c)
{
    CHECK(written == count);
    deliver("content-type", content_type);
    if (chunk)
        deliver("Transfer-Encoding", "chunked");
    return chunk ? 0 : declared;
}
int esp_http_client_get_status_code(void *c)
{
    return status;
}
int esp_http_client_read(void *c, char *out, int n)
{
    if (timeout)
        return -ESP_ERR_HTTP_EAGAIN;
    if (n > 13)
        n = 13;
    if (n > length - consumed)
        n = length - consumed;
    memcpy(out, (const char *)payload + consumed, n);
    consumed += n;
    return n;
}
bool esp_http_client_is_complete_data_received(void *c)
{
    return done && consumed == length;
}
int esp_http_client_cleanup(void *c)
{
    cleaned++;
    return 0;
}
static void response(const void *p, int n, const char *type)
{
    payload = p;
    length = declared = n;
    content_type = type;
    consumed = 0;
    status = 200;
    done = true;
    chunk = timeout = false;
}
static void text(const char *s)
{
    response(s, (int)strlen(s), "application/json");
}
static void audio(const void *p, int n)
{
    response(p, n, "audio/pcm;rate=24000");
}
static robot_ai_config_t cfg = {
    "https://api.siliconflow.cn/v1", "only-this-fake-key",
    "FunAudioLLM/SenseVoiceSmall",   "Qwen/Qwen3.5-397B-A17B",
    "FunAudioLLM/CosyVoice2-0.5B",   "FunAudioLLM/CosyVoice2-0.5B:alex"};
static char answer[256];
static const char *ok =
    "{\"choices\":[{\"message\":{\"content\":\"好的\"},\"finish_reason\":\"stop\"}]}";
static esp_err_t ask(const char *q)
{
    return robot_ai_chat(&cfg, q, NULL, 0, answer, sizeof(answer));
}

// 从模拟请求中定位 WAV，核对采样率、位深和原始 PCM。
static void wav(void)
{
    int16_t a[] = {-1, 42, 0, 32767, -32768};
    text("{\"text\":\"上午好\"}");
    CHECK(robot_ai_transcribe(&cfg, a, 5, answer, sizeof(answer)) == 0);
    CHECK(!strcmp(answer, "上午好"));
    CHECK(!strcmp(url, "https://api.siliconflow.cn/v1/audio/transcriptions"));
    CHECK(!strncmp(mime, "multipart/form-data; boundary=", 30));
    const char *marker = strstr(request, "RIFF");
    CHECK(marker && strstr(request, "name=\"model\"\r\n\r\nFunAudioLLM/SenseVoiceSmall\r\n"));
    CHECK(strstr(request, "name=\"file\"; filename=\"mic.wav\""));
    CHECK(!memcmp(marker + 8, "WAVEfmt ", 8));
    CHECK(!memcmp(marker + 24, "\x80\x3e\0\0\x00\x7d\0\0\x02\x00\x10\x00", 12));
    CHECK(!memcmp(marker + 36, "data\x0a\x00\x00\x00", 8));
    CHECK(!memcmp(marker + 44, a, sizeof(a)));
    CHECK(!memcmp(marker + 44 + sizeof(a), "\r\n--", 4));
    text("{\"text\":\"too long\"}");
    CHECK(robot_ai_transcribe(&cfg, a, 5, answer, 3) == ESP_ERR_INVALID_SIZE && !answer[0]);
    CHECK(robot_ai_transcribe(&cfg, a, 25000001, answer, 3) == ESP_ERR_INVALID_SIZE);
    CHECK(live == 0);
}

// 考察跨轮历史、图像保留范围、服务商专用字段以及异常响应。
static void chat(void)
{
    uint8_t pic[] = {255, 216, 0, 1, 2, 255, 217};
    text(ok);
    chunk = true;
    CHECK(robot_ai_chat(&cfg, "first\"Q\n", pic, sizeof(pic), answer, sizeof(answer)) == 0);
    CHECK(!strcmp(answer, "好的"));
    CHECK(strstr(request, "data:image/jpeg;base64,/9gAAQL/2Q=="));
    CHECK(strstr(request, "first\\\"Q\\n"));
    CHECK(strstr(request, "\"max_tokens\":256"));
    CHECK(strstr(request, "\"enable_thinking\":false"));
    CHECK(!strstr(request, cfg.api_key));
    cJSON *root = cJSON_Parse(request);
    CHECK(root && cJSON_GetArraySize(cJSON_GetObjectItem(root, "messages")) == 2);
    cJSON_Delete(root);
    text(ok);
    CHECK(ask("second") == 0 && strstr(request, "first") && !strstr(request, "data:image"));
    text(ok);
    status = 429;
    CHECK(ask("do-not-record") == ESP_ERR_INVALID_RESPONSE && robot_ai_last_status() == 429 &&
          !answer[0]);
    text(ok);
    CHECK(ask("third") == 0 && !strstr(request, "do-not-record") && strstr(request, "first"));
    text(ok);
    CHECK(ask("fourth") == 0 && !strstr(request, "first") && strstr(request, "second") &&
          strstr(request, "third"));
    root = cJSON_Parse(request);
    CHECK(root && cJSON_GetArraySize(cJSON_GetObjectItem(root, "messages")) == 6);
    cJSON_Delete(root);
    robot_ai_clear();
    CHECK(live == 0);
    text(ok);
    CHECK(ask("fresh") == 0 && !strstr(request, "fourth"));
    text(ok);
    declared++;
    CHECK(ask("test") == ESP_ERR_HTTP_INCOMPLETE_DATA);
    text(ok);
    done = false;
    chunk = true;
    CHECK(ask("test") == ESP_ERR_HTTP_INCOMPLETE_DATA);
    text(ok);
    timeout = true;
    CHECK(ask("test") == ESP_ERR_TIMEOUT);
    text(ok);
    status = 302;
    CHECK(ask("test") == ESP_ERR_INVALID_RESPONSE && robot_ai_last_status() == 302);
    text(ok);
    declared = 32769;
    CHECK(ask("test") == ESP_ERR_INVALID_SIZE);
    text("{\"choices\":[{\"message\":{\"content\":\"part\"},\"finish_reason\":\"length\"}]}");
    CHECK(ask("test") == ESP_ERR_INVALID_RESPONSE && !answer[0]);
    text("null");
    CHECK(ask("test") == ESP_ERR_INVALID_RESPONSE);
    text("{}");
    CHECK(ask("test") == ESP_ERR_INVALID_RESPONSE);
    text("{");
    CHECK(ask("test") == ESP_ERR_INVALID_RESPONSE);
    text(ok);
    CHECK(robot_ai_chat(&cfg, "q", NULL, 0, answer, 3) == ESP_ERR_INVALID_SIZE && !answer[0]);
    text(ok);
    CHECK(robot_ai_chat(&cfg, "q", NULL, 1, answer, sizeof(answer)) == ESP_ERR_INVALID_ARG);
    int before = created;
    const char *base = cfg.base_url, *key = cfg.api_key;
    cfg.base_url = "http://api.siliconflow.cn/v1";
    CHECK(ask("test") == ESP_ERR_INVALID_ARG && robot_ai_last_status() == 0);
    cfg.base_url = base;
    cfg.api_key = "header\r\nX:a";
    CHECK(ask("test") == ESP_ERR_INVALID_ARG && created == before);
    cfg.api_key = key;
    cfg.base_url = "https://api.openai.com/v1";
    text(ok);
    CHECK(ask("openai") == 0 && strstr(request, "\"max_completion_tokens\":256"));
    CHECK(!strstr(request, "enable_thinking"));
    cfg.base_url = base;
    robot_ai_clear();
    CHECK(live == 0);
}

// 直流信号验证增益。再测试重采样前后的通带信号和高频抑制。
static void speak(void)
{
    int16_t raw[2400], out[1600];
    size_t n;
    for (int i = 0; i < 2400; ++i)
        raw[i] = -12345;
    audio(raw, sizeof(raw));
    chunk = true;
    CHECK(robot_ai_speak(&cfg, "早上好", out, 1600, &n) == 0 && n == 1600);
    CHECK(strstr(request, "\"sample_rate\":24000") &&
          strstr(request, "\"response_format\":\"pcm\""));
    CHECK(strstr(request, "FunAudioLLM/CosyVoice2-0.5B:alex"));
    for (int i = 0; i < 1600; ++i)
        CHECK(out[i] == -12345);
    for (int hz = 1000; hz <= 10000; hz += 9000) {
        for (int i = 0; i < 2400; ++i)
            raw[i] = (int16_t)(20000 * sin(6.283185307179586 * hz * i / 24000.0));
        audio(raw, sizeof(raw));
        CHECK(robot_ai_speak(&cfg, "test", out, 1600, &n) == 0 && n == 1600);
        double power = 0;
        for (int i = 50; i < 1550; ++i)
            power += (double)out[i] * out[i];
        double rms = sqrt(power / 1500);
        CHECK(hz == 1000 ? rms > 13990 && rms < 14300 : rms < 100);
        printf("DSP %d Hz RMS %.3f\n", hz, rms);
    }
    audio(raw, sizeof(raw));
    chunk = true;
    CHECK(robot_ai_speak(&cfg, "test", out, 1599, &n) == ESP_ERR_INVALID_SIZE && !n);
    audio(raw, sizeof(raw) - 1);
    CHECK(robot_ai_speak(&cfg, "test", out, 1600, &n) == ESP_ERR_INVALID_RESPONSE && !n);
    text("{\"error\":\"oops\"}");
    CHECK(robot_ai_speak(&cfg, "test", out, 1600, &n) == ESP_ERR_INVALID_RESPONSE && !n);
    audio("RIFF1234WAVE", 12);
    CHECK(robot_ai_speak(&cfg, "test", out, 1600, &n) == ESP_ERR_INVALID_RESPONSE);
    audio(raw, 6);
    cfg.base_url = "https://api.openai.com/v1";
    CHECK(robot_ai_speak(&cfg, "test", out, 2, &n) == 0 && n == 2 &&
          !strstr(request, "sample_rate"));
    audio(raw, 4);
    CHECK(robot_ai_speak(&cfg, "test", out, 2, &n) == 0 && n == 2);
    audio(raw, 2);
    CHECK(robot_ai_speak(&cfg, "test", out, 1, &n) == 0 && n == 1);
    CHECK(live == 0);
}
static void protocols(void)
{
    const uint8_t jpg[]={0xff,0xd8,0,1,2,0xff,0xd9};
    static const struct {
        robot_api_t type;
        const char *base, *model, *header, *path, *key, *image, *good, *bad;
    } matrix[]={
        {ROBOT_API_CHAT,"https://api.deepseek.com","deepseek-flash","Authorization","/chat/completions",
         "\"thinking\":{\"type\":\"disabled\"}","\"image_url\":{\"url\":\"data:image/jpeg;base64,",
         "{\"choices\":[{\"message\":{\"content\":[{\"type\":\"text\",\"text\":\"AB\"}]},\"finish_reason\":\"stop\"}]}",
         "{\"choices\":[{\"message\":{\"content\":\"partial\"},\"finish_reason\":\"length\"}]}"},
        {ROBOT_API_RESPONSES,"https://api.openai.com/v1","gpt-5.4-mini","Authorization","/responses",
         "\"store\":false","\"image_url\":\"data:image/jpeg;base64,",
         "{\"status\":\"completed\",\"output\":[{\"type\":\"reasoning\"},{\"type\":\"message\",\"role\":\"assistant\",\"content\":[{\"type\":\"output_text\",\"text\":\"A\"},{\"type\":\"output_text\",\"text\":\"B\"}]}]}",
         "{\"status\":\"incomplete\",\"output\":[]}"},
        {ROBOT_API_GEMINI,"https://generativelanguage.googleapis.com/v1beta","gemini-3.5-flash-lite","x-goog-api-key",
         "/models/gemini-3.5-flash-lite:generateContent","\"systemInstruction\"","\"inlineData\":{\"mimeType\":\"image/jpeg\"",
         "{\"candidates\":[{\"finishReason\":\"STOP\",\"content\":{\"parts\":[{\"text\":\"secret\",\"thought\":true},{\"text\":\"A\"},{\"text\":\"B\"}]}}]}",
         "{\"candidates\":[{\"finishReason\":\"SAFETY\",\"content\":{\"parts\":[{\"text\":\"x\"}]}}]}"},
        {ROBOT_API_CLAUDE,"https://api.anthropic.com/v1","claude-opus-5-6","x-api-key","/messages",
         "\"system\"","\"media_type\":\"image/jpeg\"",
         "{\"stop_reason\":\"end_turn\",\"content\":[{\"type\":\"thinking\",\"thinking\":\"secret\"},{\"type\":\"text\",\"text\":\"AB\"}]}",
         "{\"stop_reason\":\"max_tokens\",\"content\":[{\"type\":\"text\",\"text\":\"short\"}]}"}
    };
    for (unsigned i=0;i<sizeof(matrix)/sizeof(matrix[0]);i++) {
        cfg.base_url=matrix[i].base;
        cfg.chat_model=matrix[i].model;
        cfg.protocol=matrix[i].type;
        expected_header=matrix[i].header;
        robot_ai_clear();
        text(matrix[i].good);
        CHECK(robot_ai_chat(&cfg,"private-turn",jpg,sizeof(jpg),answer,sizeof(answer))==ESP_OK);
        CHECK(!strcmp(answer,"AB") && strstr(request,"/9gAAQL/2Q=="));
        CHECK(!strstr(request,cfg.api_key) && !strstr(url,cfg.api_key));
        CHECK(!strncmp(url,cfg.base_url,strlen(cfg.base_url)) && !strcmp(url+strlen(cfg.base_url),matrix[i].path));
        CHECK(strstr(request,matrix[i].key) && strstr(request,matrix[i].image));
        cJSON *root=cJSON_Parse(request);
        CHECK(root!=NULL); cJSON_Delete(root);
        text(matrix[i].good);
        CHECK(robot_ai_test(&cfg)==ESP_OK && !strstr(request,"private-turn") && !strstr(request,"/9gAAQL/2Q=="));
        text(matrix[i].good);
        CHECK(ask("follow")==ESP_OK && strstr(request,"private-turn") && !strstr(request,"连接测试"));
        CHECK(strstr(request,i==2 ? "\"role\":\"model\"" : "\"role\":\"assistant\""));
        text(matrix[i].bad);
        CHECK(ask("bad")==ESP_ERR_INVALID_RESPONSE && !answer[0]);
        text(matrix[i].good);
        CHECK(robot_ai_chat(&cfg,"q",NULL,0,answer,2)==ESP_ERR_INVALID_SIZE && !answer[0]);
        int before=created;
        cfg.text_only=true;
        CHECK(robot_ai_chat(&cfg,"no",jpg,sizeof(jpg),answer,sizeof(answer))==ESP_ERR_INVALID_ARG);
        CHECK(created==before);
        cfg.text_only=false;
    }
    cfg.protocol=ROBOT_API_GEMINI;
    cfg.chat_model="../not-an-id";
    CHECK(ask("bad-id")==ESP_ERR_INVALID_ARG);
    cfg.protocol=ROBOT_API_CHAT;
    cfg.base_url="https://api.deepseek.com.example.org/v1";
    expected_header="Authorization";
    cfg.chat_model="my-model";
    text(ok);
    CHECK(ask("generic")==ESP_OK && !strstr(request,"\"thinking\"") && strstr(request,"\"max_tokens\""));
    robot_ai_clear();
    // 逐项读固件的实际预设，检查每种 Chat 兼容平台的参数与域名隔离。
    static const struct { int stage; const char *base, *model; int protocol, vision; } presets[]={
#define P(s,n,u,m,t,v,a) {s,u,m,t,v},
#include "../../../main/providers.def"
#undef P
    };
    for(unsigned i=0;i<sizeof(presets)/sizeof(presets[0]);++i) {
        if(presets[i].stage!=0 || presets[i].protocol!=ROBOT_API_CHAT) continue;
        cfg.base_url=*presets[i].base ? presets[i].base : "https://test.example.org/v1";
        cfg.chat_model=*presets[i].model ? presets[i].model : "demo-endpoint";
        cfg.no_history=true;
        cfg.text_only=!presets[i].vision;
        text(ok);
        CHECK(robot_ai_chat(&cfg,"hello",cfg.text_only ? NULL : jpg,cfg.text_only ? 0 : sizeof(jpg),
                            answer,sizeof(answer))==ESP_OK);
        CHECK(strstr(request,cfg.chat_model) && !strcmp(url+strlen(cfg.base_url),"/chat/completions"));
        CHECK((strstr(request,"base64,")!=NULL)==(presets[i].vision!=0));
        CHECK((strstr(request,"\"enable_thinking\":false")!=NULL)==(strstr(cfg.base_url,"siliconflow.cn")!=NULL));
        CHECK((strstr(request,"\"thinking\":{\"type\":\"disabled\"}")!=NULL)==
              (strstr(cfg.base_url,"deepseek.com")!=NULL || strstr(cfg.base_url,"bigmodel.cn")!=NULL));
    }
    CHECK(!live);
}

int main(void)
{
    wav();
    chat();
    speak();
    protocols();
    CHECK(cleaned == created);
    printf("PASS: %d assertions; %d simulated HTTPS calls, all cleaned up\n", checks, created);
    return 0;
}
