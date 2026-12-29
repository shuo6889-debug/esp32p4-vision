/**
 * @file ai_protocol.c
 * @brief 四种非流式问答协议。只提取最终答复，过滤思考、工具调用和不完整输出。
 *
 * 增加模型时，协议相同就只需增改 main/providers.def 的条目。
 * 若增加全新协议，同时检查路径、认证头、系统提示、历史、图像和响应这六处。
 */
#include "ai_protocol.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

static const cJSON *field(const cJSON *obj, const char *name)
{
    return cJSON_GetObjectItemCaseSensitive(obj,name);
}

static bool is(const cJSON *value, const char *s)
{
    return cJSON_IsString(value) && !strcmp(value->valuestring,s);
}

static cJSON *append(cJSON *array)
{
    if (!array) return NULL;
    cJSON *item = cJSON_CreateObject();
    if (!item || !cJSON_AddItemToArray(array,item)) {
        cJSON_Delete(item);
        return NULL;
    }
    return item;
}

static bool ref_string(cJSON *dst, const char *key, const char *data)
{
    if (!dst) return false;
    // 大块图片按引用使用。JSON 序列化后，调用者再释放 data URL。
    cJSON *ref = cJSON_CreateStringReference(data);
    if (!ref || !cJSON_AddItemToObject(dst,key,ref)) {
        cJSON_Delete(ref);
        return false;
    }
    return true;
}

