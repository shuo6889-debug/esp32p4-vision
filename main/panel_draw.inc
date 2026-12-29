// 从 ui.c 引入，所有文字均由固件自身的 24 像素点阵绘制。
// 有外部来源的 SSID、URL 和模型名按完整 UTF-8 字符裁剪，不挤压右边按钮。
static void limited(int x, int y, int width, const char *s, uint16_t color)
{
    bool ellipsis=measure(s)>width;
    if(ellipsis) width-=36;
    while(*s) {
        uint32_t ch=next_char(&s);
        int w=ch<128 ? 12 : 24;
        if(w>width) break;
        glyph(x,y,ch,color);
        x+=w; width-=w;
    }
    if(ellipsis) label(x,y,"...",MUTED);
}

static void panel_button(int x,int y,int w,int h,const char *str,uint16_t bg,uint16_t fg)
{
    box(x,y,w,h,15,bg);
    center(x+w/2,y+(h-24)/2,str,fg);
}

static void panel_header(const panel_t *p, const char *title)
{
    panel_button(14,12,106,56,"< 返回",CARD,WHITE);
    center(240,28,title,WHITE);
    if(p->dirty) center(406,28,"未保存",AMBER);
    box(19,77,442,2,0,EDGE);
}

static void panel_footer(const panel_t *p, const char *tip,const char *a,const char *b,bool dangerous)
{
    const char *msg=*p->notice ? p->notice : tip;
    if(measure(msg)<=444) center(240,659,msg,*p->notice ? AMBER : MUTED);
    else limited(18,659,444,msg,*p->notice ? AMBER : MUTED);
    panel_button(18,FOOT_TOP,160,FOOT_H,a,CARD,WHITE);
    panel_button(192,FOOT_TOP,270,FOOT_H,b,dangerous ? AMBER : MINT,BG);
}

static void cell(int row, const char *title, const char *desc, const char *badge, uint16_t color)
{
    int y=panel_y(row);
    box(18,y,444,ROW_H,16,CARD);
    int available=badge && *badge ? 369-measure(badge) : 390;
    if(desc && *desc) {
        limited(35,y+8,available,title,WHITE);
        limited(35,y+39,available,desc,MUTED);
    } else limited(35,y+23,available,title,WHITE);
    if(badge && *badge) {
        int len=measure(badge)+26;
        panel_button(442-len,y+15,len,40,badge,BG,color);
    } else label(431,y+23,">",MUTED);
}

static void pair_row(int row,const char *title,const char *value,uint16_t color)
{
    int y=panel_y(row);
    box(18,y,444,ROW_H,16,CARD);
    label(35,y+23,title,MUTED);
    int width=measure(value);
    limited(width>248 ? 196 : 444-width,y+23,248,value,color);
}

static void switch_row(int row,const char *title,bool on)
{
    int y=panel_y(row);
    box(18,y,444,ROW_H,16,CARD);
    label(35,y+23,title,WHITE);
    int x=366;
    box(x,y+15,76,40,19,on ? MINT : EDGE);
    box(x+(on?40:5),y+20,30,30,15,on ? BG : WHITE);
    label(324,y+23,on ? "开" : "关",on ? MINT : MUTED);
}

static void adjust(int row,const char *title,int val,const char *unit)
{
    char number[30];
    int y=panel_y(row);
    snprintf(number,sizeof(number),"%d%s",val,unit);
    box(18,y,444,ROW_H,16,CARD);
    panel_button(25,y+7,72,56,"-",BG,MINT);
    panel_button(383,y+7,72,56,"+",BG,MINT);
    label(111,y+23,title,WHITE);
    label(367-measure(number),y+23,number,MINT);
}

