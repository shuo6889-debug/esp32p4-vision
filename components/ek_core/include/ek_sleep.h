#pragma once

#include "esp_err.h"
#include <stdint.h>
#include "esp_sleep.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ek_sleep.h
 * @brief 使用定时唤醒，保留已启用的其他唤醒源。由一个任务独占定时唤醒配置。
 * 休眠前先处理网络连接、外设电源和未完成的写操作。其他唤醒源可能导致提前返回。
 * P4 板还需分别管理 C6、屏幕等器件的功耗。示例只进入浅睡。
 *
 * @code
 * #include "ek_sleep.h"
 * #include "esp_log.h"
 * void demo_sleep(void)
 * {
 *     uint32_t causes = 0;
 *     esp_err_t err = ek_sleep_light_ms(1000, &causes);
 *     if (err != ESP_OK) ESP_LOGE("sleep", "%s", esp_err_to_name(err));
 *     else if (causes & (1UL << ESP_SLEEP_WAKEUP_TIMER)) ESP_LOGI("sleep", "timer");
 * }
 * @endcode
 */
/** 请求浅睡 ms 毫秒。causes 可为 NULL，成功时写入唤醒源位图。返回后关闭定时唤醒。 */
esp_err_t ek_sleep_light_ms(uint32_t ms, uint32_t *causes);

/** 成功进入深睡便不返回，唤醒后从启动流程重新执行。先检查启动原因以避免循环休眠。
 *  在下一次 app_main 中用 esp_sleep_get_wakeup_causes() 判断唤醒位图。 */
esp_err_t ek_sleep_deep_ms(uint32_t ms);

#ifdef __cplusplus
}
#endif
