#pragma once
#include "preferences.h"
#include "robot_ai.h"

// 读取失败也会填好本地自测默认值，绝不自动格式化分区。
// 返回 ESP_ERR_NVS_NOT_FOUND 表示首次开机，没有保存过配置。
esp_err_t settings_load(preferences_t *out);
// 整份数据写成单个版本化 NVS blob，提交后读回比对。只从设置任务调用。
esp_err_t settings_save(const preferences_t *data);
// 得到借用 data 中字符串的配置，使用期间不能改 data。每个阶段单独调用。
robot_ai_config_t settings_ai(const preferences_t *data, int service);
