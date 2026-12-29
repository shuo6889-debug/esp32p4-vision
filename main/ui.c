// 纯 RGB565 绘制接口，既可在 P4 上工作，也可用主机测试程序生成界面预览。
#include "ui.h"
#include "panel.h"
#include <stdio.h>
#include <string.h>

#define RGB(r,g,b) (uint16_t)((((r)>>3)<<11) | (((g)>>2)<<5) | ((b)>>3))
#define BG     RGB(10,20,34)
#define CARD   RGB(23,38,56)
#define EDGE   RGB(42,64,82)
#define WHITE  RGB(239,247,253)
#define MUTED  RGB(166,191,209)
#define MINT   RGB(84,231,192)
#define AMBER  RGB(255,189,105)
#define BLUE   RGB(136,194,255)
#define W 480
#define H 800

#ifdef HOST_PREVIEW
extern const uint8_t *font;
#else
extern const uint8_t font[] asm("_binary_glyphs_bin_start");
#endif
static uint16_t *dst;

static uint16_t mix(uint16_t a, uint16_t b, int t)
{
    int r = ((a >> 11) * (3-t) + (b >> 11) * t) / 3;
    int g = (((a >> 5) & 63) * (3-t) + ((b >> 5) & 63) * t) / 3;
    int bl = ((a & 31) * (3-t) + (b & 31) * t) / 3;
    return (r << 11) | (g << 5) | bl;
}

// 每行仅计算一次切角。所有矩形都限制在画布内。
static int cut(int i, int h, int r)
{
    int dy = i < h/2 ? r-i-1 : r-(h-i);
    if (dy <= 0) return 0;
    int dx = r;
    while (dx*dx + dy*dy > r*r) --dx;
    return r-dx;
}

static void box(int x, int y, int w, int h, int r, uint16_t color)
{
    if (x < 0 || y < 0 || x+w > W || y+h > H) return;
    for (int i = 0; i < h; ++i) {
        int margin = cut(i, h, r);
        uint16_t *p = dst + (y+i)*W + x;
        for (int j = margin; j < w-margin; j++) p[j] = color;
    }
}

static uint32_t next_char(const char **str)
{
    const uint8_t *p = (const uint8_t *)*str;
    unsigned c = *p++;
    int n = c < 128 ? 0 : c < 0xc2 ? -1 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : c <= 0xf4 ? 3 : -1;
    if (n < 0) c = '?';
    if (n > 0) c &= (1u << (6-n))-1;
    while (n-- > 0) {
        if ((*p & 0xc0) != 0x80) { c = '?'; break; }
        c = (c<<6) | (*p++ & 63);
    }
    *str = (const char *)p;
    return c;
}

static unsigned code_at(unsigned i)
{
    return font[4+2*i] | (font[5+2*i]<<8);
}

static void glyph(int x, int y, unsigned cp, uint16_t color)
{
    int width = cp < 128 ? 12 : 24;
    if (x < 0 || y < 0 || x+width > W || y+24 > H || cp <= 32) return;
    unsigned count = font[0] | (font[1]<<8);
    unsigned lo = 0, hi = count;
    while (lo < hi) {
        unsigned mid = (lo + hi) >> 1;
        if (code_at(mid) < cp) lo = mid + 1;
        else hi = mid;
    }
    if (lo == count || code_at(lo) != cp) lo = '?' - 32;
    const uint8_t *bitmap = font + 4 + 2 * count + lo * 144;
    for (int i = 0; i < 24; i++) {
        uint16_t *line = dst + (y+i)*W + x;
        for (int j = 0; j < width; ++j) {
            unsigned a = (bitmap[i*6+j/4] >> (6-2*(j%4))) & 3;
            if (a) line[j] = a == 3 ? color : mix(line[j], color, a);
        }
    }
}

static int measure(const char *s)
{
    int w = 0;
    while (*s) w += next_char(&s) < 128 ? 12 : 24;
    return w;
}

static void label(int x, int y, const char *s, uint16_t color)
{
    while (*s) {
        unsigned cp = next_char(&s);
        glyph(x, y, cp, color);
        x += cp < 128 ? 12 : 24;
    }
}

static void center(int cx, int y, const char *s, uint16_t color)
{
    label(cx - measure(s)/2, y, s, color);
}

