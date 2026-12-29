/**
 * @file main.c
 * @brief 微雪 ESP32-P4-Module-DEV-KIT A 套餐 + ST7102 的语音视觉助手。
 *
 * 点顶栏设置，Wi-Fi 和云端可独立启用。对话默认不附图，按住录音、松手提交。
 * 对话由 conversation_task 负责。扫描、保存和确认过的测试由 network_task 负责。
 * 串口 115200 输入 P 进入设置或返回、W 在设置中扫描。R 开始、S 松手、X 取消、V 切换附图、C 清空、Q/A 翻页。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <unistd.h>
#include "esp_log.h"
#include "nvs.h"
#include "esp_heap_caps.h"
#include "esp_ldo_regulator.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "ek_i2c.h"
#include "ek_wifi.h"
#include "ek_sntp.h"
#include "robot_cam.h"
#include "robot_audio.h"
#include "robot_ai.h"
#include "settings.h"
#include "screen.h"
#include "touch.h"
#include "ui.h"
#include "panel.h"

#define RATE ROBOT_AUDIO_SAMPLE_RATE_HZ
#define RECORD_SAMPLES (10U*RATE)
#define SPEECH_SAMPLES (35U*RATE)
#define PREVIEW_BYTES (VIEW_W*VIEW_H*sizeof(uint16_t))
#define MS(x) pdMS_TO_TICKS(x)
#define LOCK() xSemaphoreTake(state_lock,portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(state_lock)

static const char *TAG = "xiaochuan";
static preferences_t cfg;
static panel_t panel;
static panel_status_t health;
static bool quick_request,quick_photo;
static bool connecting_notice;
static esp_ldo_channel_handle_t ldo;
static SemaphoreHandle_t state_lock, take_picture, picture_done;
static TaskHandle_t worker,manager;
static ui_state_t ui;
static unsigned qpages = 1, apages = 1;
static int64_t start_us;
static atomic_bool released, cancelled;
static bool serial_record, display_ready;
static int16_t *pcm;
static uint8_t *photo;
static size_t photo_len;
static esp_err_t photo_result;
static uint16_t *preview, *scratch;
static bool preview_valid;
// 只统计最终提交给界面的预览帧，不把无请求时传输到备用缓冲区的帧计入。
static unsigned preview_frames, preview_errors;
static char question[Q_LEN], answer[A_LEN];

static void *external(size_t bytes)
{
    return heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

// 网络任务串行执行扫描、连接、设置保存和用户确认的模型测试。
// 只在设置页面且主界面空闲时处理配置。耗时 I/O 全在锁外，预览和触摸不被阻塞。
static void set_net(net_state_t state, const esp_netif_ip_info_t *ip, const char *reason)
{
    static const char *const words[]={"未连接","连接中","正在校时","已联网","正在重试"};
    LOCK();
    if(ui.net!=state)
        ESP_LOGI(TAG,"network: %s",((const char *[]){"local","joining","SNTP","online","retry"})[state]);
    ui.net=state;
    health.online=state==ONLINE;
    strlcpy(health.net,reason ? reason : words[state],sizeof(health.net));
    if(connecting_notice) {
        if(state==RETRYING || (state==SYNC_TIME && reason)) {
            snprintf(ui.notice,sizeof(ui.notice),"%s，正在重试",health.net);
        } else if(state==ONLINE) {
            connecting_notice=false;
            ui.notice[0]=0;
        }
    }
    if(ip) snprintf(health.ip,sizeof(health.ip),IPSTR,IP2STR(&ip->ip));
    else health.ip[0]=0;
    UNLOCK();
}

static void refresh_routes(void)
{
    ui.cloud=cfg.cloud;
    ui.voice_input=prefs_ready(&cfg,SVC_STT);
    ui.voice_output=cfg.tts && cfg.volume && ui.audio && prefs_ready(&cfg,SVC_TTS);
    ui.light=cfg.light;
    ui.mirror=cfg.mirror;
}

// 扫描结果只发往屏幕。串口只报告数量，避免在日志中留下附近网络名称。
static esp_err_t scan_networks(void)
{
    wifi_ap_record_t *list=external(sizeof(*list)*MAX_AP);
    uint16_t n=MAX_AP;
    esp_err_t err=list ? ek_wifi_scan(list,&n) : ESP_ERR_NO_MEM;
    LOCK();
    panel.ap_count=0;
    if(err==ESP_OK) {
        for(int i=0;i<n && i<MAX_AP;i++) {
            const char *name=(const char *)list[i].ssid;
            if(!*name || strnlen(name,33)>32) continue;
            bool seen=false;
            for(unsigned j=0;j<panel.ap_count;j++)
                if(!strcmp(name,panel.ap[j].ssid)) { seen=true; break; }
            if(seen) continue;
            nearby_ap_t *entry=&panel.ap[panel.ap_count++];
            strlcpy(entry->ssid,name,sizeof(entry->ssid));
            entry->rssi=list[i].rssi;
            entry->open=list[i].authmode==WIFI_AUTH_OPEN;
        }
    }
    unsigned count=panel.ap_count;
    UNLOCK();
    free(list);
    ESP_LOGI(TAG,"Wi-Fi scan: %s, visible=%u",esp_err_to_name(err),count);
    return err;
}

static void end_job(const char *info)
{
    LOCK();
    panel.job=JOB_IDLE;
    panel_note(&panel,info);
    UNLOCK();
}

static void apply_settings(bool *reconnect)
{
    const preferences_t *next=&panel.draft; // JOB_SAVE 期间所有输入均拒绝改写草稿
    bool net_changed=cfg.wifi!=next->wifi || strcmp(cfg.ssid,next->ssid) ||
                     strcmp(cfg.password,next->password) || cfg.open!=next->open;
    esp_err_t err=settings_save(next);
    if(err!=ESP_OK) {
        ESP_LOGW(TAG,"settings save: %s",esp_err_to_name(err));
        end_job("保存失败，原设置仍在使用");
        return;
    }
    bool audio_ok=true;
    if(ui.audio) {
        if(robot_audio_set_volume(next->volume)!=ESP_OK) audio_ok=false;
        if(robot_audio_set_mic_gain(next->gain)!=ESP_OK) audio_ok=false;
    }
    // 不把旧账号的历史转发给新地址。关闭云端、修改配置后也默认不附图。
    robot_ai_clear();
    LOCK();
    cfg=*next;
    refresh_routes();
    ui.vision=false;
    ui.question[0]=ui.answer[0]=0;
    ui.qpage=ui.apage=0;
    qpages=apages=1;
    health.storage_ok=true;
    *reconnect=net_changed || (cfg.wifi && !health.online);
    if(*reconnect) {
        ui.net=cfg.wifi ? JOINING : LOCAL;
        health.online=false;
        health.ip[0]=0;
        strlcpy(health.net,cfg.wifi ? "连接中" : "未连接",sizeof(health.net));
    }
    connecting_notice=audio_ok && cfg.wifi && *reconnect;
    strlcpy(ui.notice,!audio_ok ? "已保存，音频调整失败" :
            cfg.wifi && *reconnect ? "设置已保存，正在连接" : "设置已保存",sizeof(ui.notice));
    panel_close(&panel);
    UNLOCK();
    ESP_LOGI(TAG,"settings applied, wifi=%d cloud=%d",cfg.wifi,cfg.cloud);
}

static void test_chat(void)
{
    robot_ai_config_t route=settings_ai(&panel.draft,SVC_CHAT);
    esp_err_t e=robot_ai_test(&route);
    int status=robot_ai_last_status();
    LOCK();
    panel.job=JOB_IDLE;
    panel.page=PANEL_MODEL;
    if(e==ESP_OK) panel_note(&panel,"模型测试成功");
    else if(status==401 || status==403)
        snprintf(panel.notice,sizeof(panel.notice),"HTTP %d 请检查密钥或权限",status);
    else if(status==429) panel_note(&panel,"HTTP 429 请检查额度或稍后再试");
    else if(status>=300) snprintf(panel.notice,sizeof(panel.notice),"HTTP %d 请核对地址与模型",status);
    else if(status>0) panel_note(&panel,"响应格式不符，请检查协议");
    else panel_note(&panel,"请检查网络和服务地址");
    UNLOCK();
    ESP_LOGI(TAG,"model test: %s HTTP %d",esp_err_to_name(e),status);
}

static const char *disconnect_tip(void)
{
    switch(ek_wifi_disconnect_reason()) {
    case WIFI_REASON_NO_AP_FOUND: return "未找到网络";
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT: return "请核对密码";
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY: return "加密不匹配";
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
    case WIFI_REASON_BEACON_TIMEOUT: return "信号较弱";
    case WIFI_REASON_ASSOC_TOOMANY: return "热点已满";
    default: return "连接失败";
    }
}

static void network_task(void *arg)
{
    // ESP-Hosted 3.0.9 在 INFO 级别会打印连接目标的 SSID。
    // 串口仅保留该模块的警告与错误，检测到的网络名称只在触摸屏上显示。
    esp_log_level_set("eh_wifi",ESP_LOG_WARN);
    bool started=false, synced=false, restart=false;
    int64_t joining=0;
    unsigned attempt=0;
    while(true) {
        LOCK();
        panel_job_t job=panel.job;
        UNLOCK();
        if(job==JOB_SAVE) { bool changed=false; apply_settings(&changed); restart |= changed; }
        else if(job==JOB_TEST) test_chat();
        if(job==JOB_SCAN || restart) {
            // ek_wifi_scan 自己临时启动 STA，完成后自动关闭。恢复时只重连已保存的配置。
            esp_err_t e=ek_wifi_stop();
            if(e!=ESP_OK) {
                restart=true;
                if(job==JOB_SCAN) end_job("网络忙，请稍后再扫描");
                set_net(RETRYING,NULL,"网络忙");
                ulTaskNotifyTake(pdTRUE,MS(1500));
                continue;
            }
            restart=started=synced=false;
            set_net(LOCAL,NULL,job==JOB_SCAN ? "扫描中" : NULL);
            if(job==JOB_SCAN) {
                e=scan_networks();
                end_job(e==ESP_OK ? "" : "扫描失败，请检查 C6");
                if(e!=ESP_OK) set_net(LOCAL,NULL,"扫描失败");
                else set_net(LOCAL,NULL,NULL);
            }
        }
        if(!cfg.wifi) {
            ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
            continue;
        }
        if(!started) {
            set_net(JOINING,NULL,NULL);
            esp_err_t e=ek_wifi_sta_start(cfg.ssid,cfg.password);
            if(e!=ESP_OK) {
                ESP_LOGW(TAG,"C6/Wi-Fi: %s",esp_err_to_name(e));
                set_net(RETRYING,NULL,"启动失败");
                restart=true;
                ulTaskNotifyTake(pdTRUE,MS(7000));
                continue;
            }
            started=true;
            joining=esp_timer_get_time();
        }
        esp_netif_ip_info_t ip;
        esp_err_t e=ek_wifi_wait_ip(0,&ip);
        if(e==ESP_OK) {
            joining=0;
            if(!synced) {
                set_net(SYNC_TIME,&ip,NULL);
                const char *server=attempt++%2 ? "pool.ntp.org" : "ntp.aliyun.com";
                e=ek_sntp_sync(server,4000);
                if(e!=ESP_OK) {
                    set_net(SYNC_TIME,&ip,"校时重试");
                    ulTaskNotifyTake(pdTRUE,MS(1800));
                    continue;
                }
                synced=true;
            }
            set_net(ONLINE,&ip,NULL);
        } else {
            synced=false;
            if(!joining) joining=esp_timer_get_time();
            if(e==ESP_FAIL || esp_timer_get_time()-joining>15000000) {
                set_net(RETRYING,NULL,e==ESP_FAIL ? disconnect_tip() : "连接超时");
                // 延时可以被设置界面唤醒，用户改错密码不用等整轮重试结束。
                if(ulTaskNotifyTake(pdTRUE,MS(3500))) continue;
                if(e!=ESP_FAIL || ek_wifi_sta_reconnect()!=ESP_OK) restart=true;
                joining=esp_timer_get_time();
            } else set_net(JOINING,NULL,NULL);
        }
        ulTaskNotifyTake(pdTRUE,MS(450));
    }
}

// 拍照和取预览共用同一个 CSI 实例，永远串行使用。只有对话任务能取走 JPEG。
static void camera_task(void *arg)
{
    TickType_t delay = 0;
    bool first = true;
    unsigned applied = ROBOT_CAM_LIGHT_DEFAULT;
    while (true) {
        bool snap = xSemaphoreTake(take_picture, delay) == pdTRUE;
        // UI 和串口只提交目标档位。相机任务独占 SCCB、ISP 和采集缓冲。
        LOCK();
        unsigned target = ui.light;
        UNLOCK();
        if (target != applied) {
            if (robot_cam_set_light(target) == ESP_OK) {
                applied = target;
            } else {
                (void)robot_cam_set_light(applied);
                LOCK();
                if (ui.light == target) ui.light = applied;
                strlcpy(ui.notice,"相机亮度调整失败",sizeof(ui.notice));
                UNLOCK();
            }
        }
        if (snap) {
            photo_len = 0;
            photo_result = robot_cam_capture(photo, ROBOT_CAM_JPEG_MAX_BYTES, &photo_len);
            xSemaphoreGive(picture_done);
        }
        esp_err_t e = robot_cam_preview(scratch,VIEW_W,VIEW_H);
        if (first && e == ESP_OK) {
            ESP_LOGI(TAG,"OV5647 preview: first frame OK");
            first = false;
        }
        LOCK();
        if (e == ESP_OK) {
            uint16_t *old = preview;
            preview = scratch;
            scratch = old;
            ++preview_frames;
        } else {
            ++preview_errors;
        }
        preview_valid = e == ESP_OK;
        UNLOCK();
        delay = e == ESP_OK ? MS(62) : MS(1200);
    }
}

// 只在持有 state_lock 时取快照。所有页面统一使用实际外设状态。
static panel_status_t panel_status(void)
{
    panel_status_t s=health;
    s.audio=ui.audio;
    s.camera=ui.camera && preview_valid;
    s.touch=ui.touch;
    s.frames=preview_frames;
    s.errors=preview_errors;
    return s;
}

static void open_panel_locked(bool quick)
{
    panel_open(&panel,&cfg,quick);
    if(quick) panel.attach=ui.vision && cfg.vision && ui.camera;
    // 主页上刚刚手动调整的亮度、镜像也能通过保存持久化。
    panel.draft.light=ui.light;
    panel.draft.mirror=ui.mirror;
}

// 屏幕或调试串口进入设置。串口命令只允许打开、返回和扫描，不接收口令与密钥。
static bool handle_panel(int x,int y,char command)
{
    bool notify_net=false,notify_dialog=false;
    LOCK();
    if(command && ui.phase==READY && panel.job==JOB_IDLE && (display_ready || panel.page!=PANEL_HOME)) {
        if(command=='P') {
            if(panel.page==PANEL_HOME) open_panel_locked(false);
            else panel_back(&panel);
        } else if(command=='W' && (panel.page==PANEL_ROOT || panel.page==PANEL_WIFI || panel.page==PANEL_SCAN)) {
            panel_scan(&panel);
            notify_net=true;
        }
    } else if(!command && panel.page!=PANEL_HOME && display_ready && panel.job==JOB_IDLE) {
        panel_status_t sys=panel_status();
        panel_press(&panel,x,y,&sys);
        if(panel.job==JOB_ASK) {
            // 快捷提问只有经过第二次确认才发出，不开启麦克风。
            if(cfg.cloud && health.online && ui.phase==READY &&
               (!panel.attach || (cfg.vision && sys.camera))) {
                strlcpy(question,panel.query,sizeof(question));
                quick_request=true;
                quick_photo=panel.attach;
                ui.phase=quick_photo ? SNAP : THINK;
                ui.notice[0]=ui.answer[0]=0;
                strlcpy(ui.question,question,sizeof(ui.question));
                ui.qpage=ui.apage=0; qpages=apages=1;
                panel_close(&panel);
                notify_dialog=true;
            } else {
                panel.job=JOB_IDLE;
                panel_note(&panel,"请检查网络和相机状态");
            }
        } else notify_net=panel.job!=JOB_IDLE;
    } else if(!command && panel.page==PANEL_HOME) {
        UNLOCK();
        return false;
    }
    UNLOCK();
    if(notify_net) xTaskNotifyGive(manager);
    if(notify_dialog) xTaskNotifyGive(worker);
    return true;
}

static void display_task(void *arg)
{
    bool first=true, had_menu=false;
    // 只在锁内复制快照，绘制与等待 DMA 时允许触控和相机并发。
    ui_state_t *s=external(sizeof(*s));
    uint16_t *pic=external(PREVIEW_BYTES);
    panel_t *copy=external(sizeof(*copy));
    if(!s || !pic || !copy) {
        ESP_LOGE(TAG,"display: no PSRAM");
        vTaskDelete(NULL);
        return;
    }
    while(true) {
        LOCK();
        bool menu=panel.page!=PANEL_HOME;
        bool valid=preview_valid;
        panel_status_t sys=panel_status();
        if(menu) {
            *copy=panel;
        } else {
            *s=ui;
            if(s->phase==RECORD) {
                s->seconds=(int)((esp_timer_get_time()-start_us)/1000000);
                if(s->seconds>10) s->seconds=10;
            }
            if(valid) memcpy(pic,preview,PREVIEW_BYTES);
        }
        UNLOCK();
        if(menu) {
            panel_draw(screen_back(),copy,&sys);
            prefs_wipe(copy,sizeof(*copy));
        } else {
            unsigned nq,na;
            ui_draw(screen_back(),s,valid ? pic : NULL,&nq,&na);
            LOCK();
            qpages=nq; apages=na;
            UNLOCK();
        }
        esp_err_t e=screen_present();
        if(first && e==ESP_OK) {
            ESP_LOGI(TAG,"DSI TX: first frame OK (panel presence not verified)");
            first=false;
        }
        if(had_menu!=menu) {
            ESP_LOGI(TAG,"screen: %s",menu ? "menu" : "preview");
            had_menu=menu;
        }
        LOCK();
        display_ready=e==ESP_OK;
        if(!display_ready && ui.phase==RECORD && !serial_record) cancelled=true;
        UNLOCK();
        if(e!=ESP_OK) {
            ESP_LOGE(TAG,"LCD: %s",esp_err_to_name(e));
            vTaskDelete(NULL);
            return;
        }
        vTaskDelay(MS(menu ? 32 : 55));
    }
}

static void step(phase_t phase)
{
    LOCK();
    ui.phase = phase;
    ui.notice[0] = 0;
    if (phase == THINK) {
        strlcpy(ui.question,question,sizeof(ui.question));
        ui.qpage = 0;
    }
    if (phase == SYNTH) {
        strlcpy(ui.answer,answer,sizeof(ui.answer));
        ui.apage = 0;
    }
    UNLOCK();
    ESP_LOGI(TAG,"phase: %s", ((const char *[]){"ready","record","snapshot","STT","chat","TTS","play","clear"})[phase]);
}

static bool should_stop(void) { return released || cancelled; }

// 返回错误时保留已经成功显示的文字。无自动重发，避免重复提交和计费。
static esp_err_t exchange(bool local, bool with_photo, bool quick, const char **info)
{
    size_t used=0;
    esp_err_t e=ESP_OK;
    if(!quick) {
        *info="录音失败";
        e=robot_audio_record(pcm,RECORD_SAMPLES,&used,should_stop);
        if(e!=ESP_OK) return e;
        for(int i=0;i<250 && !should_stop();++i) vTaskDelay(MS(20));
        if(cancelled || !released) { *info="录音已取消"; return ESP_OK; }
        if(used<RATE/3) { *info="请按住再说话"; return ESP_OK; }
    }
    if(!local) {
        LOCK();
        bool online=ui.net==ONLINE;
        bool speak=ui.voice_output;
        UNLOCK();
        if(!online) { *info="已断网，未发送"; return ESP_FAIL; }
        if(with_photo) {
            if(!cfg.vision || !photo) { *info="模型不支持附图"; return ESP_ERR_INVALID_STATE; }
            step(SNAP);
            *info="拍照失败，已取消";
            xSemaphoreGive(take_picture);
            xSemaphoreTake(picture_done,portMAX_DELAY);
            if(photo_result!=ESP_OK || !photo_len)
                return photo_result==ESP_OK ? ESP_ERR_INVALID_SIZE : photo_result;
        }
        if(!quick) {
            step(RECOGNIZE);
            *info="语音识别失败";
            robot_ai_config_t stt=settings_ai(&cfg,SVC_STT);
            e=robot_ai_transcribe(&stt,pcm,used,question,sizeof(question));
            if(e!=ESP_OK) return e;
        }
        step(THINK);
        *info="问答失败";
        robot_ai_config_t chat=settings_ai(&cfg,SVC_CHAT);
        e=robot_ai_chat(&chat,question,with_photo ? photo : NULL,
                        with_photo ? photo_len : 0,answer,sizeof(answer));
        if(e!=ESP_OK) return e;
        step(SYNTH); // 提交文字，即使不播报也保留完整回答
        if(!speak) { *info="已显示文字回答"; return ESP_OK; }
        *info="合成失败，可看文字";
        robot_ai_config_t tts=settings_ai(&cfg,SVC_TTS);
        e=robot_ai_speak(&tts,answer,pcm,SPEECH_SAMPLES,&used);
        if(e!=ESP_OK) return e;
    }
    step(PLAY);
    *info="播放失败";
    e=robot_audio_play(pcm,used);
    if(e==ESP_OK) *info="";
    return e;
}

static void conversation_task(void *arg)
{
    while (true) {
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        LOCK();
        bool clear = ui.phase == CLEARING;
        bool local = !ui.cloud;
        bool quick = quick_request;
        bool with_photo = quick ? quick_photo : ui.vision;
        quick_request=quick_photo=false;
        UNLOCK();
        const char *info = "";
        esp_err_t e = ESP_OK;
        if (clear) {
            robot_ai_clear();
            info = "已清空本机对话";
        } else {
            e = exchange(local,with_photo,quick,&info);
        }
        memset(question,0,sizeof(question));
        memset(answer,0,sizeof(answer));
        if (photo && with_photo) memset(photo,0,ROBOT_CAM_JPEG_MAX_BYTES);
        if (pcm) memset(pcm,0,SPEECH_SAMPLES*sizeof(*pcm));
        LOCK();
        int status = ui.phase >= RECOGNIZE && ui.phase <= SYNTH ? robot_ai_last_status() : 0;
        if (e != ESP_OK) ESP_LOGW(TAG,"%s, HTTP %d, %s",info,status,esp_err_to_name(e));
        if (e != ESP_OK && status >= 300)
            snprintf(ui.notice,sizeof(ui.notice),"%s HTTP %d",info,status);
        else strlcpy(ui.notice,info,sizeof(ui.notice));
        ui.phase = READY;
        UNLOCK();
    }
}

static void press(action_t a, bool serial)
{
    bool notify = false;
    LOCK();
    if ((!serial && !display_ready) || panel.page!=PANEL_HOME) { UNLOCK(); return; }
    if(a==TALK || a==CLEAR || a==VISION) connecting_notice=false;
    if (ui.phase==READY && a==OPEN_SETTINGS) {
        open_panel_locked(false);
    } else if (ui.phase==READY && ui.cloud && (a==QUICK_ASK ||
               (!serial && a==PAGE_Q && qpages==1) ||
               (a==TALK && (!ui.voice_input || !ui.audio)))) {
        if(ui.net!=ONLINE) strlcpy(ui.notice,"请等待联网和校时",sizeof(ui.notice));
        else if(display_ready) open_panel_locked(true);
    } else if (a == PAGE_Q) ui.qpage = (ui.qpage+1) % qpages;
    else if (a == PAGE_A) ui.apage = (ui.apage+1) % apages;
    else if (ui.phase == READY) {
        if (a == MIRROR_VIEW && ui.camera) {
            ui.mirror = !ui.mirror;
        } else if ((a == LIGHT_DOWN || a == LIGHT_UP) && ui.camera) {
            if (a == LIGHT_DOWN && ui.light > 1) --ui.light;
            if (a == LIGHT_UP && ui.light < 5) ++ui.light;
        } else if (a == VISION) {
            if (!ui.cloud) strlcpy(ui.notice,"本地自测不发送照片",sizeof(ui.notice));
            else if (!cfg.vision) strlcpy(ui.notice,"此模型已禁用附图",sizeof(ui.notice));
            else if (!ui.camera) strlcpy(ui.notice,"未检测到摄像头",sizeof(ui.notice));
            else {
                ui.vision = !ui.vision;
                const char *tip=ui.voice_input && ui.audio ?
                    (ui.vision ? "松手将发送语音和一张照片" : "仅发送语音") :
                    (ui.vision ? "手动输入问题时附图" : "手动输入问题时不附图");
                strlcpy(ui.notice,tip,sizeof(ui.notice));
            }
            ESP_LOGI(TAG,"photo: %s",ui.vision ? "on" : "off");
        } else if (a == CLEAR || a == TALK) {
            if (a == TALK && !ui.audio) strlcpy(ui.notice,"请检查 ES8311",sizeof(ui.notice));
            else if (a == TALK && ui.cloud && ui.net != ONLINE)
                strlcpy(ui.notice,"请等待联网和校时",sizeof(ui.notice));
            else {
                ui.phase = a == CLEAR ? CLEARING : RECORD;
                ui.notice[0] = 0;
                memset(ui.question,0,sizeof(ui.question));
                memset(ui.answer,0,sizeof(ui.answer));
                ui.qpage = ui.apage = 0;
                qpages = apages = 1;
                start_us = esp_timer_get_time();
                released = cancelled = false;
                serial_record = serial;
                notify = true;
            }
        }
    }
    UNLOCK();
    if (notify) xTaskNotifyGive(worker);
}

static void release(bool serial, bool cancel)
{
    LOCK();
    if (ui.phase == RECORD && (serial_record == serial || (serial && cancel))) {
        if (cancel) cancelled = true;
        else released = true;
    }
    UNLOCK();
}

static void input_task(void *arg)
{
    bool held = false;
    int miss = 0, errors = 0;
    while (true) {
        bool down;
        int x, y;
        esp_err_t e = touch_read(&down,&x,&y);
        if (e != ESP_OK) {
            miss = 0; // 失败不能计为松手，重新等待三个连续无触点报告
            if (++errors == 5) {
                if (held) release(false,true);
                LOCK(); ui.touch = false; UNLOCK();
            }
            vTaskDelay(MS(100));
            continue;
        }
        if (errors >= 5) { LOCK(); ui.touch = true; UNLOCK(); }
        errors = 0;
        if (down) {
            if (!held && !handle_panel(x,y,0)) press(ui_hit(x,y),false);
            held = true;
            miss = 0;
        } else if (held && ++miss >= 3) {
            release(false,false);
            held = false;
        }
        vTaskDelay(MS(18));
    }
}

// 发送 ? 查询当前外设，不触发录音、拍照或联网。
static void print_status(void)
{
    LOCK();
    bool tx = display_ready, touch = ui.touch, audio = ui.audio;
    bool camera = ui.camera, valid = preview_valid, local = !ui.cloud;
    unsigned frames = preview_frames, errors = preview_errors, light = ui.light;
    bool mirror = ui.mirror;
    unsigned page=panel.page,job=panel.job;
    bool wifi=cfg.wifi,online=health.online;
    unsigned vol=cfg.volume, gain=cfg.gain;
    UNLOCK();
    ESP_LOGI(TAG,"status: uptime=%us mode=%s DSI_TX=%d touch=%d ES8311=%d camera=%d preview=%d frames=%u errors=%u light=%u view=%dx%d mirror=%d page=%u job=%u wifi=%d online=%d vol=%u gain=%u",
             (unsigned)(esp_timer_get_time() / 1000000), local ? "local" : "cloud",
             tx,touch,audio,camera,valid,frames,errors,light,VIEW_W,VIEW_H,mirror,page,job,wifi,online,vol,gain);
}

// 仅接收控制字符。串口不会输出识别内容、口令或 API Key。
static void serial_task(void *arg)
{
    ESP_LOGI(TAG,"? status | P settings/back | W scan in menu | +/- camera light | M mirror | R record | S release | X cancel | V photo | C clear | Q/A page");
    while (true) {
        char c;
        if (read(STDIN_FILENO,&c,1) == 1) {
            switch (c) {
                case '?': print_status(); break;
                case 'p': case 'P': handle_panel(0,0,'P'); break;
                case 'w': case 'W': handle_panel(0,0,'W'); break;
                case 'm': case 'M': press(MIRROR_VIEW,true); break;
                case '+': press(LIGHT_UP,true); break;
                case '-': press(LIGHT_DOWN,true); break;
                case 'r': case 'R': press(TALK,true); break;
                case 's': case 'S': release(true,false); break;
                case 'x': case 'X': release(true,true); break;
                case 'v': case 'V': press(VISION,true); break;
                case 'c': case 'C': press(CLEAR,true); break;
                case 'q': case 'Q': press(PAGE_Q,true); break;
                case 'a': case 'A': press(PAGE_A,true); break;
            }
        } else vTaskDelay(MS(25));
    }
}

static void spawn(TaskFunction_t fn, const char *name, int stack, int priority, TaskHandle_t *handle)
{
    if (xTaskCreate(fn,name,stack,NULL,priority,handle) != pdPASS) {
        ESP_LOGE(TAG,"cannot start %s",name);
        abort();
    }
}

void app_main(void)
{
    state_lock = xSemaphoreCreateMutex();
    take_picture = xSemaphoreCreateBinary();
    picture_done = xSemaphoreCreateBinary();
    if (!state_lock || !take_picture || !picture_done) abort();
    esp_err_t load=settings_load(&cfg);
    health.storage_ok=load==ESP_OK || load==ESP_ERR_NVS_NOT_FOUND;
    ESP_LOGI(TAG,"settings load: %s",esp_err_to_name(load));
    ui.net=cfg.wifi ? JOINING : LOCAL;
    connecting_notice=cfg.wifi;
    strlcpy(health.net,cfg.wifi ? "连接中" : "未连接",sizeof(health.net));
    ESP_LOGI(TAG,"mode: %s",cfg.cloud ? "cloud" : "local loopback");
    i2c_master_bus_handle_t bus = NULL;
    ESP_ERROR_CHECK(ek_i2c_open(&bus,0,7,8,true));
    // PHY 电源由主程序持有，CSI 和 DSI 不能各自重复申请 LDO3。
    const esp_ldo_channel_config_t power = { .chan_id=3, .voltage_mv=2500 };
    ESP_ERROR_CHECK(esp_ldo_acquire_channel(&power,&ldo));
    ESP_LOGI(TAG,"starting ST7102 DSI output (write only)");
    bool lcd = screen_init() == ESP_OK;
    ui.touch = lcd && touch_init(bus) == ESP_OK;
    if (!ui.touch) ESP_LOGI(TAG,"touch unavailable; UART controls enabled");
    // 裸板调试时不对缺席的相机执行初始化，也不为它预留图像缓冲。
    esp_err_t sensor = ek_i2c_probe(bus,0x36,50);
    if (sensor != ESP_OK) ESP_LOGI(TAG,"OV5647 @0x36: %s, skipping camera",esp_err_to_name(sensor));
    pcm = external(SPEECH_SAMPLES*sizeof(*pcm));
    if (sensor == ESP_OK) {
        photo = external(ROBOT_CAM_JPEG_MAX_BYTES);
        preview = external(PREVIEW_BYTES);
        scratch = external(PREVIEW_BYTES);
    }
    ui.audio = pcm && robot_audio_init(bus) == ESP_OK;
    if (ui.audio) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(robot_audio_set_volume(cfg.volume));
        ESP_ERROR_CHECK_WITHOUT_ABORT(robot_audio_set_mic_gain(cfg.gain));
    }
    refresh_routes();
    ui.camera = photo && preview && scratch && robot_cam_init(bus) == ESP_OK;
    ESP_LOGI(TAG,"DSI_init=%d touch=%d ES8311=%d camera=%d PSRAM free=%u",
             lcd,ui.touch,ui.audio,ui.camera,(unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    if (!ui.audio) strlcpy(ui.notice,"请检查 ES8311",sizeof(ui.notice));
    spawn(conversation_task,"dialog",18432,6,&worker);
    if (lcd) spawn(display_task,"screen",6144,4,NULL);
    if (ui.camera) spawn(camera_task,"camera",8192,5,NULL);
    spawn(network_task,"network",18432,4,&manager);
    if (ui.touch) spawn(input_task,"touch",6144,7,NULL);
    spawn(serial_task,"console",6144,3,NULL);
}
