#pragma once

#include "esp_err.h"
#include <stdint.h>
#include <stddef.h>
#include "esp_system.h"
#include "esp_chip_info.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file ek_system.h
 * @brief 在一个快照中记录芯片、SDK、复位原因、运行时间和 8 位寻址堆。
 * 适合在启动或内存告警时调用。字符串指向静态存储，无须释放。
 * revision 按 major * 100 + minor 编码，例如 301 是 v3.1。
 *
 * @code
 * #include "ek_system.h"
 * #include "esp_log.h"
 * #include <inttypes.h>
 * void demo_system(void)
 * {
 *     ek_system_info_t s;
 *     ESP_ERROR_CHECK(ek_system_snapshot(&s));
 *     ESP_LOGI("sys", "%s rev %u.%u | %s | uptime %" PRIu64 " ms | free %zu bytes",
 *              s.target, s.chip.revision / 100, s.chip.revision % 100,
 *              s.idf_version, s.uptime_ms, s.free_bytes);
 * }
 * @endcode
 */
typedef struct {
    const char *target;
    const char *idf_version;
    esp_chip_info_t chip;
    esp_reset_reason_t reset_reason;
    uint64_t uptime_ms;       ///< 从启动计时，深睡唤醒后重计，与 SNTP 无关。
    size_t free_bytes;        ///< 当前可用堆，可包含已配置的外部 RAM。
    size_t minimum_bytes;     ///< 各区域历史最低水位之和。
    size_t largest_block;     ///< 当前可一次分配的最大连续块。
} ek_system_info_t;

/** out 非空。采样期间其他任务可能分配内存，字段之间不保证原子性。 */
esp_err_t ek_system_snapshot(ek_system_info_t *out);

#ifdef __cplusplus
}
#endif
