#pragma once
#include <stdint.h>
#include <stdbool.h>

#define VIEW_W 352
#define VIEW_H 264
#define Q_LEN 2049
#define A_LEN 4097

typedef enum { LOCAL, JOINING, SYNC_TIME, ONLINE, RETRYING } net_state_t;
typedef enum { READY, RECORD, SNAP, RECOGNIZE, THINK, SYNTH, PLAY, CLEARING } phase_t;
typedef enum { NONE, TALK, VISION, CLEAR, PAGE_Q, PAGE_A, LIGHT_DOWN, LIGHT_UP, MIRROR_VIEW,
               OPEN_SETTINGS, QUICK_ASK } action_t;

typedef struct {
    net_state_t net;
    phase_t phase;
    bool vision, camera, audio, touch;
    bool cloud, voice_input, voice_output; // Wi-Fi 和是否发送到云端分别标识
    bool mirror;   // 只左右翻转预览像素，保留界面文字和发送给模型的照片方向
    unsigned light;  // 当前相机亮度 1～5，默认 3，不影响屏幕背光
    int seconds;
    unsigned qpage, apage;
    char notice[100], question[Q_LEN], answer[A_LEN];
} ui_state_t;

// 由屏幕任务独占。预览为 352×264 的小端 RGB565，传 NULL 表示还没有画面。
// 返回值通过 qpages、apages 给出两块文字各有几页，触摸对应区域循环翻页。
void ui_draw(uint16_t *fb, const ui_state_t *s, const uint16_t *preview,
             unsigned *qpages, unsigned *apages);
action_t ui_hit(int x, int y);
