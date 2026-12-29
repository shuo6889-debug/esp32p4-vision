#include "panel.h"
#include <stdio.h>
#include <string.h>

void panel_note(panel_t *p, const char *msg)
{
    snprintf(p->notice,sizeof(p->notice),"%s",msg ? msg : "");
}

static void page(panel_t *p, panel_page_t next)
{
    p->page=next;
    p->notice[0]=0;
    p->offset=0;
}

void panel_close(panel_t *p)
{
    prefs_wipe(p,sizeof(*p));
}

void panel_open(panel_t *p, const preferences_t *saved, bool quick)
{
    panel_close(p);
    p->draft=*saved;
    page(p,quick ? PANEL_QUICK : PANEL_ROOT);
}

void panel_scan(panel_t *p)
{
    if(p->job!=JOB_IDLE) return;
    p->ap_count=0;
    page(p,PANEL_SCAN);
    p->job=JOB_SCAN;
}

void panel_back(panel_t *p)
{
    if(p->job!=JOB_IDLE) return;
    switch(p->page) {
    case PANEL_HOME: break;
    case PANEL_ROOT:
        if(p->dirty) page(p,PANEL_DISCARD); else panel_close(p);
        break;
    case PANEL_SCAN: page(p,PANEL_WIFI); break;
    case PANEL_PROVIDERS: case PANEL_TEST: page(p,PANEL_MODEL); break;
    case PANEL_RESET: page(p,PANEL_INFO); break;
    case PANEL_DISCARD: page(p,PANEL_ROOT); break;
    case PANEL_KEYBOARD:
        prefs_wipe(p->edit,sizeof(p->edit));
        p->reveal=false;
        page(p,p->from);
        break;
    case PANEL_SEND: page(p,PANEL_QUICK); break;
    case PANEL_QUICK: panel_close(p); break;
    default: page(p,PANEL_ROOT); break;
    }
}

const char *panel_edit_title(edit_field_t id)
{
    static const char *const labels[]={"网络名称","Wi-Fi 密码","HTTPS 根地址","模型 ID","API Key","音色 ID","文字提问"};
    return labels[id];
}

size_t panel_limit(edit_field_t id)
{
    static const size_t max[]={32,63,PREF_URL-1,PREF_ID-1,PREF_KEY-1,PREF_ID-1,160};
    return max[id];
}

static char *destination(panel_t *p)
{
    endpoint_t *s=&p->draft.service[p->service];
    switch(p->field) {
    case EDIT_WIFI: return p->draft.ssid;
    case EDIT_PASS: return p->draft.password;
    case EDIT_URL: return s->url;
    case EDIT_MODEL: return s->model;
    case EDIT_TOKEN: return s->key;
    case EDIT_VOICE: return p->draft.voice;
    default: return p->query;
    }
}

static void edit(panel_t *p, edit_field_t field)
{
    p->from=p->page;
    page(p,PANEL_KEYBOARD);
    p->field=field;
    p->caps=p->symbols=p->reveal=p->typed=false;
    prefs_wipe(p->edit,sizeof(p->edit));
    // 已有密码与密钥从不回填或显示，输入新值才替换。点清空再确定可删除。
    if(field!=EDIT_TOKEN && field!=EDIT_PASS) {
        snprintf(p->edit,sizeof(p->edit),"%s",destination(p));
        if(field==EDIT_URL && !p->edit[0]) strcpy(p->edit,"https://");
    }
}

static void request_save(panel_t *p)
{
    const char *why=prefs_validate(&p->draft);
    if(why) { panel_note(p,why); return; }
    p->job=JOB_SAVE;
}

static void choose_wifi(preferences_t *d, const char *name, bool open)
{
    if(strcmp(d->ssid,name) || open) prefs_wipe(d->password,sizeof(d->password));
    memset(d->ssid,0,sizeof(d->ssid));
    snprintf(d->ssid,sizeof(d->ssid),"%s",name);
    d->open=open;
    d->wifi=1;
}

