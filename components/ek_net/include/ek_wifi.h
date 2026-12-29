/**
 * @file ek_wifi.h
 * @brief 单网卡 Wi-Fi。STA 连接路由器，或用 SoftAP 建立局域网。
 *
 * 仅从普通任务调用。每次只运行一种模式，本模块独占 Wi-Fi 驱动和默认 Wi-Fi
 * 网卡。所有控制接口串行使用，并发进入返回 ESP_ERR_INVALID_STATE。切换模式前
 * 结束网络任务、关闭套接字，再调用 ek_wifi_stop()。勿在默认事件回调中阻塞等待。
 *
 * ESP32-S3 使用内置 Wi-Fi。ESP32-P4 无内置 Wi-Fi，需配置 ESP-IDF 的 Wi-Fi Remote、
 * ESP-Hosted、板载 C6 的通信引脚和匹配的从机固件。两种 Wi-Fi 后端均未启用时
 * 返回 ESP_ERR_NOT_SUPPORTED。若使用以太网，取得 IP 后可直接调用 ek_http、
 * ek_sntp、ek_udp，无需先调用本文件的接口。
 * P4 采用 ESP-Hosted 3.0.9 的默认 Wi-Fi 功能，保持自动连接和自动重连选项关闭。
 * 首次启动会初始化共享的主从通信链路，stop 不会释放此链路，供其他功能复用。
 *
 * @code
 * #include "ek_wifi.h"
 * #include "esp_log.h"
 *
 * // 本地测试时修改这两个宏。量产时从配网流程取得凭据，勿提交真实密码。
 * #ifndef EK_WIFI_DEMO_SSID
 * #define EK_WIFI_DEMO_SSID ""
 * #endif
 * #ifndef EK_WIFI_DEMO_PASSWORD
 * #define EK_WIFI_DEMO_PASSWORD ""
 * #endif
 *
 * void demo_wifi(void)
 * {
 *     if (!EK_WIFI_DEMO_SSID[0] || !EK_WIFI_DEMO_PASSWORD[0]) {
 *         ESP_LOGI("wifi_demo", "请先填写网络名称和口令，跳过演示");
 *         return;
 *     }
 *     esp_err_t err = ek_wifi_sta_start(EK_WIFI_DEMO_SSID, EK_WIFI_DEMO_PASSWORD);
 *     // 开热点时改用 ek_wifi_ap_start(EK_WIFI_DEMO_SSID, EK_WIFI_DEMO_PASSWORD, 6)。
 *     if (err == ESP_ERR_NOT_SUPPORTED) {
 *         ESP_LOGI("wifi_demo", "当前 Wi-Fi 后端不支持此操作，跳过演示");
 *         return;
 *     }
 *     if (err != ESP_OK) {
 *         ESP_LOGE("wifi_demo", "启动失败 %s", esp_err_to_name(err));
 *         return;
 *     }
 *     esp_netif_ip_info_t info;
 *     err = ek_wifi_wait_ip(15000, &info);
 *     if (err == ESP_FAIL) {  // STA 模式明确断线后重试一次
 *         err = ek_wifi_sta_reconnect();
 *         if (err == ESP_OK) err = ek_wifi_wait_ip(15000, &info);
 *     }
 *     if (err == ESP_OK) {
 *         ESP_LOGI("wifi_demo", "本机 IP " IPSTR, IP2STR(&info.ip));
 *         // STA 模式可在此执行 SNTP、HTTP 或 UDP。需要常驻联网时延后 stop。
 *     } else {
 *         ESP_LOGW("wifi_demo", "网络未就绪 %s", esp_err_to_name(err));
 *     }
 *     err = ek_wifi_stop();
 *     if (err != ESP_OK) ESP_LOGE("wifi_demo", "关闭失败 %s", esp_err_to_name(err));
 * }
 * @endcode
 */
#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "esp_netif.h"
#include "esp_wifi_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 启动 STA 并发起连接。ESP_OK 仅表示请求已提交，需继续等待 IP。
 * @param ssid 以 NUL 结束的名称，长度 1～32 字节，中文按 UTF-8 字节计数。
 * @param password WPA2/WPA3 个人网络口令 8～63 字节。显式传 "" 连接开放网络。
 * @return 原样返回 NVS 或 Wi-Fi 错误。启动时初始化共享 NVS、网络栈、默认事件循环，
 *         不擦除 NVS。Wi-Fi 配置仅存 RAM。启动成功后，等待超时也应调用 stop。
 */
esp_err_t ek_wifi_sta_start(const char *ssid, const char *password);

/**
 * @brief 独立扫描附近的热点。临时启动 STA，阻塞执行一次扫描，自动清理并停止。
 *         无需 SSID 和密码，不尝试关联。运行中的 STA 或 AP 会导致 ESP_ERR_INVALID_STATE。
 * @param[out] out 调用者的记录数组，按信号强度递减排列。较大的数组建议用静态存储。
 * @param[in,out] count 输入为数组可容纳的条数，成功后为实际记录数，可能为 0。
 * 例如声明 static wifi_ap_record_t aps[10] 以及 uint16_t n = 10 后调用
 * ek_wifi_scan(aps, &n)。每次扫描前重置 n。可读取 aps[i].ssid、.rssi 和 .primary。
 */
esp_err_t ek_wifi_scan(wifi_ap_record_t *out, uint16_t *count);

/**
 * @brief 建立 WPA2-PSK 热点，最多 4 个终端。与 STA 互斥，默认 DHCP 服务由 IDF 提供。
 * @param ssid 热点名称，1～32 字节。
 * @param password 热点口令，8～63 字节，禁止空口令。
 * @param channel 2.4 GHz 信道 1～11。关闭 CONFIG_ESP_WIFI_SOFTAP_SUPPORT 时返回
 *                ESP_ERR_NOT_SUPPORTED。热点本身不提供互联网转发。
 */
esp_err_t ek_wifi_ap_start(const char *ssid, const char *password, uint8_t channel);

/**
 * @brief 等待 STA 获得 IPv4 或 SoftAP 网卡就绪。SoftAP 不等待客户端接入。
 * @param timeout_ms 等待毫秒数，0 表示只查一次，最大 INT32_MAX，按系统 tick 取整。
 * @param[out] out 可为 NULL。成功时输出本机 IPv4、网关和掩码。
 * @return ESP_ERR_TIMEOUT 表示等待期内未就绪，可再次等待。STA 断线返回
 *         ESP_FAIL，可调用 ek_wifi_sta_reconnect()。
 */
esp_err_t ek_wifi_wait_ip(uint32_t timeout_ms, esp_netif_ip_info_t *out);

/** @brief 仅在 STA 收到断线事件后调用。复用 RAM 中的配置，再次发起连接，随后等待 IP。 */
esp_err_t ek_wifi_sta_reconnect(void);

/** @brief 最近一次 STA 断线事件中的 WIFI_REASON_* 数值。未上报、重新启动或获得 IP 后返回 0。 */
uint8_t ek_wifi_disconnect_reason(void);

/**
 * @brief 停止 Wi-Fi 并释放本模块的网卡、事件句柄和驱动。未启动时调用也返回 ESP_OK。
 * 保留共享 NVS、网络栈和默认事件循环。若 2 秒内未收到停止事件，返回
 * ESP_ERR_TIMEOUT 并保留资源，此时应重试 stop，勿删除默认事件循环。
 */
esp_err_t ek_wifi_stop(void);

#ifdef __cplusplus
}
#endif
