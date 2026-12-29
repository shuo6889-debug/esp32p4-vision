#include "preferences.h"
#include <string.h>
#include <stdio.h>

#define P(s,n,u,m,t,v,a) {s,n,u,m,t,v,a},
static const preset_t presets[] = {
#include "providers.def"
};
#undef P

const char *const prefs_protocols[PREF_PROTOCOLS] = {"Chat Completions","Responses","Gemini","Claude"};

void prefs_wipe(void *buf, size_t n)
{
    volatile unsigned char *v=buf;
    while (n--) *v++=0;
}

const preset_t *prefs_preset(int service, int index)
{
    if(index<0) return NULL;
    for(size_t i=0;i<sizeof(presets)/sizeof(presets[0]);++i)
        if(presets[i].service==service && index--==0) return &presets[i];
    return NULL;
}

int prefs_preset_count(int service)
{
    int n=0;
    while(prefs_preset(service,n)) ++n;
    return n;
}

const char *prefs_name(const preferences_t *p, int svc)
{
    const endpoint_t *e=&p->service[svc];
    const char *provider="自定义";
    for(int i=0;;i++) {
        const preset_t *s=prefs_preset(svc,i);
        if(!s) break;
        if(*s->url && !strcmp(e->url,s->url)) {
            provider=s->name;
            if(!strcmp(e->model,s->model)) return s->name;
        }
    }
    if(!strcmp(e->url,"https://api.deepseek.com")) return "DeepSeek";
    if(!strcmp(e->url,"https://api.siliconflow.cn/v1")) return "硅基流动";
    return provider;
}

void prefs_use(preferences_t *p, const preset_t *opt)
{
    if(!p || !opt || (unsigned)opt->service>=SVC_COUNT) return;
    endpoint_t *e=&p->service[opt->service];
    // 令牌只能留在原来的服务地址，切换供应商绝不沿用旧令牌。
    if(strcmp(e->url,opt->url)) prefs_wipe(e->key,sizeof(e->key));
    memset(e->url,0,sizeof(e->url));
    memset(e->model,0,sizeof(e->model));
    snprintf(e->url,sizeof(e->url),"%s",opt->url);
    snprintf(e->model,sizeof(e->model),"%s",opt->model);
    if(opt->service==SVC_CHAT) {
        p->protocol=opt->protocol;
        p->vision=opt->vision;
    } else if(opt->service==SVC_TTS) {
        memset(p->voice,0,sizeof(p->voice));
        snprintf(p->voice,sizeof(p->voice),"%s",opt->voice);
    }
}

void prefs_defaults(preferences_t *p)
{
    memset(p,0,sizeof(*p));
    p->version=PREF_VERSION;
    p->volume=55;
    p->gain=24;
    p->light=3;
    p->mirror=p->context=p->tts=1;
    for(int i=0;i<SVC_COUNT;i++) prefs_use(p,prefs_preset(i,0));
}

int prefs_key_source(const preferences_t *p, int svc)
{
    if(!p || (unsigned)svc>=SVC_COUNT) return -1;
    const endpoint_t *e=&p->service[svc];
    if(!*e->url) return -1;
    for(int i=svc; i>=0; i--) {
        const endpoint_t *a=&p->service[i];
        if(*a->key && !strcmp(e->url,a->url)) return i;
    }
    return -1;
}

const char *prefs_key(const preferences_t *p, int svc)
{
    int source=prefs_key_source(p,svc);
    return source<0 ? "" : p->service[source].key;
}

bool prefs_ascii(const char *s)
{
    for(; *s; ++s) if((unsigned char)*s<33 || (unsigned char)*s>126) return false;
    return true;
}

bool prefs_url_ok(const char *s)
{
    if(!s || strncmp(s,"https://",8) || !s[8] || !prefs_ascii(s) ||
       strpbrk(s,"@?#\\") || s[strlen(s)-1]=='/') return false;
    const char *host=s+8;
    size_t n=strspn(host,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-");
    if(!n || host[0]=='.' || host[n-1]=='.' || host[0]=='-' || host[n-1]=='-') return false;
    const char *end=host+n;
    if(*end==':') {
        unsigned port=0; ++end;
        while(*end>='0' && *end<='9') {
            port=port*10+(*end++-'0');
            if(port>65535) return false;
        }
        if(!port) return false;
    }
    return *end=='/' || !*end;
}

bool prefs_ready(const preferences_t *p, int svc)
{
    if(!p || (unsigned)svc>=SVC_COUNT) return false;
    const endpoint_t *e=&p->service[svc];
    if(!prefs_url_ok(e->url) || !e->model[0] || !prefs_ascii(e->model) ||
       !*prefs_key(p,svc) || !prefs_ascii(prefs_key(p,svc))) return false;
    if(svc==SVC_CHAT && p->protocol==2 &&
       (e->model[strspn(e->model,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.")] ||
        !strcmp(e->model,".") || !strcmp(e->model,".."))) return false;
    return svc!=SVC_TTS || (*p->voice && prefs_ascii(p->voice));
}

// 反序列化时先证明每个串都在自己的数组内结束，才允许调用 strlen 等函数。
#define TERMINATED(s) (memchr((s),0,sizeof(s))!=NULL)
const char *prefs_validate(const preferences_t *p)
{
    if(!p || p->version!=PREF_VERSION || p->wifi>1 || p->open>1 || p->cloud>1 ||
       p->protocol>=PREF_PROTOCOLS || p->vision>1 || p->tts>1 || p->context>1 ||
       p->mirror>1 || p->volume>100 || p->gain>42 || p->gain%6 ||
       p->light<1 || p->light>5 || !TERMINATED(p->ssid) || !TERMINATED(p->password) ||
       !TERMINATED(p->voice)) return "配置数据无效";
    if(p->wifi && !*p->ssid) return "请选择 Wi-Fi 网络";
    if(p->wifi && !p->open && strlen(p->password)<8) return "密码至少需要 8 字节";
    if(p->open && *p->password) return "开放网络请清空密码";
    if(!prefs_ascii(p->voice)) return "请检查音色 ID";
    for(int i=0;i<SVC_COUNT;++i) {
        const endpoint_t *e=&p->service[i];
        if(!TERMINATED(e->url) || !TERMINATED(e->model) || !TERMINATED(e->key))
            return "服务字段过长";
        if((*e->url || *e->key) && !prefs_url_ok(e->url)) return "请检查 HTTPS 根地址";
        if(!prefs_ascii(e->model) || !prefs_ascii(e->key)) return "模型或密钥含空格等字符";
    }
    if(p->cloud && !p->wifi) return "请先启用 Wi-Fi";
    if(p->cloud && !prefs_ready(p,SVC_CHAT)) return "请填写对话模型与密钥";
    return NULL;
}