static void draw_keys(const panel_t *p)
{
    bool secret=p->field==EDIT_PASS || p->field==EDIT_TOKEN;
    panel_header(p,panel_edit_title(p->field));
    char length[28];
    size_t n=strlen(p->edit);
    snprintf(length,sizeof(length),"%u / %u",(unsigned)n,(unsigned)panel_limit(p->field));
    label(457-measure(length),98,length,MUTED);
    label(24,98,secret && !p->typed ? "留空保留原值" : "已输入字节",MUTED);
    box(18,134,444,98,16,CARD);
    const char *s=p->edit;
    char stars[36];
    if(secret && !p->reveal && n) {
        size_t k=n>32 ? 32 : n;
        memset(stars,'*',k); stars[k]=0; s=stars;
    }
    if(!n) limited(34,171,410,p->typed ? "已清空" : "点下方键盘输入",MUTED);
    else {
        // 保持光标附近内容可见，长地址与密钥显示末尾两行。
        const char *start=s;
        int width=measure(s);
        while(width>780) width-=next_char(&start)<128 ? 12 : 24;
        int x=34,y=153;
        while(*start) {
            uint32_t cp=next_char(&start);
            int w=cp<128?12:24;
            if(x+w>442) {x=34; y+=35;}
            glyph(x,y,cp,WHITE);
            x+=w;
        }
        box(x+1,y,2,25,0,MINT);
    }
    for(int row=0;row<4;row++) for(int col=0;col<10;col++) {
        char k[]={panel_key(p,row,col),0};
        panel_button(10+col*KEY_W,KEY_TOP+row*KEY_PITCH,43,KEY_H,k,CARD,WHITE);
    }
    panel_button(10,531,107,63,p->symbols ? "字母" : "符号",EDGE,WHITE);
    panel_button(125,531,107,63,p->caps ? "小写" : "大写",p->caps ? MINT : EDGE,p->caps ? BG : WHITE);
    panel_button(240,531,107,63,"空格",EDGE,WHITE);
    panel_button(355,531,115,63,"退格",EDGE,WHITE);
    panel_button(18,603,153,50,"清空",CARD,AMBER);
    if(secret) panel_button(189,603,273,50,p->reveal ? "隐藏新输入" : "显示新输入",CARD,MINT);
    panel_footer(p,p->field==EDIT_TOKEN ? "长密钥也可用电脑配置" :
                 p->field==EDIT_URL ? "请输入根地址，不含接口名" :
                 p->field==EDIT_WIFI ? "中文网络请优先使用扫描" :
                 "支持大小写、数字和符号","取消","确定",false);
}

static void draw_list(const panel_t *p)
{
    const bool scan=p->page==PANEL_SCAN;
    int count=scan ? (int)p->ap_count : prefs_preset_count(p->service);
    panel_header(p,scan ? "附近网络" : "选择平台");
    for(int i=0;i<PER_PAGE && p->offset+i<count;i++) {
        if(scan) {
            const nearby_ap_t *ap=&p->ap[p->offset+i];
            char desc[64];
            snprintf(desc,sizeof(desc),"%s    %d dBm",ap->open ? "开放网络" : "需要密码",ap->rssi);
            cell(i,ap->ssid,desc,NULL,0);
        } else {
            const preset_t *opt=prefs_preset(p->service,p->offset+i);
            cell(i,opt->name,*opt->model ? opt->model : *opt->url ? "填写模型或接入点 ID" :
                 "自定义 HTTPS 地址和模型",NULL,0);
        }
    }
    if(scan) {
        if(!count && !p->job) center(240,300,"没有发现可用的网络",MUTED);
        cell(6,"重新扫描",NULL,"2.4 GHz",MINT);
    }
    char tip[64];
    snprintf(tip,sizeof(tip),"第 %d / %d 页",p->offset/PER_PAGE+1,count ? (count+PER_PAGE-1)/PER_PAGE : 1);
    panel_footer(p,tip,"返回",count>PER_PAGE ? (p->offset+PER_PAGE<count ? "下一页" : "第一页") : "返回上级",false);
}