static void commit_edit(panel_t *p)
{
    preferences_t *d=&p->draft;
    char *out=destination(p);
    if((p->field==EDIT_PASS || p->field==EDIT_TOKEN) && !p->typed) { panel_back(p); return; }
    if(p->field==EDIT_URL) {
        size_t n=strlen(p->edit);
        if(n>8 && p->edit[n-1]=='/') p->edit[n-1]=0;
        if(!prefs_url_ok(p->edit)) { panel_note(p,"只支持 HTTPS 根地址"); return; }
    }
    if(p->field==EDIT_ASK) {
        if(!*p->edit || strspn(p->edit," ")==strlen(p->edit)) { panel_note(p,"请先输入问题"); return; }
        memcpy(out,p->edit,strlen(p->edit)+1);
        panel_back(p);
        page(p,PANEL_SEND);
        return;
    }
    if(p->field==EDIT_WIFI && !*p->edit) { panel_note(p,"网络名称不能为空"); return; }
    if(p->field==EDIT_PASS && *p->edit && strlen(p->edit)<8) {
        panel_note(p,"密码至少需要 8 字节"); return;
    }
    if(p->field!=EDIT_WIFI && p->field!=EDIT_PASS && !prefs_ascii(p->edit)) {
        panel_note(p,"请去掉空格和控制字符"); return;
    }
    const bool changed=strcmp(out,p->edit)!=0;
    if(changed) {
        if(p->field==EDIT_URL) prefs_wipe(d->service[p->service].key,PREF_KEY);
        if(p->field==EDIT_WIFI) choose_wifi(d,p->edit,false);
        else {
            prefs_wipe(out,panel_limit(p->field)+1);
            memcpy(out,p->edit,strlen(p->edit)+1);
        }
        if(p->field==EDIT_PASS) d->open=0;
        p->dirty=true;
    }
    panel_back(p);
    if(changed && p->field==EDIT_URL) panel_note(p,"地址已变更，请核对密钥");
    if(changed && p->field==EDIT_WIFI) panel_note(p,"请输入新网络的密码");
}

char panel_key(const panel_t *p, int row, int col)
{
    static const char *const alpha[]={"1234567890","qwertyuiop","asdfghjkl-","zxcvbnm_./"};
    static const char *const special[]={"!\"#$%&'()*","+,-./:;<=>","?@[\\]^_{|}","~" "\x60" "01234567"};
    if((unsigned)row>3 || (unsigned)col>9) return 0;
    char c=(p->symbols ? special : alpha)[row][col];
    return p->caps && c>='a' && c<='z' ? (char)(c-'a'+'A') : c;
}

static void key_press(panel_t *p, int x, int y)
{
    char c=0;
    size_t n=strlen(p->edit);
    if(y>=KEY_TOP && y<KEY_TOP+4*KEY_PITCH && x>=10 && x<470) {
        if((y-KEY_TOP)%KEY_PITCH<KEY_H && (x-10)%KEY_W<43)
            c=panel_key(p,(y-KEY_TOP)/KEY_PITCH,(x-10)/KEY_W);
    } else if(y>=531 && y<594) {
        if(x>=10 && x<117) p->symbols=!p->symbols;
        else if(x>=125 && x<232) p->caps=!p->caps;
        else if(x>=240 && x<347) c=' ';
        else if(x>=355 && x<470 && n) {
            // 删除整个 UTF-8 字符，扫描得到的中文 SSID 不会被截掉半个字。
            size_t at=n-1;
            while(at>0 && ((unsigned char)p->edit[at]&0xc0)==0x80) --at;
            prefs_wipe(p->edit+at,n-at);
            // 密码、密钥退格到空时保留旧值。只有“清空”再确认才删除已有秘密。
            p->typed=at!=0 || (p->field!=EDIT_PASS && p->field!=EDIT_TOKEN);
        }
    } else if(y>=603 && y<653) {
        if(x>=18 && x<171) { prefs_wipe(p->edit,sizeof(p->edit)); p->typed=true; }
        else if(x>=189 && x<462 && (p->field==EDIT_TOKEN || p->field==EDIT_PASS)) p->reveal=!p->reveal;
    }
    if(c) {
        if(n>=panel_limit(p->field)) { panel_note(p,"已达到长度上限"); return; }
        p->edit[n]=c; p->edit[n+1]=0; p->typed=true;
    }
}