// 每块文字都按 UTF-8 字符宽度分页。长回答可以点卡片逐页阅读。
static bool punctuation(unsigned c)
{
    return c == 0x3002 || c == 0x3001 || c == 0xff0c || c == 0xff01 ||
           c == 0xff1f || c == 0xff1b || c == 0xff1a || c == 0xff09 ||
           c == 0x201d || c == 0x300b || c == '.' || c == ',' || c == '?';
}

static unsigned paragraph(const char *s, int y, int rows, unsigned page, uint16_t color)
{
    int x = 0;
    unsigned line = 0;
    while (*s) {
        unsigned c = next_char(&s);
        if (c == '\r') continue;
        if (c == '\n') {
            if (*s) { line++; x = 0; }
            continue;
        }
        int w = c < 128 ? 12 : 24;
        const char *look = s;
        unsigned after = *look ? next_char(&look) : 0;
        int extra = punctuation(after) ? (after < 128 ? 12 : 24) : 0;
        if (x+w+extra > 384) { line++; x = 0; }
        if (line / rows == page) glyph(62+x, y+(line%rows)*29, c, color);
        x += w;
    }
    unsigned pages = line / rows + 1;
    if (pages > 1) {
        // 右侧竖向进度条标出当前页，页数在屏幕底部显示。
        int h = rows*29-6;
        box(451, y, 3, h, 1, EDGE);
        int knob = h/(int)pages;
        if (knob < 4) knob = 4;
        box(451, y+(h-knob)*page/(pages-1), 3, knob, 1, MINT);
    }
    return pages;
}

static void eyes(int x, int y, uint16_t c)
{
    box(x,y,50,36,13,c);
    box(x+6,y+6,38,24,9,BG);
    box(x+14,y+12,5,12,2,c);
    box(x+31,y+12,5,12,2,c);
}

