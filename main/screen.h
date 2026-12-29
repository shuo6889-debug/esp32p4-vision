#pragma once
#include <stdint.h>
#include "esp_err.h"

// 由 app_main 先打开共用的 2.5 V MIPI LDO3，再调用 screen_init 一次。
// 单一绘图任务在 screen_back() 上画完整帧，然后调用 screen_present()。
// 成功后旧指针归显示控制器使用，下一帧要重新取得指针。
esp_err_t screen_init(void);
uint16_t *screen_back(void);
esp_err_t screen_present(void);
