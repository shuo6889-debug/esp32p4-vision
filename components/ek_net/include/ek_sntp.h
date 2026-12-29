/**
 * @file ek_sntp.h
 * @brief 联网后执行一次 SNTP 对时。成功后用 time() 读取系统时间。
 *
 * 在已有网络连接和默认事件循环的普通任务中调用，域名服务器须可解析，
 * 并确保防火墙允许 UDP 123。对时完成后系统时钟继续运行，不会自动定期校时。
 *
 * @code
 * #include <time.h>
 * #include "ek_sntp.h"
 * #include "esp_log.h"
 *
 * void demo_sntp(void)
 * {
 *     esp_err_t err = ek_sntp_sync("pool.ntp.org", 15000);
 *     if (err != ESP_OK) {
 *         ESP_LOGW("sntp_demo", "校时失败 %s，稍后再试", esp_err_to_name(err));
 *         return;
 *     }
 *     time_t now = time(NULL);
 *     struct tm utc;
 *     char stamp[32];
 *     if (gmtime_r(&now, &utc) &&
 *         strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%SZ", &utc)) {
 *         ESP_LOGI("sntp_demo", "UTC %s", stamp);
 *     }
 * }
 * @endcode
 */
#pragma once

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 阻塞到对时成功或超时，返回前停止本次 SNTP 服务，不修改全局时区。
 * @param server NTP 服务器域名或 IP，1～253 字节，不带协议、端口或路径。
 * @param timeout_ms 等待时间为 1～INT32_MAX 毫秒，按 FreeRTOS tick 向上取整。
 * @return 成功返回 ESP_OK，超时返回 ESP_ERR_TIMEOUT。并发调用或已有 esp_netif
 *         SNTP 实例时返回 ESP_ERR_INVALID_STATE。不要与原生 lwIP SNTP 同时使用。
 */
esp_err_t ek_sntp_sync(const char *server, uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif
