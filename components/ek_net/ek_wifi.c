#include "sdkconfig.h"
#include "soc/soc_caps.h"
#include "ek_wifi.h"

#if SOC_WIFI_SUPPORTED || CONFIG_ESP_WIFI_REMOTE_ENABLED

#include <stdatomic.h>
#include <string.h>
#include "ek_net_ticks.h"
#include "freertos/event_groups.h"
#include "esp_event.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "nvs_flash.h"

#if CONFIG_IDF_TARGET_ESP32P4 && CONFIG_ESP_WIFI_REMOTE_LIBRARY_HOSTED && CONFIG_ESP_HOSTED_HOST_FEAT_WIFI_READY
#define EK_USE_HOSTED 1
#include "esp_hosted.h"
#include "eh_host_wifi.h"
#endif

#define WIFI_READY      (1U << 0)
#define WIFI_DOWN       (1U << 1)
#define WIFI_STOPPED    (1U << 2)

// 控制接口拒绝重入，回调只修改事件位，不与等待事件的任务争锁。
static atomic_flag busy = ATOMIC_FLAG_INIT;
static atomic_uchar disconnect_reason;

uint8_t ek_wifi_disconnect_reason(void)
{
    return atomic_load(&disconnect_reason);
}

static struct {
    esp_netif_t *netif;
    EventGroupHandle_t flags;
    esp_event_handler_instance_t wifi_cb;
    esp_event_handler_instance_t ip_cb;
    bool initialized;
    bool started;
    bool stopping;
    bool is_ap;
} wifi;

static void on_network_event(void *arg, esp_event_base_t base, int32_t event, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        if (event == WIFI_EVENT_STA_DISCONNECTED) {
            disconnect_reason = data ? ((wifi_event_sta_disconnected_t *)data)->reason : 0;
            xEventGroupClearBits(wifi.flags, WIFI_READY);
            xEventGroupSetBits(wifi.flags, WIFI_DOWN);
        } else if (event == WIFI_EVENT_AP_START) {
            xEventGroupSetBits(wifi.flags, WIFI_READY);
        } else if (event == WIFI_EVENT_STA_STOP || event == WIFI_EVENT_AP_STOP) {
            xEventGroupSetBits(wifi.flags, WIFI_STOPPED);
        }
    } else if (base == IP_EVENT && data &&
               (event == IP_EVENT_STA_GOT_IP || event == IP_EVENT_STA_LOST_IP)) {
        const ip_event_got_ip_t *got_ip = data;
        if (got_ip->esp_netif != wifi.netif) return;
        if (event == IP_EVENT_STA_GOT_IP) {
            disconnect_reason = 0;
            xEventGroupClearBits(wifi.flags, WIFI_DOWN);
            xEventGroupSetBits(wifi.flags, WIFI_READY);
        } else {
            xEventGroupClearBits(wifi.flags, WIFI_READY);
        }
    }
}

static esp_err_t stop_locked(void)
{
    esp_err_t err;
    if (wifi.started) {
        if (!wifi.stopping) {
            err = esp_wifi_stop(); // 包含断开连接，无需额外触发 disconnect 事件
            if (err != ESP_OK) return err;
            wifi.stopping = true;
        }
        // 先完成默认网卡的停止事件，再销毁网卡，避免影响紧接着的下一次启动。
        EventBits_t bits = xEventGroupWaitBits(wifi.flags, WIFI_STOPPED,
                                               pdFALSE, pdFALSE, ek_net_ticks(2000));
        if (!(bits & WIFI_STOPPED)) return ESP_ERR_TIMEOUT;
        wifi.started = false;
    }
    if (wifi.ip_cb) {
        err = esp_event_handler_instance_unregister(IP_EVENT, ESP_EVENT_ANY_ID, wifi.ip_cb);
        if (err != ESP_OK) return err;
        wifi.ip_cb = NULL;
    }
    if (wifi.wifi_cb) {
        err = esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi.wifi_cb);
        if (err != ESP_OK) return err;
        wifi.wifi_cb = NULL;
    }
    if (wifi.initialized) {
        err = esp_wifi_deinit();
        if (err != ESP_OK) return err;
        wifi.initialized = false;
    }
    if (wifi.netif) esp_netif_destroy_default_wifi(wifi.netif);
    if (wifi.flags) vEventGroupDelete(wifi.flags);
    memset(&wifi, 0, sizeof(wifi));
    return ESP_OK;
}

