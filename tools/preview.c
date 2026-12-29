// 同一份 UI 代码的主机测试。把模拟相机的色条作为测试输入，不依赖开发板。
#include "ui.h"
#include "panel.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
const uint8_t *font;
static uint16_t data[480*800+2], preview[VIEW_W*VIEW_H];
static ui_state_t s;

static void render(const char *name, const uint16_t *image);
static void save_picture(const char *name);
static void render(const char *name, const uint16_t *image)
{
    unsigned q,a;
    data[0] = data[480*800+1] = 0xcafe;
    ui_draw(data+1,&s,image,&q,&a);
    assert(data[0] == 0xcafe && data[480*800+1] == 0xcafe);
    assert(q && a);
    if (!name) {if (s.phase==RECORD) assert(q>1 && a>1); return;}
    save_picture(name);
}

static void save_picture(const char *name)
{
    FILE *file = fopen(name,"wb");
    assert(file);
    fprintf(file,"P6\n480 800\n255\n");
    for(int i=1;i<=480*800;i++) {
        uint16_t px = data[i];
        fputc((px>>11)*255/31,file);
        fputc(((px>>5)&63)*255/63,file);
        fputc((px&31)*255/31,file);
    }
    fclose(file);
}

// 用不对称的测试帧逐点检查：只左右翻转相机，界面、状态字和上下方向保持不变。
static void check_mirror(void)
{
    static uint16_t normal[480*800];
    assert(VIEW_W==352 && VIEW_H==264);
    assert(ui_hit(390,147)==NONE && ui_hit(390,221)==NONE && ui_hit(390,295)==NONE);
    for(int y=0;y<VIEW_H;y++) for(int x=0;x<VIEW_W;x++)
        preview[y*VIEW_W+x]=(uint16_t)((x<VIEW_W/2 ? 0xf800 : 0x001f) | ((y%64)<<5));
    s.mirror=false;
    render(NULL,preview);
    memcpy(normal,data+1,sizeof(normal));
    s.mirror=true;
    render(NULL,preview);
    for(int y=0;y<800;y++) for(int x=0;x<480;x++) {
        int px=x-64, py=y-72;
        if(px<0 || px>=VIEW_W || py<0 || py>=VIEW_H ||
           (x>=90 && x<192 && y>=82 && y<118)) {
            assert(data[1+y*480+x]==normal[y*480+x]);
        } else if((px>=19 && px<VIEW_W-19) || (py>=19 && py<VIEW_H-19)) {
            if(x>=74 && x<206 && y>=82 && y<118) continue;  // 跳过标识的圆角
            assert(normal[y*480+x]==preview[py*VIEW_W+px]);
            assert(data[1+y*480+x]==preview[py*VIEW_W+VIEW_W-1-px]);
        }
    }
}

// 设置界面的测试只使用虚构网络、测试令牌和合成图像。
static panel_t menu;
static panel_status_t status={.ip="192.0.2.8",.net="已联网",.online=true,
    .camera=true,.audio=true,.touch=true,.storage_ok=true,.frames=1234};

static void screen(const char *name)
{
    data[0]=data[480*800+1]=0xcafe;
    panel_draw(data+1,&menu,&status);
    assert(data[0]==0xcafe && data[480*800+1]==0xcafe);
    if(name) save_picture(name);
}

static void tap(int x,int y) { panel_press(&menu,x,y,&status); }
static void row(int i) { tap(220,panel_y(i)+35); }
static void ok(void) { tap(349,739); }

