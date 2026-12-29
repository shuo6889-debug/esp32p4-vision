#pragma once

#include <stddef.h>
#include <stdint.h>
#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file robot_cam.h
 * @brief 微雪 ESP32-P4-Module-DEV-KIT-A 配套 RPi Camera (B)，OV5647 双通道 MIPI-CSI。
 *
 * 本组件只有一个相机实例，所有调用须由同一任务串行执行。调用前由主程序打开
 * MIPI PHY 的 LDO3（2500 mV，屏幕和摄像头共用），初始化 SDA=7、SCL=8 的 I²C。
 * 组件只挂接相机设备，不接管总线和电源。摄像头排线需断电插拔，接 CSI 接口。
 *
 * 典型流程
 *   1. robot_cam_init(bus) 探测并配置传感器，默认保持停流。
 *   2. 预览时循环调用 robot_cam_preview(buf, 352, 264)，成功后交给屏幕。
 *   3. 收到拍照请求时调用 robot_cam_capture(jpeg, capacity, &len)，成功后只用 len 字节。
 *   4. 离开预览时调用 robot_cam_pause()。应用退出时再调用 robot_cam_deinit()。
 *
 * 初次开流或暂停后恢复时预热约 400 ms。预览期间持续开流，只有显式请求的帧会
 * 交给应用。仅拍单张时自动启停，不保存文件，也不在本组件内发起网络请求。
 */
// OV5647 有效区域 2592×1944，横纵各合并两个像素。这里是实际传给 ISP 的尺寸。
#define ROBOT_CAM_WIDTH           1296
#define ROBOT_CAM_HEIGHT          972
#define ROBOT_CAM_JPEG_MAX_BYTES  (512U * 1024U)
#define ROBOT_CAM_LIGHT_DEFAULT   3

/** 配置 OV5647（SCCB 7 位地址 0x36）、CSI、ISP 和硬件 JPEG 编码器。
 *  失败时回收已申请的资源。未检测到相机时返回 ESP_ERR_NOT_FOUND。
 *  不可重复初始化。bus 和 LDO3 必须保持有效，直至组件释放完毕。 */
esp_err_t robot_cam_init(i2c_master_bus_handle_t bus);

/** 修改相机亮度，范围 1～5，默认 3。影响预览和 JPEG，不改屏幕背光。
 *  由相机任务在两次取帧之间调用，例如 robot_cam_set_light(4)。 */
esp_err_t robot_cam_set_light(unsigned level);

/** 取得新的一张 1296×972 JPEG。jpg 可指向普通可写内存或 PSRAM，无特殊对齐要求。
 *  与预览共用白平衡和亮度。屏幕端镜像不影响返回的 JPEG，文字可按原方向识别。
 *  capacity 为字节数，推荐 ROBOT_CAM_JPEG_MAX_BYTES。失败时 *written 为 0，
 *  容量不足返回 ESP_ERR_INVALID_SIZE，不输出截断图片。已有预览流会继续运行。 */
esp_err_t robot_cam_capture(uint8_t *jpg, size_t capacity, size_t *written);

/** 取得新的一帧 RGB565。支持 1..1296 × 1..972，建议 352×264，比例 4:3。
 *  整帧缩放，不从中间裁剪。预览期间由 ISP 采样白平衡，增益用于后续帧。
 *  rgb565 由调用者提供，至少 width*height 个 uint16_t，连续行，无填充，小端。
 *  如要直接用 DMA 读取这块输出缓冲，显示端负责写回缓存并等待 DMA 结束再复用。 */
esp_err_t robot_cam_preview(uint16_t *rgb565, int width, int height);

/** 停止传感器输出和 CSI DMA，保留配置与缓冲区。可重复调用。 */
void robot_cam_pause(void);

/** 先停流，再释放图像处理、DMA、编码器和相机 SCCB 设备，保留共享 I²C 与 LDO3。 */
esp_err_t robot_cam_deinit(void);

#ifdef __cplusplus
}
#endif