static void quick(panel_t *p, int row, const panel_status_t *sys)
{
    static const char *const qs[]={
        "请简短介绍一下你自己。","请给我讲个简短的笑话。",
        "请描述这张照片里有什么。","请读出照片里的文字。","请识别图中的电子元件并说明用途。"
    };
    if(row<0 || row>4) return;
    p->attach=row>=2 && row<=4;
    if(p->attach && (!p->draft.vision || !sys->camera)) {
        panel_note(p,"需要可用相机和视觉模型"); return;
    }
    snprintf(p->query,sizeof(p->query),"%s",qs[row]);
    page(p,PANEL_SEND);
}

static void foot(panel_t *p, bool right, const panel_status_t *sys)
{
    if(!right) { panel_back(p); return; }
    switch(p->page) {
    case PANEL_HOME: break;
    case PANEL_KEYBOARD: commit_edit(p); break;
    case PANEL_DISCARD: panel_close(p); break;
    case PANEL_RESET:
        prefs_defaults(&p->draft); p->dirty=true;
        page(p,PANEL_ROOT); request_save(p); break;
    case PANEL_PROVIDERS: case PANEL_SCAN: {
        int n=p->page==PANEL_SCAN ? (int)p->ap_count : prefs_preset_count(p->service);
        if(n<=PER_PAGE) { panel_back(p); break; }
        p->offset=p->offset+PER_PAGE<n ? p->offset+PER_PAGE : 0;
        break;
    }
    case PANEL_TEST:
        if(!sys->online) { panel_note(p,"请先保存网络并等待校时"); return; }
        if(!prefs_ready(&p->draft,SVC_CHAT)) { panel_note(p,"请检查地址、模型和密钥"); return; }
        p->job=JOB_TEST; break;
    case PANEL_SEND:
        if(!sys->online) { panel_note(p,"请先联网并等待校时"); return; }
        p->job=JOB_ASK; break;
    case PANEL_QUICK:
        if(p->attach && (!p->draft.vision || !sys->camera)) {
            panel_note(p,"需要可用相机和视觉模型"); return;
        }
        edit(p,EDIT_ASK);
        break;
    case PANEL_INFO: page(p,PANEL_RESET); break;
    default: request_save(p); break;
    }
}

static void device(panel_t *p, int row, int x)
{
    preferences_t *d=&p->draft;
    int sign=x<98 ? -1 : x>=382 ? 1 : 0;
    if(row<=2 && !sign) return;
    int v;
    switch(row) {
    case 0:
        v=d->volume+sign*5; d->volume=v<0 ? 0 : v>100 ? 100 : v;
        break;
    case 1:
        v=d->gain+sign*6; d->gain=v<0 ? 0 : v>42 ? 42 : v;
        break;
    case 2:
        v=d->light+sign; d->light=v<1 ? 1 : v>5 ? 5 : v;
        break;
    case 3: d->mirror^=1; break;
    case 4: d->context^=1; break;
    case 5: d->volume=55; d->gain=24; d->light=3; d->mirror=1; break;
    default: return;
    }
    p->dirty=true;
}