// 拆开默认网卡的创建步骤，逐项返回内存不足、注册失败等错误。
static esp_err_t attach_netif(bool ap)
{
    esp_netif_config_t cfg = ESP_NETIF_DEFAULT_WIFI_STA();
#ifdef CONFIG_ESP_WIFI_SOFTAP_SUPPORT
    if (ap) cfg = (esp_netif_config_t)ESP_NETIF_DEFAULT_WIFI_AP();
#endif
    wifi.netif = esp_netif_new(&cfg);
    if (!wifi.netif) return ESP_ERR_NO_MEM;
#ifdef CONFIG_ESP_WIFI_SOFTAP_SUPPORT
    if (ap) {
        esp_err_t err = esp_netif_attach_wifi_ap(wifi.netif);
        return err == ESP_OK ? esp_wifi_set_default_wifi_ap_handlers() : err;
    }
#else
    (void)ap;
#endif
    esp_err_t err = esp_netif_attach_wifi_station(wifi.netif);
    return err == ESP_OK ? esp_wifi_set_default_wifi_sta_handlers() : err;
}

static esp_err_t start_locked(bool ap, wifi_config_t *cfg)
{
    disconnect_reason = 0;
    esp_err_t err = nvs_flash_init(); // 绝不因版本或容量问题自动擦除用户 NVS
    if (err != ESP_OK) return err;
    err = esp_netif_init();
    if (err != ESP_OK) return err;
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    if (esp_netif_get_handle_from_ifkey("WIFI_STA_DEF") ||
        esp_netif_get_handle_from_ifkey("WIFI_AP_DEF")) return ESP_ERR_INVALID_STATE;

#ifdef EK_USE_HOSTED
    // 由首次调用主动建立链路，兼容禁用开机自动初始化的工程。
    if (esp_hosted_init() != 0 || esp_hosted_connect_to_slave() != 0) return ESP_FAIL;
#endif
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    init.nvs_enable = 0;
    err = esp_wifi_init(&init);
    if (err != ESP_OK) return err; // 已由其他模块初始化时不取得驱动所有权
    wifi.initialized = true;
    wifi.is_ap = ap;
    wifi.flags = xEventGroupCreate();
    if (!wifi.flags) return ESP_ERR_NO_MEM;
    err = attach_netif(ap);
    if (err != ESP_OK) return err;
    err = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                              on_network_event, NULL, &wifi.wifi_cb);
    if (err != ESP_OK) return err;
    if (!ap) {
        err = esp_event_handler_instance_register(IP_EVENT, ESP_EVENT_ANY_ID,
                                                  on_network_event, NULL, &wifi.ip_cb);
        if (err != ESP_OK) return err;
    }
#ifdef EK_USE_HOSTED
    // ESP-Hosted 3.0.9 的 esp_wifi_remote_set_storage 直接返回成功。
    // 通过主机 RPC 显式要求从机采用 RAM，失败时不继续下发凭据。
    err = eh_host_wifi_set_storage(WIFI_STORAGE_RAM);
#else
    err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
#endif
    if (err != ESP_OK) return err;
    err = esp_wifi_set_mode(ap ? WIFI_MODE_AP : WIFI_MODE_STA);
    if (err != ESP_OK) return err;
    if (cfg) {
        err = esp_wifi_set_config(ap ? WIFI_IF_AP : WIFI_IF_STA, cfg);
        if (err != ESP_OK) return err;
    }
    err = esp_wifi_start();
    if (err != ESP_OK) return err;
    wifi.started = true;
    return ap || !cfg ? ESP_OK : esp_wifi_connect();
}

esp_err_t ek_wifi_scan(wifi_ap_record_t *out, uint16_t *count)
{
    if (!out || !count || !*count) return ESP_ERR_INVALID_ARG;
    uint16_t capacity = *count;
    *count = 0;
    if (atomic_flag_test_and_set(&busy)) return ESP_ERR_INVALID_STATE;
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (!wifi.initialized) {
        err = start_locked(false, NULL);
        if (err == ESP_OK) {
            err = esp_wifi_scan_start(NULL, true);
            if (err == ESP_OK) err = esp_wifi_scan_get_ap_records(&capacity, out);
            if (err != ESP_OK) esp_wifi_clear_ap_list();
        }
        esp_err_t cleanup = stop_locked();
        if (cleanup != ESP_OK) err = cleanup;
        if (err == ESP_OK) *count = capacity;
    }
    atomic_flag_clear(&busy);
    return err;
}