static void draw_model(const panel_t *p)
{
    const preferences_t *d=&p->draft;
    int svc=p->service;
    int owner=prefs_key_source(d,svc);
    const endpoint_t *e=&d->service[svc];
    const char *state=owner<0 ? "未填写" : owner==svc ? "已填写" : owner==0 ? "沿用对话" : "沿用识别";
    panel_header(p,svc==SVC_CHAT ? "对话模型" : svc==SVC_STT ? "语音识别" : "语音合成");
    cell(0,"服务平台",NULL,prefs_name(d,svc),MINT);
    cell(1,"模型 ID",e->model[0] ? e->model : "点此填写模型名称",NULL,0);
    cell(2,"API Key",NULL,state,owner>=0 ? MINT : AMBER);
    cell(3,"HTTPS 根地址",e->url[0] ? e->url : "点此填写服务地址",NULL,0);
    if(svc==SVC_CHAT) {
        cell(4,"接口协议",NULL,prefs_protocols[d->protocol],BLUE);
        switch_row(5,"模型支持图片",d->vision);
        cell(6,"测试对话接口",NULL,"需确认",AMBER);
    } else if(svc==SVC_TTS) {
        cell(4,"音色 ID",*d->voice ? d->voice : "点此填写音色",NULL,0);
        switch_row(5,"语音播报",d->tts);
        center(240,579,"24 kHz 单声道 PCM",MUTED);
    } else {
        center(240,430,"上传 16 kHz 单声道 WAV",MUTED);
        center(240,481,"/audio/transcriptions",BLUE);
        center(240,543,"未配置时可用快捷提问",MUTED);
    }
    panel_footer(p,svc==SVC_CHAT ? "切换地址后请重新核对密钥" : "相同根地址可共用密钥",
                 "返回设置","保存并应用",false);
}

static void draw_confirmation(const panel_t *p)
{
    bool discard=p->page==PANEL_DISCARD, reset=p->page==PANEL_RESET, send=p->page==PANEL_SEND;
    const char *title=reset ? "恢复默认" : discard ? "退出设置" : send ? "确认提问" : "测试接口";
    panel_header(p,title);
    box(18,153,444,402,24,CARD);
    center(240,190,reset ? "清除已保存的配置？" : discard ? "放弃本次更改？" :
           send ? "即将发送给对话模型" : "发送一条测试消息？",WHITE);
    if(reset || discard) {
        center(240,294,reset ? "会清空 Wi-Fi 和所有密钥" : "当前草稿将被丢弃",AMBER);
        center(240,347,reset ? "音量与画面将恢复默认" : "原有设置保持不变",MUTED);
    } else {
        const endpoint_t *e=&p->draft.service[SVC_CHAT];
        limited(36,255,408,e->url,BLUE);
        limited(36,300,408,e->model,MUTED);
        if(send) {
            limited(36,366,408,p->query,WHITE);
            center(240,443,p->attach ? "将拍摄并发送一张照片" : "本轮不附图",p->attach ? AMBER : MINT);
            if(p->draft.tts && p->draft.volume && prefs_ready(&p->draft,SVC_TTS))
                center(240,495,"已配置语音播报",MUTED);
        } else {
            center(240,391,"不发送照片、录音或历史",MINT);
            center(240,444,"使用当前填写的密钥",MUTED);
        }
    }
    panel_footer(p,reset ? "确认后立即生效" : discard ? "取消可继续修改" : "网络请求可能产生费用","取消",
                 reset ? "确认清除" : discard ? "放弃更改" : send ? "发送问题" : "确认测试",true);
}