const char *ai_chat_path(const robot_ai_config_t *cfg, char *buf, size_t limit)
{
    switch (cfg->protocol) {
    case ROBOT_API_CHAT: return "/chat/completions";
    case ROBOT_API_RESPONSES: return "/responses";
    case ROBOT_API_CLAUDE: return "/messages";
    case ROBOT_API_GEMINI: {
        // 模型 ID 是单一路径段。不要把任意路径或查询参数拼入 URL。
        const char *m = cfg->chat_model;
        if (!m || !*m || !strcmp(m,".") || !strcmp(m,"..") ||
            m[strspn(m,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.")]) return NULL;
        int n = snprintf(buf,limit,"/models/%s:generateContent",m);
        return n > 0 && (size_t)n < limit ? buf : NULL;
    }
    default: return NULL;
    }
}

static bool simple_message(cJSON *arr, const char *role, const char *msg)
{
    cJSON *obj = append(arr);
    return obj && cJSON_AddStringToObject(obj,"role",role) &&
           cJSON_AddStringToObject(obj,"content",msg);
}

static bool host_is(const char *base, const char *prefix)
{
    size_t n = strlen(prefix);
    return base && !strncasecmp(base,prefix,n) && (!base[n] || base[n]=='/');
}

cJSON *ai_request_begin(cJSON *root, const robot_ai_config_t *cfg, const char *system)
{
    if (!root || !cfg || !cfg->base_url) return NULL;
    if (cfg->protocol == ROBOT_API_GEMINI) {
        cJSON *sys = cJSON_AddObjectToObject(root,"systemInstruction");
        cJSON *part = sys ? append(cJSON_AddArrayToObject(sys,"parts")) : NULL;
        cJSON *gen = cJSON_AddObjectToObject(root,"generationConfig");
        if (!part || !cJSON_AddStringToObject(part,"text",system) || !gen ||
            !cJSON_AddNumberToObject(gen,"maxOutputTokens",1024)) return NULL;
        return cJSON_AddArrayToObject(root,"contents");
    }
    if (!cJSON_AddStringToObject(root,"model",cfg->chat_model)) return NULL;
    if (cfg->protocol == ROBOT_API_RESPONSES) {
        if (!cJSON_AddStringToObject(root,"instructions",system) ||
            !cJSON_AddBoolToObject(root,"store",false) ||
            !cJSON_AddNumberToObject(root,"max_output_tokens",1024)) return NULL;
        return cJSON_AddArrayToObject(root,"input");
    }
    if (cfg->protocol == ROBOT_API_CLAUDE) {
        if (!cJSON_AddStringToObject(root,"system",system) ||
            !cJSON_AddNumberToObject(root,"max_tokens",1024)) return NULL;
        return cJSON_AddArrayToObject(root,"messages");
    }

    // 除平台专用的参数外，尽量使用各家都支持的字段。不要把推理过程交给语音合成。
    bool openai = host_is(cfg->base_url,"https://api.openai.com");
    bool silicon = ai_siliconflow(cfg);
    const char *model = cfg->chat_model;
    bool legacy= silicon && !strncmp(model,"Qwen/Qwen3.5-",13);
    if (!cJSON_AddNumberToObject(root,openai ? "max_completion_tokens" : "max_tokens",
                                 openai || legacy ? 256 : 1024)) return NULL;
    if ((legacy || (silicon && !strncmp(model,"Qwen/Qwen3.8-",13))) &&
        !cJSON_AddBoolToObject(root,"enable_thinking",false)) return NULL;
    if (host_is(cfg->base_url,"https://api.deepseek.com") ||
        (host_is(cfg->base_url,"https://open.bigmodel.cn") && !strncasecmp(model,"glm-4.6v",8))) {
        cJSON *thinking = cJSON_AddObjectToObject(root,"thinking");
        if (!thinking || !cJSON_AddStringToObject(thinking,"type","disabled")) return NULL;
    }
    cJSON *msgs = cJSON_AddArrayToObject(root,"messages");
    return simple_message(msgs,"system",system) ? msgs : NULL;
}

bool ai_request_turn(cJSON *messages, robot_api_t api, bool assistant,
                     const char *text, const char *image_url)
{
    const char *role = assistant ? (api == ROBOT_API_GEMINI ? "model" : "assistant") : "user";
    if (!image_url && api != ROBOT_API_GEMINI) return simple_message(messages,role,text);
    cJSON *msg = append(messages);
    if (!msg || !cJSON_AddStringToObject(msg,"role",role)) return false;
    cJSON *parts = cJSON_AddArrayToObject(msg, api==ROBOT_API_GEMINI ? "parts" : "content");
    if (image_url) {
        if (assistant) return false;
        const char *payload = strchr(image_url,',');
        cJSON *img = append(parts);
        if (!payload || !img) return false;
        if (api == ROBOT_API_CLAUDE) {
            cJSON *s = cJSON_AddObjectToObject(img,"source");
            if (!cJSON_AddStringToObject(img,"type","image") || !s ||
                !cJSON_AddStringToObject(s,"type","base64") ||
                !cJSON_AddStringToObject(s,"media_type","image/jpeg") ||
                !ref_string(s,"data",payload+1)) return false;
        } else if (api == ROBOT_API_GEMINI) {
            cJSON *blob = cJSON_AddObjectToObject(img,"inlineData");
            if (!blob || !cJSON_AddStringToObject(blob,"mimeType","image/jpeg") ||
                !ref_string(blob,"data",payload+1)) return false;
        } else if (api == ROBOT_API_RESPONSES) {
            if (!cJSON_AddStringToObject(img,"type","input_image") ||
                !ref_string(img,"image_url",image_url)) return false;
        } else {
            if (!cJSON_AddStringToObject(img,"type","image_url") ||
                !ref_string(cJSON_AddObjectToObject(img,"image_url"),"url",image_url)) return false;
        }
    }
    cJSON *part = append(parts);
    if (!part) return false;
    if (api != ROBOT_API_GEMINI &&
        !cJSON_AddStringToObject(part,"type",api==ROBOT_API_RESPONSES ? "input_text" : "text")) return false;
    return cJSON_AddStringToObject(part,"text",text)!=NULL;
}

// 不拼接思考块、拒答字段或工具输出。任何部分超长时整轮报错，不播报残缺内容。
typedef struct {
    char *out;
    size_t used, limit;
} reply_t;

static esp_err_t add(reply_t *r, const cJSON *s)
{
    if (!cJSON_IsString(s)) return ESP_ERR_INVALID_RESPONSE;
    size_t n = strlen(s->valuestring);
    if (n > r->limit - r->used) return ESP_ERR_INVALID_SIZE;
    memcpy(r->out+r->used,s->valuestring,n+1);
    r->used += n;
    return ESP_OK;
}

static esp_err_t blocks(reply_t *r, const cJSON *parts, const char *type)
{
    if (!cJSON_IsArray(parts)) return ESP_ERR_INVALID_RESPONSE;
    const cJSON *p;
    cJSON_ArrayForEach(p,parts) {
        if (type && !is(field(p,"type"),type)) continue;
        if (!type && (cJSON_IsTrue(field(p,"thought")) || !field(p,"text"))) continue;
        esp_err_t e = add(r,field(p,"text"));
        if (e!=ESP_OK) return e;
    }
    return ESP_OK;
}

static esp_err_t parse(reply_t *r, const cJSON *root, const robot_ai_config_t *cfg)
{
    if (!cfg) return add(r,field(root,"text"));
    switch (cfg->protocol) {
    case ROBOT_API_CHAT: {
        const cJSON *list = field(root,"choices");
        const cJSON *head = cJSON_GetArrayItem(list,0);
        if (!cJSON_IsArray(list) || !is(field(head,"finish_reason"),"stop"))
            return ESP_ERR_INVALID_RESPONSE;
        const cJSON *content = field(field(head,"message"),"content");
        return cJSON_IsArray(content) ? blocks(r,content,"text") : add(r,content);
    }
    case ROBOT_API_CLAUDE:
        if (!is(field(root,"stop_reason"),"end_turn") &&
            !is(field(root,"stop_reason"),"stop_sequence")) return ESP_ERR_INVALID_RESPONSE;
        return blocks(r,field(root,"content"),"text");
    case ROBOT_API_GEMINI: {
        const cJSON *candidates = field(root,"candidates");
        const cJSON *c = cJSON_GetArrayItem(candidates,0);
        if (!cJSON_IsArray(candidates) || !is(field(c,"finishReason"),"STOP"))
            return ESP_ERR_INVALID_RESPONSE;
        return blocks(r,field(field(c,"content"),"parts"),NULL);
    }
    case ROBOT_API_RESPONSES: {
        const cJSON *list = field(root,"output"), *item;
        if (!is(field(root,"status"),"completed") || !cJSON_IsArray(list)) return ESP_ERR_INVALID_RESPONSE;
        cJSON_ArrayForEach(item,list) {
            if (!is(field(item,"type"),"message") || !is(field(item,"role"),"assistant")) continue;
            esp_err_t e = blocks(r,field(item,"content"),"output_text");
            if (e!=ESP_OK) return e;
        }
        return ESP_OK;
    }
    default: return ESP_ERR_INVALID_ARG;
    }
}

esp_err_t ai_decode_response(char *data, size_t size, const robot_ai_config_t *cfg,
                             char *out, size_t capacity)
{
    if (!out || !capacity || !data) return ESP_ERR_INVALID_ARG;
    out[0]=0;
    if (memchr(data,0,size)) return ESP_ERR_INVALID_RESPONSE;
    data[size]=0;
    cJSON *root=cJSON_ParseWithLengthOpts(data,size+1,NULL,true);
    if (!root) return ESP_ERR_INVALID_RESPONSE;
    size_t max=cfg ? 4096 : 2048;
    reply_t reply={out,0,capacity-1<max ? capacity-1 : max};
    esp_err_t e=parse(&reply,root,cfg);
    if (e==ESP_OK && strspn(out," \r\n\t")==reply.used) e=ESP_ERR_INVALID_RESPONSE;
    if (e!=ESP_OK) out[0]=0;
    cJSON_Delete(root);
    return e;
}
