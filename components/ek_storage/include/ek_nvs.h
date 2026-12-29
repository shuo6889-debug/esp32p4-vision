/**
 * @file ek_nvs.h
 * @brief 默认 nvs 分区的键值存储，适合低频更新的配置、标志及校准参数。
 *
 * 命名空间和键名均为 1～15 个 ASCII 字节。仅用于普通任务。读改写或批量操作
 * 需由调用者串行化，同一个句柄使用期间不得并发关闭。写入后显式 commit，
 * 不依靠 close 保存数据。多次 set 与一次 commit 不构成可回滚的事务。
 *
 * @code
 * #include <stdbool.h>
 * #include "ek_nvs.h"
 * #include "esp_log.h"
 *
 * void demo_nvs(void)
 * {
 *     // 默认只读。首次测试可改为 true，仅在没有同名键时写入示例数据。
 *     const bool create_demo = false;
 *     nvs_handle_t h = 0;
 *     esp_err_t err = ek_nvs_open("ek_demo", create_demo ? NVS_READWRITE : NVS_READONLY, &h);
 *     if (err == ESP_ERR_NVS_NOT_FOUND) {
 *         ESP_LOGI("nvs_demo", "还没有示例命名空间");
 *         return;
 *     }
 *     if (err != ESP_OK) {
 *         ESP_LOGE("nvs_demo", "打开失败 %s", esp_err_to_name(err));
 *         return;
 *     }
 *     if (create_demo) {
 *         const uint8_t addr[] = { 0x12, 0x34, 0x56 };
 *         const char *keys[] = { "rate", "unit", "addr" };
 *         for (size_t i = 0; i < 3; ++i) {
 *             err = ek_nvs_find(h, keys[i], NULL);
 *             if (err == ESP_OK) {
 *                 ESP_LOGI("nvs_demo", "已有数据，跳过整组写入");
 *                 goto read_values;
 *             }
 *             if (err != ESP_ERR_NVS_NOT_FOUND) goto done;
 *         }
 *         err = ek_nvs_set_u32(h, "rate", 1000);
 *         if (err == ESP_OK) err = ek_nvs_set_str(h, "unit", "ms");
 *         if (err == ESP_OK) err = ek_nvs_set_blob(h, "addr", addr, sizeof(addr));
 *         if (err == ESP_OK) err = ek_nvs_commit(h);
 *         if (err != ESP_OK) goto done;
 *     }
 * read_values:
 *     {
 *         uint32_t rate;
 *         char unit[16];
 *         uint8_t addr[8];
 *         size_t len = 0, bytes = sizeof(addr);
 *         err = ek_nvs_get_u32(h, "rate", &rate);
 *         if (err == ESP_OK) err = ek_nvs_get_str(h, "unit", NULL, &len);
 *         if (err == ESP_OK && len > sizeof(unit)) err = ESP_ERR_INVALID_SIZE;
 *         if (err == ESP_OK) err = ek_nvs_get_str(h, "unit", unit, &len);
 *         if (err == ESP_OK) err = ek_nvs_get_blob(h, "addr", addr, &bytes);
 *         if (err == ESP_OK) {
 *             ESP_LOGI("nvs_demo", "周期 %lu %s，地址长度 %zu", (unsigned long)rate, unit, bytes);
 *         }
 *     }
 * done:
 *     if (err != ESP_OK) ESP_LOGW("nvs_demo", "操作失败 %s", esp_err_to_name(err));
 *     ek_nvs_close(&h);
 * }
 * @endcode
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "nvs.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 初始化共享 NVS 并打开命名空间。out 指向已置 0 的句柄。
 * @param mode NVS_READONLY 不创建缺失的命名空间。NVS_READWRITE 可创建并读写。
 * @return 未找到时返回 ESP_ERR_NVS_NOT_FOUND。版本不匹配、空间不足等错误
 *         原样返回。不会自动擦除分区，也不调用全局反初始化。
 */
esp_err_t ek_nvs_open(const char *ns, nvs_open_mode_t mode, nvs_handle_t *out);

/** @brief 查询任意类型的键。仅检查存在性时 type 可为 NULL，缺失返回 ESP_ERR_NVS_NOT_FOUND。 */
esp_err_t ek_nvs_find(nvs_handle_t h, const char *key, nvs_type_t *type);

/** @brief 读取无符号 32 位整数。类型不匹配返回 ESP_ERR_NVS_TYPE_MISMATCH。 */
esp_err_t ek_nvs_get_u32(nvs_handle_t h, const char *key, uint32_t *value);

/** @brief 新增或覆盖一个 32 位整数，写入后需 commit。 */
esp_err_t ek_nvs_set_u32(nvs_handle_t h, const char *key, uint32_t value);

/**
 * @brief 读取字符串，长度包含末尾 NUL。
 * @param data 传 NULL 只查询所需字节数。否则需指向可写缓冲区。
 * @param[in,out] len 读取时输入容量，成功输出实际长度。容量不足时返回
 *                    ESP_ERR_NVS_INVALID_LENGTH，并写回所需容量。
 */
esp_err_t ek_nvs_get_str(nvs_handle_t h, const char *key, char *data, size_t *len);

/** @brief 新增或覆盖字符串，含 NUL 最长 4000 字节，具体取决于连续空间。 */
esp_err_t ek_nvs_set_str(nvs_handle_t h, const char *key, const char *value);

/** @brief 按字节读取二进制数据。data=NULL 查询长度，len 规则同 get_str，不附加 NUL。 */
esp_err_t ek_nvs_get_blob(nvs_handle_t h, const char *key, void *data, size_t *len);

/** @brief 新增或覆盖非空二进制值。len 是字节数，建议定义稳定的序列化格式。 */
esp_err_t ek_nvs_set_blob(nvs_handle_t h, const char *key, const void *data, size_t len);

/** @brief 删除单个键。键不存在返回 ESP_ERR_NVS_NOT_FOUND。删除后也要 commit。 */
esp_err_t ek_nvs_erase_key(nvs_handle_t h, const char *key);

/** @brief 提交更改。检查返回值后再向上层报告保存成功。 */
esp_err_t ek_nvs_commit(nvs_handle_t h);

/** @brief 关闭并清零句柄。重复关闭已清零的句柄安全，不隐式提交。 */
esp_err_t ek_nvs_close(nvs_handle_t *h);

#ifdef __cplusplus
}
#endif