void panel_draw(uint16_t *fb,const panel_t *p,const panel_status_t *sys)
{
    dst=fb;
    box(0,0,W,H,0,BG);
    const preferences_t *d=&p->draft;
    if(p->job!=JOB_IDLE) {
        eyes(215,262,MINT);
        center(240,345,p->job==JOB_SCAN ? "正在扫描附近网络" :
               p->job==JOB_TEST ? "正在测试对话模型" :
               p->job==JOB_ASK ? "正在准备提问" : "正在保存设置",WHITE);
        center(240,403,p->job==JOB_SCAN ? "首次连接 C6 需要几秒" : "请稍候",MUTED);
        return;
    }
    switch(p->page) {
    case PANEL_ROOT: {
        panel_header(p,"设置");
        cell(0,"Wi-Fi 网络",NULL,d->wifi ? sys->net : "未启用",d->wifi ? MINT : MUTED);
        const char *names[]={"对话模型","语音识别","语音合成"};
        for(int i=0;i<3;i++) {
            bool off=i==SVC_TTS && !d->tts;
            bool ready=prefs_ready(d,i);
            cell(i+1,names[i],prefs_name(d,i),off ? "已关闭" : ready ? "已配置" : "待配置",
                 off ? MUTED : ready ? MINT : AMBER);
        }
        cell(4,"声音与画面","音量、麦克风、亮度、镜像",NULL,0);
        cell(5,"设备状态","联网、外设与恢复默认",NULL,0);
        switch_row(6,"云端对话",d->cloud);
        panel_footer(p,!sys->storage_ok ? "存储异常，请检查配置分区" :
                     d->cloud ? "保存后可向模型发送问题" : "关闭时仅在本机录放","退出","保存并应用",false);
        return;
    }
    case PANEL_WIFI:
        panel_header(p,"Wi-Fi");
        switch_row(0,"启用 Wi-Fi",d->wifi);
        cell(1,"扫描附近网络",NULL,"2.4 GHz",MINT);
        cell(2,"网络名称",*d->ssid ? d->ssid : "点此手动输入隐藏网络",NULL,0);
        cell(3,"网络密码",NULL,*d->password ? "已填写" : d->open ? "无需密码" : "未填写",MUTED);
        switch_row(4,"开放网络",d->open);
        cell(5,"忘记当前网络",NULL,"保存后生效",AMBER);
        pair_row(6,sys->ip[0] ? "当前 IP" : "实际状态",sys->ip[0] ? sys->ip : sys->net,BLUE);
        panel_footer(p,"扫描会短暂断开当前网络","返回设置","保存并应用",false);
        return;
    case PANEL_MODEL: draw_model(p); return;
    case PANEL_SCAN: case PANEL_PROVIDERS: draw_list(p); return;
    case PANEL_DEVICE:
        panel_header(p,"声音与画面");
        adjust(0,"播放音量",d->volume,"%");
        adjust(1,"麦克增益",d->gain," dB");
        adjust(2,"相机亮度",d->light,"/5");
        switch_row(3,"预览左右镜像",d->mirror);
        switch_row(4,"保留两轮上下文",d->context);
        cell(5,"恢复声音与画面默认值",NULL,NULL,0);
        panel_footer(p,"镜像只影响屏幕预览","返回设置","保存并应用",false);
        return;
    case PANEL_INFO: {
        panel_header(p,"设备状态");
        char frames[40];
        snprintf(frames,sizeof(frames),"%u / %u",sys->frames,sys->errors);
        pair_row(0,"设备","P4  ·  IDF 6.1",BLUE);
        pair_row(1,"Wi-Fi",sys->net,sys->online ? MINT : AMBER);
        pair_row(2,"当前 IP",*sys->ip ? sys->ip : "未获取",WHITE);
        pair_row(3,"OV5647 相机",sys->camera ? "已就绪" : "未就绪",sys->camera ? MINT : AMBER);
        pair_row(4,"预览帧 / 错误",frames,sys->errors ? AMBER : MINT);
        pair_row(5,"ES8311 音频",sys->audio ? "已就绪" : "未就绪",sys->audio ? MINT : AMBER);
        pair_row(6,"屏幕触摸",sys->touch ? "已就绪" : "未就绪",sys->touch ? MINT : AMBER);
        panel_footer(p,sys->storage_ok ? "配置保存在本机明文分区" : "配置分区异常","返回设置","恢复默认",true);
        return;
    }
    case PANEL_KEYBOARD: draw_keys(p); return;
    case PANEL_QUICK:
        panel_header(p,"快捷提问");
        cell(0,"介绍一下你自己",NULL,"文字",BLUE);
        cell(1,"讲一个笑话",NULL,"文字",BLUE);
        cell(2,"描述眼前的画面",NULL,"附图",AMBER);
        cell(3,"读出照片里的文字",NULL,"附图",AMBER);
        cell(4,"识别电子元件",NULL,"附图",AMBER);
        switch_row(5,"手动输入时附图",p->attach);
        panel_footer(p,"确认发送后才调用模型","返回","输入问题",false);
        return;
    default: draw_confirmation(p); return;
    }
}