static void test_settings(void)
{
    preferences_t saved;
    prefs_defaults(&saved);
    assert(!prefs_validate(&saved) && !saved.wifi && !saved.cloud);
    assert(ui_hit(180,28)==OPEN_SETTINGS && ui_hit(302,32)==NONE);
    panel_open(&menu,&saved,false);
    screen("settings.ppm");
    row(0); assert(menu.page==PANEL_WIFI);
    row(1); assert(menu.job==JOB_SCAN);
    menu.job=JOB_IDLE;
    menu.ap_count=8;
    for(int i=0;i<8;i++) {
        snprintf(menu.ap[i].ssid,33,"RobotLab-2.4G-%02d",i+1);
        menu.ap[i].rssi=-35-i*6;
    }
    strcpy(menu.ap[1].ssid,"工作室无线网络");
    menu.ap[3].open=true;
    screen("scan.ppm");
    ok(); assert(menu.offset==6);
    ok(); row(1); assert(menu.page==PANEL_KEYBOARD && menu.field==EDIT_PASS);
    assert(!strcmp(menu.draft.ssid,"工作室无线网络") && menu.draft.wifi);
    assert(prefs_validate(&menu.draft));
    for(int i=0;i<8;i++) tap(21+KEY_W*i,260);
    screen("keyboard.ppm");
    ok(); assert(menu.page==PANEL_WIFI && !strcmp(menu.draft.password,"12345678"));
    assert(!prefs_validate(&menu.draft));
    screen("wifi.ppm");
    row(3); assert(!menu.edit[0]); ok();
    assert(!strcmp(menu.draft.password,"12345678"));
    row(3); tap(22,260); tap(386,550); ok();
    assert(!strcmp(menu.draft.password,"12345678"));
    panel_back(&menu); row(1);
    row(2); assert(menu.page==PANEL_KEYBOARD && menu.field==EDIT_TOKEN);
    for(int i=0;i<10;i++) tap(21+KEY_W*i,KEY_TOP+KEY_PITCH+10);
    ok();
    assert(prefs_ready(&menu.draft,SVC_CHAT) && prefs_ready(&menu.draft,SVC_STT));
    assert(prefs_key_source(&menu.draft,SVC_TTS)==SVC_CHAT);
    screen("models.ppm");
    row(6); assert(menu.page==PANEL_TEST && menu.job==JOB_IDLE);
    screen("confirm.ppm");
    ok(); assert(menu.job==JOB_TEST);
    menu.job=JOB_IDLE; panel_back(&menu);
    row(0); screen("providers.ppm");
    ok(); assert(menu.offset==6); row(1);
    assert(menu.draft.protocol==1 && !menu.draft.service[SVC_CHAT].key[0]);
    assert(!prefs_ready(&menu.draft,SVC_STT));
    row(0); row(1);
    assert(!strcmp(menu.draft.service[0].model,"deepseek-flash"));
    row(5); assert(!menu.draft.vision); row(5);
    panel_back(&menu); row(3); screen("voice.ppm");
    panel_back(&menu); row(4); screen("device.ppm");
    tap(408,panel_y(0)+25); tap(73,panel_y(1)+25); row(3);
    assert(menu.draft.volume==60 && menu.draft.gain==18 && !menu.draft.mirror);
    panel_back(&menu);row(5);screen("info.ppm");ok();
    assert(menu.page==PANEL_RESET && menu.job==JOB_IDLE);
    panel_back(&menu); panel_back(&menu);
    row(6); ok();
    assert(menu.job==JOB_IDLE && *menu.notice);
    panel_back(&menu); assert(menu.page==PANEL_DISCARD); ok();
    assert(menu.page==PANEL_HOME && !menu.draft.password[0] && !menu.edit[0]);
    panel_open(&menu,&saved,true);
    screen("quick.ppm");row(3);
    assert(menu.page==PANEL_SEND && menu.attach && menu.job==JOB_IDLE);
    ok(); assert(menu.job==JOB_ASK);
    panel_close(&menu);
    panel_open(&menu,&saved,true);
    row(5); assert(menu.attach);
    ok(); assert(menu.page==PANEL_KEYBOARD && menu.field==EDIT_ASK);
    tap(22,260); ok();
    assert(menu.page==PANEL_SEND && menu.attach && menu.job==JOB_IDLE);
    panel_back(&menu); row(1);
    assert(menu.page==PANEL_SEND && !menu.attach);
    status.online=false; ok();
    assert(menu.job==JOB_IDLE && *menu.notice);
    status.online=true;
    panel_close(&menu);
    panel_open(&menu,&saved,false);
    row(0); row(2); tap(22,260); ok(); row(4); row(0);
    assert(!menu.draft.wifi && menu.draft.open);
    row(0); ok();
    assert(menu.draft.wifi && !menu.draft.password[0] && menu.job==JOB_SAVE);
    panel_close(&menu);
    panel_open(&menu,&saved,false);
    row(0); row(2);
    bool covered[128]={0};
    covered[32]=true;
    for(int k=0;k<3;k++) {
        menu.symbols=k==2; menu.caps=k==1;
        for(int y=0;y<4;y++) for(int x=0;x<10;x++)
            covered[(unsigned char)panel_key(&menu,y,x)]=true;
    }
    for(int j=32;j<=126;j++) assert(covered[j]);
    for(int j=0;j<64;j++) tap(20,260);
    assert(strlen(menu.edit)==32);
    screen("symbols.ppm");
    tap(46,625); assert(!*menu.edit);
    strcpy(menu.edit,"测试"); tap(392,548); assert(!strcmp(menu.edit,"测"));
    panel_close(&menu);

    for(int i=0;i<SVC_COUNT;i++) for(int j=0;j<prefs_preset_count(i);j++) {
        preferences_t tmp=saved;
        prefs_use(&tmp,prefs_preset(i,j));
        assert(!prefs_validate(&tmp));
    }
    assert(!prefs_url_ok("http://example.org/v1"));
    assert(!prefs_url_ok("https://foo@bar.com"));
    assert(!prefs_url_ok("https://ex:65536"));
    assert(prefs_url_ok("https://test.invalid:8443/api/v1"));
    memset(&saved,'X',sizeof(saved)); assert(prefs_validate(&saved));
    puts("Settings checks passed");
}

