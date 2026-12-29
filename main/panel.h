#pragma once
#include "preferences.h"

// UI 只读写草稿，扫描、写 NVS、模型测试均交给后台任务。关闭菜单后清理输入缓冲。
// 每页 7 行，点击与绘制共用同一组坐标。
enum { ROW0=88, ROW_H=70, ROW_PITCH=78, FOOT_TOP=708, FOOT_H=68,
       KEY_TOP=250, KEY_H=63, KEY_PITCH=70, KEY_W=46, PER_PAGE=6, MAX_AP=24 };
typedef enum {
    PANEL_HOME, PANEL_ROOT, PANEL_WIFI, PANEL_SCAN, PANEL_MODEL, PANEL_PROVIDERS,
    PANEL_DEVICE, PANEL_INFO, PANEL_KEYBOARD, PANEL_DISCARD, PANEL_RESET, PANEL_TEST,
    PANEL_QUICK, PANEL_SEND
} panel_page_t;
typedef enum { EDIT_WIFI, EDIT_PASS, EDIT_URL, EDIT_MODEL, EDIT_TOKEN, EDIT_VOICE, EDIT_ASK } edit_field_t;
typedef enum { JOB_IDLE, JOB_SAVE, JOB_SCAN, JOB_TEST, JOB_ASK } panel_job_t;
typedef struct {
    char ssid[33];
    int rssi;
    bool open;
} nearby_ap_t;

typedef struct {
    panel_page_t page, from;
    panel_job_t job;
    preferences_t draft;
    char notice[124], edit[PREF_KEY], query[161];
    int service, offset;
    edit_field_t field;
    bool dirty, caps, symbols, reveal, typed, attach;
    nearby_ap_t ap[MAX_AP];
    unsigned ap_count;
} panel_t;

typedef struct {
    char ip[16], net[40];
    unsigned frames, errors;
    bool online, camera, touch, audio, storage_ok;
} panel_status_t;

void panel_open(panel_t *p, const preferences_t *saved, bool quick);
void panel_close(panel_t *p);
void panel_back(panel_t *p);
void panel_press(panel_t *p, int x, int y, const panel_status_t *sys);
void panel_scan(panel_t *p);
void panel_note(panel_t *p, const char *msg);
const char *panel_edit_title(edit_field_t id);
char panel_key(const panel_t *p, int row, int col);
size_t panel_limit(edit_field_t id);
void panel_draw(uint16_t *fb, const panel_t *p, const panel_status_t *sys);
static inline int panel_y(int row) { return ROW0+row*ROW_PITCH; }