void ui_draw(uint16_t *fb, const ui_state_t *s, const uint16_t *preview,
             unsigned *qpages, unsigned *apages)
{
    static const char *const nets[] = {"本地自测","连接网络","正在校时","已联网","重新连接"};
    static const char *const steps[] = {"准备就绪","正在录音","正在拍照","识别语音","正在思考","合成语音","正在播放","清空对话"};
    dst = fb;
    box(0,0,W,H,0,BG);
    eyes(25,19,MINT);
    label(88,25,"小川",WHITE);
    box(161,12,141,50,18,CARD);
    // 简洁的双滑杆图标。入口完全位于顶栏，原预览位置与尺寸保持不变。
    box(177,29,30,3,1,MINT); box(177,43,30,3,1,MINT);
    box(182,25,8,11,3,MINT); box(195,39,8,11,3,MINT);
    label(223,25,"设置",WHITE);
    uint16_t dot = s->net == ONLINE ? MINT : AMBER;
    box(322,16,136,42,20,CARD);
    box(335,32,10,10,5,dot);
    center(401,25,nets[s->net],WHITE);

    // 保持完整 4:3 画幅。画面正下方留出独立的调光区，避免覆盖取景内容。
    const int left = (W - VIEW_W)/2;
    box(left-6,66,VIEW_W+12,VIEW_H+12,24,EDGE);
    if (preview) {
        for (int i = 0; i < VIEW_H; ++i) {
            int m = cut(i,VIEW_H,19);
            const uint16_t *row = preview + i*VIEW_W;
            uint16_t *line = dst + (72+i)*W + left;
            if (s->mirror) {
                for (int x=m; x<VIEW_W-m; ++x) line[x] = row[VIEW_W-1-x];
            } else {
                memcpy(line+m,row+m,(VIEW_W-2*m)*sizeof(*row));
            }
        }
    } else {
        box(left,72,VIEW_W,VIEW_H,19,CARD);
        eyes(215,163,MINT);
        center(240,222,s->camera ? "正在获取画面" : "摄像头未就绪",MUTED);
    }
    box(left+10,82,132,36,16,BG);
    box(left+20,95,10,10,5,s->vision ? AMBER : MINT);
    label(left+38,88,s->vision ? "提问附图" : "本地预览",s->vision ? AMBER : WHITE);
    if (!s->camera) {
        center(240,362,"断电后检查相机排线",MUTED);
    } else if (!s->touch) {
        center(240,362,"串口 +/- 调光  R 录音 S 停止",AMBER);
    } else {
        bool idle = s->phase == READY;
        uint16_t minus = idle && s->light > 1 ? MINT : EDGE;
        uint16_t plus = idle && s->light < 5 ? MINT : EDGE;
        box(58,350,68,48,16,CARD);
        box(80,372,24,4,2,minus);
        box(354,350,68,48,16,CARD);
        box(376,372,24,4,2,plus);
        box(386,362,4,24,2,plus);
        label(144,362,"亮度",MUTED);
        for (unsigned i=0; i<5; ++i)
            box(207+27*i,368,21,12,5,i<s->light ? MINT : EDGE);
    }

    const char *status = s->notice[0] ? s->notice : steps[s->phase];
    char detail[48];
    if (s->phase == RECORD) {
        snprintf(detail,sizeof(detail),"正在录音  %02d / 10 s",s->seconds);
        status = detail;
    }
    center(240,408,status,s->notice[0] || s->phase == RECORD ? AMBER : MINT);

    box(18,444,444,80,18,CARD);
    box(18,534,444,141,18,CARD);
    label(28,458,"我",BLUE);
    label(28,547,"AI",MINT);
    *qpages = paragraph(s->question[0] ? s->question : s->cloud ? "点此快捷提问" : "按住下方按钮说话",458,2,s->qpage,
                        s->question[0] ? WHITE : MUTED);
    *apages = paragraph(s->answer[0] ? s->answer :
                       (!s->cloud ? "本机录放。点顶部设置，连接网络并选择对话模型。" :
                        !s->voice_input ? "语音识别未配置。点击快捷提问，也可以用相机看图。" :
                        s->vision ? "松开发送语音，并拍一张照片用于本轮问答。" : "松开发送语音。点击左下角可开启看图问答。"),
                        547,4,s->apage,WHITE);

    const bool rec = s->phase == RECORD;
    const bool busy = s->phase != READY && !rec;
    const bool quick = s->cloud && (!s->voice_input || !s->audio);
    const char *talk = busy ? steps[s->phase] : quick ? "快捷提问" : !s->audio ? "音频异常" :
                       rec ? (!s->cloud ? "松开回放" : "松开发送") : !s->cloud ? "按住录音" : "按住说话";
    box(18,693,115,68,24,s->vision ? AMBER : CARD);
    center(75,715,s->vision ? "附图开" : "附图关",s->vision ? BG : WHITE);
    box(143,693,194,68,30,rec ? AMBER : busy || (!s->audio && !quick) ? EDGE : MINT);
    center(240,715,talk,busy || (!s->audio && !quick) ? WHITE : BG);
    box(347,693,115,68,24,CARD);
    center(404,715,"清空",WHITE);
    if (*qpages > 1 || *apages > 1) {
        char pages[64];
        snprintf(pages,sizeof(pages),"点文字翻页  问 %u/%u  答 %u/%u",s->qpage+1,*qpages,s->apage+1,*apages);
        center(240,770,pages,MUTED);
    } else {
        center(240,770,!s->cloud ? "仅本机录放  ·  不上传" : !s->voice_output ?
               "仅显示文字  ·  不合成语音" : quick ? "AI 合成语音  ·  点击提问" :
               "AI 合成语音  ·  最长录音 10 秒",MUTED);
    }
}

action_t ui_hit(int x, int y)
{
    if (x < 18 || x >= 462) return NONE;
    if (x >= 161 && x < 302 && y >= 10 && y < 64) return OPEN_SETTINGS;
    if (y >= 350 && y < 398) {
        if (x >= 58 && x < 126) return LIGHT_DOWN;
        if (x >= 354 && x < 422) return LIGHT_UP;
    }
    if (y >= 444 && y < 524) return PAGE_Q;
    if (y >= 534 && y < 675) return PAGE_A;
    if (y < 693 || y >= 761) return NONE;
    return x < 133 ? VISION : x >= 347 ? CLEAR : x >= 143 && x < 337 ? TALK : NONE;
}

// 菜单与主页复用字库、画布、配色和绘制原语。输入状态机独立放在 panel.c。
#include "panel_draw.inc"