static esp_err_t start(const char *ssid, const char *password, uint8_t channel)
{
    if (!ssid || !password) return ESP_ERR_INVALID_ARG;
    const size_t name_len = strnlen(ssid, 33);
    const size_t pass_len = strnlen(password, 64);
    const bool ap = channel != 0;
    if (!name_len || name_len > 32 || pass_len > 63 ||
        ((ap || pass_len) && pass_len < 8)) return ESP_ERR_INVALID_ARG;

    wifi_config_t cfg = {0};
    if (ap) {
        memcpy(cfg.ap.ssid, ssid, name_len);
        memcpy(cfg.ap.password, password, pass_len);
        cfg.ap.ssid_len = (uint8_t)name_len;
        cfg.ap.channel = channel;
        cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
        cfg.ap.max_connection = 4;
    } else {
        memcpy(cfg.sta.ssid, ssid, name_len);
        memcpy(cfg.sta.password, password, pass_len);
        cfg.sta.threshold.authmode = pass_len ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
        cfg.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
        cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
        cfg.sta.failure_retry_cnt = 1;
    }

    if (atomic_flag_test_and_set(&busy)) return ESP_ERR_INVALID_STATE;
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (!wifi.initialized) {
        err = start_locked(ap, &cfg);
        if (err != ESP_OK && wifi.initialized) {
            esp_err_t cleanup = stop_locked();
            if (cleanup != ESP_OK) err = cleanup;
        }
    }
    atomic_flag_clear(&busy);
    return err;
}

esp_err_t ek_wifi_sta_start(const char *ssid, const char *password)
{
    return start(ssid, password, 0);
}

esp_err_t ek_wifi_ap_start(const char *ssid, const char *password, uint8_t channel)
{
#ifdef CONFIG_ESP_WIFI_SOFTAP_SUPPORT
    if (!channel || channel > 11) return ESP_ERR_INVALID_ARG;
    return start(ssid, password, channel);
#else
    (void)ssid;
    (void)password;
    (void)channel;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t ek_wifi_wait_ip(uint32_t timeout_ms, esp_netif_ip_info_t *out)
{
    if (timeout_ms > INT32_MAX) return ESP_ERR_INVALID_ARG;
    if (atomic_flag_test_and_set(&busy)) return ESP_ERR_INVALID_STATE;
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (wifi.started && !wifi.stopping) {
        EventBits_t bits = xEventGroupWaitBits(wifi.flags, WIFI_READY | WIFI_DOWN,
                                              pdFALSE, pdFALSE, ek_net_ticks(timeout_ms));
        err = (bits & WIFI_DOWN) ? ESP_FAIL : ESP_ERR_TIMEOUT;
        if (bits & WIFI_READY) {
            esp_netif_ip_info_t info;
            err = esp_netif_get_ip_info(wifi.netif, &info);
            if (err == ESP_OK) {
                if (!info.ip.addr || !esp_netif_is_netif_up(wifi.netif)) err = ESP_FAIL;
                else if (out) *out = info;
            }
        }
    }
    atomic_flag_clear(&busy);
    return err;
}

esp_err_t ek_wifi_sta_reconnect(void)
{
    if (atomic_flag_test_and_set(&busy)) return ESP_ERR_INVALID_STATE;
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (wifi.started && !wifi.stopping && !wifi.is_ap &&
        (xEventGroupGetBits(wifi.flags) & WIFI_DOWN)) {
        xEventGroupClearBits(wifi.flags, WIFI_DOWN);
        err = esp_wifi_connect();
        if (err != ESP_OK) xEventGroupSetBits(wifi.flags, WIFI_DOWN);
    }
    atomic_flag_clear(&busy);
    return err;
}

esp_err_t ek_wifi_stop(void)
{
    if (atomic_flag_test_and_set(&busy)) return ESP_ERR_INVALID_STATE;
    esp_err_t err = stop_locked();
    atomic_flag_clear(&busy);
    return err;
}

#else

// 无内置 Wi-Fi 且未启用远端驱动时，仍可独立使用其他网络模块。
esp_err_t ek_wifi_scan(wifi_ap_record_t *out, uint16_t *count)
{
    (void)out;
    (void)count;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t ek_wifi_sta_start(const char *ssid, const char *password)
{
    (void)ssid;
    (void)password;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t ek_wifi_ap_start(const char *ssid, const char *password, uint8_t channel)
{
    (void)ssid;
    (void)password;
    (void)channel;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t ek_wifi_wait_ip(uint32_t timeout_ms, esp_netif_ip_info_t *out)
{
    (void)timeout_ms;
    (void)out;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t ek_wifi_sta_reconnect(void) { return ESP_ERR_NOT_SUPPORTED; }
uint8_t ek_wifi_disconnect_reason(void) { return 0; }
esp_err_t ek_wifi_stop(void) { return ESP_ERR_NOT_SUPPORTED; }

#endif
