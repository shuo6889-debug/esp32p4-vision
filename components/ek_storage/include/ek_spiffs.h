/**
 * @file ek_spiffs.h
 * @brief 挂载 storage 分区，在 /storage 路径下按文件名读写小文件。
 *
 * 分区表需包含标签 storage、类型 data、子类型 spiffs 的分区。空白分区请先
 * 准备 SPIFFS 文件系统镜像。本组件在挂载失败时不会格式化，也不会清空文件。
 * 所有函数仅用于普通任务，重入时返回 ESP_ERR_INVALID_STATE。不要同时在本模块
 * 之外注册、卸载该分区或改写同一文件。写入和垃圾回收可能耗时数秒。
 *
 * @code
 * #include <stdbool.h>
 * #include "ek_spiffs.h"
 * #include "esp_log.h"
 *
 * void demo_spiffs(void)
 * {
 *     esp_err_t err = ek_spiffs_mount();
 *     if (err != ESP_OK) {
 *         ESP_LOGW("fs_demo", "请检查 storage 分区和文件系统镜像 %s", esp_err_to_name(err));
 *         return;
 *     }
 *     size_t total, used;
 *     err = ek_spiffs_info(&total, &used);
 *     if (err == ESP_OK) ESP_LOGI("fs_demo", "已用 %zu 字节，共 %zu 字节", used, total);
 *
 *     const bool create_demo = false;   // 设为 true 可创建示例文件，已有文件仍会保留
 *     if (create_demo) {
 *         const char text[] = "hello from ESP32\n";
 *         err = ek_spiffs_write("hello.txt", text, sizeof(text) - 1, 256, EK_SPIFFS_CREATE_NEW);
 *         if (err != ESP_OK) ESP_LOGW("fs_demo", "未新建文件 %s", esp_err_to_name(err));
 *     }
 *     char buf[257];
 *     size_t size;
 *     err = ek_spiffs_read("hello.txt", buf, sizeof(buf) - 1, &size);
 *     if (err == ESP_OK) {
 *         buf[size] = '\0';  // 读取文本时预留并自行补上 NUL
 *         ESP_LOGI("fs_demo", "读到 %zu 字节", size);
 *     } else if (err == ESP_ERR_INVALID_SIZE) {
 *         ESP_LOGW("fs_demo", "请提供至少 %zu 字节的正文缓冲区", size);
 *     } else {
 *         ESP_LOGW("fs_demo", "读取失败 %s", esp_err_to_name(err));
 *     }
 *     err = ek_spiffs_unmount();
 *     if (err != ESP_OK) ESP_LOGE("fs_demo", "卸载失败 %s", esp_err_to_name(err));
 * }
 * @endcode
 */
#pragma once

#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    EK_SPIFFS_CREATE_NEW = 0, /**< 仅新建，已存在时返回 ESP_ERR_NOT_ALLOWED。 */
    EK_SPIFFS_APPEND,         /**< 追加到末尾，缺失时创建。 */
    EK_SPIFFS_REPLACE,        /**< 清空旧内容再写入，缺失时创建。 */
} ek_spiffs_mode_t;

/** @brief 挂载 storage 分区。重复挂载返回 ESP_ERR_INVALID_STATE。 */
esp_err_t ek_spiffs_mount(void);

/** @brief 卸载本模块挂载的文件系统。调用前应确保所有外部文件描述符都已关闭。 */
esp_err_t ek_spiffs_unmount(void);

/** @brief 查询文件系统总容量和已用容量，单位为字节。预留垃圾回收空间，避免写满。 */
esp_err_t ek_spiffs_info(size_t *total, size_t *used);

/**
 * @brief 读取整个文件，不附加 NUL。文件不存在返回 ESP_ERR_NOT_FOUND。
 * @param name 仅文件名，如 "config.json"。不含目录或斜杠，默认最长 30 字节。
 * @param data 接收缓冲区。传 NULL 且 capacity 为 0 时只查询长度。
 * @param capacity 缓冲区可写字节数。容量不足时不读取，返回 ESP_ERR_INVALID_SIZE。
 * @param[out] size 文件字节数，容量不足时亦有效。失败时不要使用部分读入的内容。
 */
esp_err_t ek_spiffs_read(const char *name, void *data, size_t capacity, size_t *size);

/**
 * @brief 写入 size 字节并执行 fsync。name 与读取规则一致，data 可含零字节。
 * @param max_file_size 写完后的文件总长度上限，1～INT32_MAX 字节。追加时包含原内容。
 * @param mode 显式选择新建、追加或覆盖。超出长度上限返回 ESP_ERR_INVALID_SIZE。
 * @warning 覆盖和追加均无事务保护。写入失败或突然断电可能留下部分数据。
 */
esp_err_t ek_spiffs_write(const char *name, const void *data, size_t size,
                          size_t max_file_size, ek_spiffs_mode_t mode);

#ifdef __cplusplus
}
#endif