int main(int argc, char **argv)
{
    assert(argc==2);
    FILE *f=fopen(argv[1],"rb");
    assert(f);
    fseek(f,0,SEEK_END);
    size_t n=ftell(f);
    rewind(f);
    uint8_t *buf=malloc(n);
    assert(buf && fread(buf,1,n,f)==n);
    fclose(f);
    font=buf;
    assert(n==4+146*(buf[0]+256*buf[1]));
    assert(ui_hit(240,725)==TALK && ui_hit(110,730)==VISION && ui_hit(377,710)==CLEAR);
    assert(ui_hit(120,475)==PAGE_Q && ui_hit(90,592)==PAGE_A && ui_hit(5,750)==NONE);
    assert(ui_hit(92,374)==LIGHT_DOWN && ui_hit(388,374)==LIGHT_UP);
    assert(ui_hit(126,374)==NONE && ui_hit(354,398)==NONE && ui_hit(240,365)==NONE);
    s.light=3;
    s.touch=s.audio=s.camera=true;
    check_mirror();
    render("local.ppm",NULL);
    s.net=ONLINE;
    s.cloud=s.voice_input=s.voice_output=true;
    s.vision=true;
    const uint16_t colors[]={0xffff,0xffc6,0x2edb,0x5eab,0xf237,0xeb09,0x335c};
    for (int y=0;y<VIEW_H;y++) for(int x=0;x<VIEW_W;x++) {
        uint16_t color=colors[x*7/VIEW_W];
        if (y>=VIEW_H*3/4 && y<VIEW_H*17/20) color=x*7/VIEW_W%2 ? 0x0841 : colors[6-x*7/VIEW_W];
        if (y>=VIEW_H*17/20) color=x<VIEW_W/5 ? 0x11ac : x<VIEW_W*9/20 ? 0xffff : x<VIEW_W*13/20 ? 0x3890 : 0x0841;
        preview[y*VIEW_W+x]=color;
    }
    strcpy(s.question,"照片里能看到哪些颜色？");
    strcpy(s.answer,"有白色、黄色、青色、绿色、品红色、红色和蓝色，共七条色带。");
    render("dialog.ppm",preview);
    memset(s.question,'W',sizeof(s.question)-1);
    memset(s.answer,'x',sizeof(s.answer)-1);
    s.phase=RECORD;
    s.seconds=8;
    render(NULL,preview);
    s.qpage=s.apage=1;
    render(NULL,preview);
    test_settings();
    free(buf);
    puts("UI OK");
}