void panel_press(panel_t *p, int x, int y, const panel_status_t *sys)
{
    if(p->job!=JOB_IDLE || p->page==PANEL_HOME || x<0 || x>=480 || y<0 || y>=800) return;
    p->notice[0]=0;
    if(y>=10 && y<72 && x>=14 && x<120) { panel_back(p); return; }
    if(y>=FOOT_TOP && y<FOOT_TOP+FOOT_H) {
        if(x>=18 && x<178) foot(p,false,sys);
        if(x>=192 && x<462) foot(p,true,sys);
        return;
    }
    if(p->page==PANEL_KEYBOARD) { key_press(p,x,y); return; }
    if(x<18 || x>=462 || y<ROW0 || (y-ROW0)%ROW_PITCH>=ROW_H) return;
    int row=(y-ROW0)/ROW_PITCH;
    if(row>6) return;
    preferences_t *d=&p->draft;
    switch(p->page) {
    case PANEL_ROOT:
        if(row==0) page(p,PANEL_WIFI);
        else if(row<=3) { p->service=row-1; page(p,PANEL_MODEL); }
        else if(row==4) page(p,PANEL_DEVICE);
        else if(row==5) page(p,PANEL_INFO);
        else { d->cloud^=1; p->dirty=true; }
        break;
    case PANEL_WIFI:
        if(row==0) { d->wifi^=1; if(!d->wifi) d->cloud=0; p->dirty=true; }
        else if(row==1) panel_scan(p);
        else if(row==2) edit(p,EDIT_WIFI);
        else if(row==3) edit(p,EDIT_PASS);
        else if(row==4) {
            d->open^=1;
            if(d->open) prefs_wipe(d->password,sizeof(d->password));
            p->dirty=true;
        } else if(row==5) {
            prefs_wipe(d->password,sizeof(d->password));
            prefs_wipe(d->ssid,sizeof(d->ssid));
            d->cloud=d->wifi=d->open=0;
            p->dirty=true;
            panel_note(p,"保存后忘记该网络");
        }
        break;
    case PANEL_SCAN:
        if(row==6) panel_scan(p);
        else if(p->offset+row<(int)p->ap_count) {
            const nearby_ap_t *ap=&p->ap[p->offset+row];
            choose_wifi(d,ap->ssid,ap->open);
            p->dirty=true;
            page(p,PANEL_WIFI);
            if(!ap->open && !*d->password) edit(p,EDIT_PASS);
        }
        break;
    case PANEL_MODEL:
        if(row==0) page(p,PANEL_PROVIDERS);
        else if(row==1) edit(p,EDIT_MODEL);
        else if(row==2) edit(p,EDIT_TOKEN);
        else if(row==3) edit(p,EDIT_URL);
        else if(p->service==SVC_CHAT) {
            if(row==4) { d->protocol=(d->protocol+1)%PREF_PROTOCOLS; p->dirty=true; }
            else if(row==5) { d->vision^=1; p->dirty=true; }
            else if(row==6) page(p,PANEL_TEST);
        } else if(p->service==SVC_TTS) {
            if(row==4) edit(p,EDIT_VOICE);
            else if(row==5) { d->tts^=1; p->dirty=true; }
        }
        break;
    case PANEL_PROVIDERS:
        if(row<PER_PAGE) {
            const preset_t *opt=prefs_preset(p->service,p->offset+row);
            if(opt) {
                prefs_use(d,opt); p->dirty=true;
                page(p,PANEL_MODEL);
                if(!*opt->url) panel_note(p,"请填写地址、模型和密钥");
                else if(!*opt->model) panel_note(p,"请填写模型或接入点 ID");
                else if(!*prefs_key(d,p->service)) panel_note(p,"请填写当前平台的密钥");
            }
        }
        break;
    case PANEL_DEVICE: device(p,row,x); break;
    case PANEL_QUICK:
        if(row==5) {
            if(!p->attach && (!d->vision || !sys->camera)) panel_note(p,"需要可用相机和视觉模型");
            else p->attach=!p->attach;
        } else quick(p,row,sys);
        break;
    default: break;
    }
}
