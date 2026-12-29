#include "ek_sntp.h"
#include <stdatomic.h>
#include <string.h>
#include "ek_net_ticks.h"
#include "esp_netif_sntp.h"

esp_err_t ek_sntp_sync(const char *server, uint32_t timeout_ms)
{
    // lwIP 直接引用服务器名，停止服务后也可能保留指针，不能把调用方的栈地址传进去。
    static char hostname[254];
    static atomic_flag busy = ATOMIC_FLAG_INIT;
    if (!server || !*server || !timeout_ms || timeout_ms > INT32_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    size_t len = strnlen(server, sizeof(hostname));
    if (len == sizeof(hostname)) return ESP_ERR_INVALID_ARG;
    if (atomic_flag_test_and_set(&busy)) return ESP_ERR_INVALID_STATE;
    memcpy(hostname, server, len + 1);
    esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG(hostname);
    esp_err_t err = esp_netif_sntp_init(&config);
    if (err == ESP_OK) {
        err = esp_netif_sntp_sync_wait(ek_net_ticks(timeout_ms));
        esp_netif_sntp_deinit();
    }
    atomic_flag_clear(&busy);
    return err;
}
