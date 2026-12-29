#include "robot_cam.h"
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "sdkconfig.h"
#include "esp_attr.h"
#include "esp_cache.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_cam_ctlr.h"
#include "esp_cam_ctlr_csi.h"
#include "esp_cam_sensor.h"
#include "esp_sccb_intf.h"
#include "esp_sccb_i2c.h"
#include "ov5647.h"
#include "driver/isp.h"
#include "driver/jpeg_encode.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#if !CONFIG_CAMERA_OV5647_MIPI_RAW10_1280X960_BINNING_45FPS
#error "Enable CONFIG_CAMERA_OV5647_MIPI_RAW10_1280X960_BINNING_45FPS in esp_cam_sensor"
#endif

#define RGB_BYTES       (ROBOT_CAM_WIDTH * ROBOT_CAM_HEIGHT * sizeof(uint16_t))
#define WARMUP_MS       400
#define FRAME_WAIT_MS   1000
#define CHECK(call)     ESP_RETURN_ON_ERROR((call), TAG, "%s", #call)

static const char *TAG = "robot_cam";

typedef struct {
    esp_sccb_io_handle_t sccb;
    esp_cam_sensor_device_t *sensor;
    esp_cam_ctlr_handle_t csi;
    isp_proc_handle_t isp;
    isp_awb_ctlr_t awb;
    jpeg_encoder_handle_t encoder;
    uint16_t *frame;
    uint8_t *jpeg;
    size_t jpeg_size;
    StaticSemaphore_t sem_storage;
    SemaphoreHandle_t ready;
    atomic_uint requested;
    bool initialized;
    bool csi_enabled;
    bool isp_enabled;
    bool gamma_enabled;
    bool demosaic_enabled;
    bool ccm_enabled;
    bool awb_enabled;
    unsigned wb_samples, wb_frames, wb_failures;
    float wb_r, wb_b;
    bool csi_started;
    bool sensor_started;
} cam_state_t;

// 中断只使用片内内存中的控制字段，像素缓存本身位于 PSRAM。
static DRAM_ATTR cam_state_t cam;

/*
 * IDF 6.1 的 CSI 在通知上一帧完成前就已经选好下一块 DMA 目标。
 * 默认为驱动自带的备用帧，只在收到一个请求时借出 frame 一次。下一次回调
 * 会自动回到备用帧。因此即便 JPEG 编码或屏幕刷新慢于相机也不会读到撕裂帧。
 * 首次启动时此回调也会在任务上下文被调用，不在这里调用 FromISR 接口。
 */
static bool IRAM_ATTR next_buffer(esp_cam_ctlr_handle_t ctlr, esp_cam_ctlr_trans_t *t, void *ctx)
{
    (void)ctlr;
    cam_state_t *c = ctx;
    if (atomic_exchange_explicit(&c->requested, 0, memory_order_acquire)) {
        t->buffer = c->frame;
        t->buflen = RGB_BYTES;
        // v6.1 CSI 在覆盖 received_size 之前会把它作为 M2C 同步长度，固定帧长可提前给出。
        t->received_size = RGB_BYTES;
    } else {
        t->buffer = NULL;
        t->buflen = 0;
    }
    return false;
}

static bool IRAM_ATTR frame_done(esp_cam_ctlr_handle_t ctlr, esp_cam_ctlr_trans_t *t, void *ctx)
{
    (void)ctlr;
    cam_state_t *c = ctx;
    BaseType_t wake = pdFALSE;
    if (t->buffer == c->frame && t->received_size == RGB_BYTES) {
        xSemaphoreGiveFromISR(c->ready, &wake);
    }
    return wake == pdTRUE;
}

// 传感器停止输出时调整窗口。保留乐鑫 1280×960 模式的 PLL、总行长、
// 总帧长、2×2 合并、曝光及方向，只放开读出边界并修改实际输出宽高。
// OV5647 的外圈包含无效像素，窗口终点是闭区间；完整有效区为 2592×1944。
// 参考 Linux drivers/media/i2c/ov5647.c 的全视场合并模式。实机回读
// 确认后才允许启动 CSI，防止传感器与 DMA 对每行字节数的理解不同。
static esp_err_t set_full_window(void)
{
    static const struct { uint16_t addr; uint8_t value; } regs[] = {
        {0x3800,0}, {0x3801,0}, {0x3802,0}, {0x3803,0},
        {0x3804,0x0a}, {0x3805,0x3f}, {0x3806,0x07}, {0x3807,0xa3},
        {0x3808,ROBOT_CAM_WIDTH >> 8}, {0x3809,ROBOT_CAM_WIDTH & 0xff},
        {0x380a,ROBOT_CAM_HEIGHT >> 8}, {0x380b,ROBOT_CAM_HEIGHT & 0xff},
        {0x3810,0}, {0x3811,12}, {0x3812,0}, {0x3813,6},
    };
    for (unsigned i=0; i<sizeof(regs)/sizeof(regs[0]); ++i) {
        esp_cam_sensor_reg_val_t r = {.regaddr=regs[i].addr, .value=regs[i].value};
        CHECK(esp_cam_sensor_ioctl(cam.sensor,ESP_CAM_SENSOR_IOC_S_REG,&r));
    }
    for (unsigned i=0; i<sizeof(regs)/sizeof(regs[0]); ++i) {
        esp_cam_sensor_reg_val_t r = {.regaddr=regs[i].addr};
        CHECK(esp_cam_sensor_ioctl(cam.sensor,ESP_CAM_SENSOR_IOC_G_REG,&r));
        ESP_RETURN_ON_FALSE(r.value == regs[i].value,ESP_ERR_INVALID_RESPONSE,TAG,
                            "window readback mismatch at 0x%04x: got 0x%02x expected 0x%02x",
                            regs[i].addr,(unsigned)r.value,regs[i].value);
    }
    for (unsigned axis=0; axis<2; ++axis) {
        esp_cam_sensor_reg_val_t step = {.regaddr=0x3814+axis};
        esp_cam_sensor_reg_val_t bin = {.regaddr=0x3820+axis};
        CHECK(esp_cam_sensor_ioctl(cam.sensor,ESP_CAM_SENSOR_IOC_G_REG,&step));
        CHECK(esp_cam_sensor_ioctl(cam.sensor,ESP_CAM_SENSOR_IOC_G_REG,&bin));
        ESP_RETURN_ON_FALSE(step.value == 0x31 && (bin.value & 1), ESP_ERR_INVALID_RESPONSE,
                            TAG,"OV5647 binning not active on axis %u",axis);
    }
    ESP_LOGI(TAG,"OV5647 window verified: (0,0)-(2623,1955), bin=2x2, RAW10 %dx%d",
             ROBOT_CAM_WIDTH,ROBOT_CAM_HEIGHT);
    return ESP_OK;
}

static esp_err_t configure_sensor(i2c_master_bus_handle_t bus,
                                  const esp_cam_sensor_format_t **selected)
{
    const sccb_i2c_config_t io = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = OV5647_SCCB_ADDR,
        .scl_speed_hz = 100000,
        .addr_bits_width = 16,
        .val_bits_width = 8,
    };
    CHECK(sccb_new_i2c_io(bus, &io, &cam.sccb));
    esp_cam_sensor_config_t sensor_cfg = {
        .sccb_handle = cam.sccb, .sensor_port = ESP_CAM_SENSOR_MIPI_CSI,
        // 套餐模组自带参考时钟，主板未把复位和掉电信号引到可控 GPIO。
        .reset_pin = -1, .pwdn_pin = -1, .xclk_pin = -1,
    };
    cam.sensor = ov5647_detect(&sensor_cfg);
    ESP_RETURN_ON_FALSE(cam.sensor, ESP_ERR_NOT_FOUND, TAG,
                        "OV5647 not found at 0x36; check CSI cable and I2C GPIO7/8");

    esp_cam_sensor_format_array_t list = {0};
    CHECK(esp_cam_sensor_query_format(cam.sensor, &list));
    for (size_t i = 0; i < list.count; ++i) {
        const esp_cam_sensor_format_t *f = &list.format_array[i];
        // 先使用依赖自带的基础时序，再在待机状态下扩展窗口。无需改 managed_components。
        if (f->port == ESP_CAM_SENSOR_MIPI_CSI && f->format == ESP_CAM_SENSOR_PIXFORMAT_RAW10 &&
            f->width == 1280 && f->height == 960 &&
            f->fps == 45 && f->mipi_info.lane_num == 2) {
            CHECK(esp_cam_sensor_set_format(cam.sensor, f));
            *selected = f;
            ESP_LOGI(TAG, "base timing: %s, %u Mbps/lane", f->name, (unsigned)(f->mipi_info.mipi_clk / 1000000));
            return set_full_window();
        }
    }
    return ESP_ERR_NOT_SUPPORTED;
}

// 按档位同时调整传感器自动曝光目标和 ISP 伽马。保持 0 和 255 两端不变。
// esp_isp_gamma_fill_curve_points 同步调用回调，参数只在相机任务中使用。
static float gamma_exponent;
static uint32_t gamma_curve(uint32_t x)
{
    return (uint32_t)(255.0f * powf((float)x / 255.0f, gamma_exponent) + 0.5f);
}

static esp_err_t apply_light(unsigned level)
{
    static const struct { int ae; float gamma; } settings[] = {
        {68,0.82f}, {80,0.72f}, {100,0.60f}, {114,0.52f}, {128,0.46f}
    };
    if (level < 1 || level > 5) return ESP_ERR_INVALID_ARG;
    int target = settings[level-1].ae;
    CHECK(esp_cam_sensor_set_para_value(cam.sensor, ESP_CAM_SENSOR_EXPOSURE_VAL,
                                        &target, sizeof(target)));
    gamma_exponent = settings[level-1].gamma;
    isp_gamma_curve_points_t curve = {0};
    CHECK(esp_isp_gamma_fill_curve_points(gamma_curve, &curve));
    CHECK(esp_isp_gamma_configure(cam.isp, COLOR_COMPONENT_R, &curve));
    CHECK(esp_isp_gamma_configure(cam.isp, COLOR_COMPONENT_G, &curve));
    CHECK(esp_isp_gamma_configure(cam.isp, COLOR_COMPONENT_B, &curve));
    ESP_LOGI(TAG,"camera light=%u/5 AE=%d gamma=%u/100",level,target,
             (unsigned)(gamma_exponent*100.0f+0.5f));
    return ESP_OK;
}

esp_err_t robot_cam_set_light(unsigned level)
{
    if (!cam.initialized) return ESP_ERR_INVALID_STATE;
    return apply_light(level);
}

// P4 v1.3 没有 v3 的独立 WBG 单元。用 ISP 颜色校正矩阵的对角线调增益，
// 不改变 Bayer 顺序。预览和 JPEG 共用此处的硬件校正，屏幕文字不受影响。
static esp_err_t set_wb(float red, float blue)
{
    const esp_isp_ccm_config_t matrix = {
        .matrix = {{red,0,0}, {0,0.98f,0}, {0,0,blue}},
    };
    CHECK(esp_isp_ccm_configure(cam.isp, &matrix));
    cam.wb_r = red;
    cam.wb_b = blue;
    return ESP_OK;
}

static void start_wb(void)
{
    cam.wb_samples = cam.wb_frames = cam.wb_failures = 0;
    // 初始轻微补红、蓝。若光线太暗或没有足够中性参考点，保持上次增益。
    if (set_wb(1.16f,1.18f) != ESP_OK || esp_isp_ccm_enable(cam.isp) != ESP_OK) {
        ESP_LOGW(TAG,"CCM unavailable, continuing preview");
        return;
    }
    cam.ccm_enabled = true;
    const esp_isp_awb_config_t cfg = {
        .sample_point = ISP_AWB_SAMPLE_POINT_0,  // 在矩阵校正前测量，防止二次补偿
        .window = {
            .top_left = {.x=ROBOT_CAM_WIDTH/8, .y=ROBOT_CAM_HEIGHT/8},
            .btm_right = {.x=ROBOT_CAM_WIDTH*7/8-1, .y=ROBOT_CAM_HEIGHT*7/8-1},
        },
        .white_patch = {
            .luminance = {.min=75,.max=630},
            .red_green_ratio = {.min=0.48f,.max=1.28f},
            .blue_green_ratio = {.min=0.48f,.max=1.28f},
        },
    };
    if (esp_isp_new_awb_controller(cam.isp,&cfg,&cam.awb) == ESP_OK &&
        esp_isp_awb_controller_enable(cam.awb) == ESP_OK) {
        cam.awb_enabled = true;
    } else {
        ESP_LOGW(TAG,"AWB statistics unavailable, using fixed correction");
    }
}

static float wb_target(uint32_t green, uint32_t channel)
{
    float k = 0.98f*(float)green/(float)channel;
    return k < 0.92f ? 0.92f : k > 1.85f ? 1.85f : k;
}

static void update_wb(void)
{
    if (!cam.awb_enabled || cam.wb_failures >= 3 || cam.wb_frames++ % 6 != 0) return;
    isp_awb_stat_result_t stats = {0};
    // 只读统计值，超时后保留当前增益，不让白平衡故障中断取景。
    if (esp_isp_awb_controller_get_oneshot_statistics(cam.awb,80,&stats) != ESP_OK) {
        if (++cam.wb_failures == 3) ESP_LOGW(TAG,"AWB paused, keeping previous gains");
        return;
    }
    cam.wb_failures = 0;
    if (stats.white_patch_num < 1500 || !stats.sum_r || !stats.sum_g || !stats.sum_b) return;
    const float rate = cam.wb_samples == 0 ? 0.60f : 0.22f;
    float red = cam.wb_r + rate * (wb_target(stats.sum_g,stats.sum_r) - cam.wb_r);
    float blue = cam.wb_b + rate * (wb_target(stats.sum_g,stats.sum_b) - cam.wb_b);
    if (set_wb(red,blue) == ESP_OK && ++cam.wb_samples == 1) {
        ESP_LOGI(TAG,"AWB active, ISP gain R/G/B = %u/98/%u percent",
                 (unsigned)(red*100+0.5f),(unsigned)(blue*100+0.5f));
    }
}

static esp_err_t configure_image_path(const esp_cam_sensor_format_t *f)
{
    // 速率和行同步取自当前格式描述，避免传感器驱动更新时沿用其他模式的参数。
    const esp_cam_ctlr_csi_config_t csi_cfg = {
        .ctlr_id = 0, .h_res = ROBOT_CAM_WIDTH, .v_res = ROBOT_CAM_HEIGHT,
        .data_lane_num = f->mipi_info.lane_num,
        .lane_bit_rate_mbps = f->mipi_info.mipi_clk / 1000000,
        // IDF 6.1 中这里描述 CSI 桥的格式。OV5647 实际发 RAW10，转换由下面的
        // ISP 完成，桥接收 ISP 输出的 RGB565，按原格式传给 DMA。P4 v1.x
        // 不支持桥内转换。两端按 16 bpp 声明，备用缓冲及回调长度才是完整一帧。
        .input_data_color_type = CAM_CTLR_COLOR_RGB565,
        .output_data_color_type = CAM_CTLR_COLOR_RGB565,
        .queue_items = 1, .bk_buffer_dis = false, .byte_swap_en = false,
    };
    CHECK(esp_cam_new_csi_ctlr(&csi_cfg, &cam.csi));
    size_t frame_bytes = 0;
    CHECK(esp_cam_ctlr_get_frame_buffer_len(cam.csi, &frame_bytes));
    ESP_RETURN_ON_FALSE(frame_bytes == RGB_BYTES, ESP_ERR_INVALID_SIZE, TAG,
                        "CSI buffer %u, expected %u", (unsigned)frame_bytes, (unsigned)RGB_BYTES);
    ESP_LOGI(TAG, "ISP RAW10 -> RGB565, CSI bridge pass-through, %u bytes/frame",
             (unsigned)frame_bytes);
    const esp_cam_ctlr_evt_cbs_t callbacks = {
        .on_get_new_trans = next_buffer, .on_trans_finished = frame_done,
    };
    CHECK(esp_cam_ctlr_register_event_callbacks(cam.csi, &callbacks, &cam));
    CHECK(esp_cam_ctlr_enable(cam.csi));
    cam.csi_enabled = true;

    // RAW10 的 Bayer 排列来自 OV5647 当前模式。保持镜头原有方向。
    const esp_isp_processor_cfg_t isp_cfg = {
        .clk_src = ISP_CLK_SRC_PLL160, .clk_hz = 160000000,
        .input_data_source = ISP_INPUT_DATA_SOURCE_CSI,
        .input_data_color_type = ISP_COLOR_RAW10,
        .output_data_color_type = ISP_COLOR_RGB565,
        .has_line_start_packet = f->mipi_info.line_sync_en,
        .has_line_end_packet = f->mipi_info.line_sync_en,
        .h_res = ROBOT_CAM_WIDTH, .v_res = ROBOT_CAM_HEIGHT,
        .bayer_order = COLOR_RAW_ELEMENT_ORDER_GBRG,
    };
    CHECK(esp_isp_new_processor(&isp_cfg, &cam.isp));
    CHECK(esp_isp_enable(cam.isp));
    cam.isp_enabled = true;

    const esp_isp_demosaic_config_t demosaic = {
        .grad_ratio = { .integer = 2, .decimal = 5 },
    };
    CHECK(esp_isp_demosaic_configure(cam.isp, &demosaic));
    CHECK(esp_isp_demosaic_enable(cam.isp));
    cam.demosaic_enabled = true;
    CHECK(apply_light(ROBOT_CAM_LIGHT_DEFAULT));
    CHECK(esp_isp_gamma_enable(cam.isp));
    cam.gamma_enabled = true;
    start_wb();
    return ESP_OK;
}

static esp_err_t allocate_buffers(void)
{
    // 分配器保证 PSRAM 缓存行和 JPEG 2D DMA 对齐。输入直接作为 CSI 采集目标，
    // 输出留出额外空间，避免高熵场景因编码器 DMA 输出空间不足而中止。
    size_t size = 0;
    const jpeg_encode_memory_alloc_cfg_t input = { .buffer_direction = JPEG_ENC_ALLOC_INPUT_BUFFER };
    const jpeg_encode_memory_alloc_cfg_t output = { .buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER };
    cam.frame = jpeg_alloc_encoder_mem(RGB_BYTES, &input, &size);
    if (!cam.frame || size < RGB_BYTES) return ESP_ERR_NO_MEM;
    cam.jpeg = jpeg_alloc_encoder_mem(RGB_BYTES, &output, &cam.jpeg_size);
    if (!cam.jpeg || cam.jpeg_size < RGB_BYTES) return ESP_ERR_NO_MEM;
    // calloc 产生的脏缓存不能在 DMA 写入之后再刷回。
    const int flags = ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE;
    CHECK(esp_cache_msync(cam.frame, size, flags));
    CHECK(esp_cache_msync(cam.jpeg, cam.jpeg_size, flags));
    return ESP_OK;
}

// 复用同一条硬件编码路径。除首尾标志外还核对 SOF0 中的尺寸，以免边缘被
// JPEG 引擎按 MCU 大小截短。扫描范围止于 SOS，绝不把压缩数据视为段头。
static esp_err_t encode_frame(unsigned quality, uint32_t *bytes)
{
    const jpeg_encode_cfg_t cfg = {
        .width = ROBOT_CAM_WIDTH, .height = ROBOT_CAM_HEIGHT,
        .src_type = JPEG_ENCODE_IN_FORMAT_RGB565,
        .sub_sample = JPEG_DOWN_SAMPLING_YUV420,
        .image_quality = quality,
    };
    *bytes = 0;
    CHECK(jpeg_encoder_process(cam.encoder, &cfg, (const uint8_t *)cam.frame,
                               RGB_BYTES, cam.jpeg, cam.jpeg_size, bytes));
    // IDF 已同步 DMA 压缩数据，JPEG 头由 CPU 填写。
    const uint8_t *p = cam.jpeg;
    const size_t n = *bytes;
    if (n < 4 || n > cam.jpeg_size || p[0] != 0xff || p[1] != 0xd8 ||
        p[n-2] != 0xff || p[n-1] != 0xd9) return ESP_ERR_INVALID_RESPONSE;
    size_t pos = 2;
    while (pos+4 <= n && p[pos] == 0xff) {
        if (p[pos+1] == 0xff) { ++pos; continue; }
        uint8_t id = p[pos+1];
        size_t len = ((size_t)p[pos+2]<<8) | p[pos+3];
        if (len < 2 || pos+2+len > n || id == 0xda) break;
        if (id == 0xc0 && len >= 8) {
            int h = (p[pos+5]<<8) | p[pos+6];
            int w = (p[pos+7]<<8) | p[pos+8];
            if (w == ROBOT_CAM_WIDTH && h == ROBOT_CAM_HEIGHT) return ESP_OK;
            break;
        }
        pos += 2+len;
    }
    return ESP_ERR_INVALID_RESPONSE;
}

esp_err_t robot_cam_init(i2c_master_bus_handle_t bus)
{
    if (!bus) return ESP_ERR_INVALID_ARG;
    if (cam.ready) return ESP_ERR_INVALID_STATE;
    cam.ready = xSemaphoreCreateBinaryStatic(&cam.sem_storage);
    if (!cam.ready) return ESP_ERR_NO_MEM;
    atomic_store(&cam.requested, 0);

    const esp_cam_sensor_format_t *format = NULL;
    const jpeg_encode_engine_cfg_t jpeg_cfg = { .timeout_ms = 1000 };
    esp_err_t err = configure_sensor(bus, &format);
    if (err == ESP_OK) err = allocate_buffers();
    if (err == ESP_OK) err = configure_image_path(format);
    if (err == ESP_OK) err = jpeg_new_encoder_engine(&jpeg_cfg, &cam.encoder);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "camera init failed: %s", esp_err_to_name(err));
        ESP_ERROR_CHECK_WITHOUT_ABORT(robot_cam_deinit());
        return err;
    }
    // 972 行不是 16 的整数倍。开流前用全零的内存验证编码器，不获取或传出照片。
    // 编码自检失败时仍可继续使用本地预览。
    uint32_t bytes = 0;
    memset(cam.frame,0,RGB_BYTES);
    if (encode_frame(80,&bytes) == ESP_OK) {
        ESP_LOGI(TAG,"JPEG self-test OK: black frame %dx%d",ROBOT_CAM_WIDTH,ROBOT_CAM_HEIGHT);
    } else {
        ESP_LOGW(TAG,"JPEG self-test failed, preview still available");
    }
    cam.initialized = true;
    return ESP_OK;
}

static esp_err_t stop_stream(void)
{
    atomic_store(&cam.requested, 0);
    esp_err_t err = ESP_OK;
    if (cam.sensor_started) {
        int off = 0;
        err = esp_cam_sensor_ioctl(cam.sensor, ESP_CAM_SENSOR_IOC_S_STREAM, &off);
        if (err == ESP_OK) cam.sensor_started = false;
        // 预留两个帧周期，让在途的一帧离开 CSI，之后才关闭 DMA。
        vTaskDelay(pdMS_TO_TICKS(40) + 1);
    }
    if (cam.csi_started) {
        esp_err_t ret = esp_cam_ctlr_stop(cam.csi);
        if (ret == ESP_OK) cam.csi_started = false;
        if (err == ESP_OK) err = ret;
    }
    return err;
}

void robot_cam_pause(void)
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(stop_stream());
}

static esp_err_t start_stream(void)
{
    if (cam.csi_started && cam.sensor_started) return ESP_OK;
    if (cam.csi_started || cam.sensor_started) CHECK(stop_stream());
    CHECK(esp_cam_ctlr_start(cam.csi));
    cam.csi_started = true;
    int on = 1;
    cam.sensor_started = true;  // 即使 I²C 写应答丢失也走停流回滚路径。
    CHECK(esp_cam_sensor_ioctl(cam.sensor, ESP_CAM_SENSOR_IOC_S_STREAM, &on));
    vTaskDelay(pdMS_TO_TICKS(WARMUP_MS) + 1);
    return ESP_OK;
}

static esp_err_t get_frame(void)
{
    if (!cam.initialized) return ESP_ERR_INVALID_STATE;
    esp_err_t err = start_stream();
    if (err == ESP_OK) {
        // 清除上次超时后可能迟到的完成事件，随后只接收下一张完整帧。
        xSemaphoreTake(cam.ready, 0);
        atomic_store_explicit(&cam.requested, 1, memory_order_release);
        if (xSemaphoreTake(cam.ready, pdMS_TO_TICKS(FRAME_WAIT_MS)) == pdTRUE) {
            // 采集结束后从 PSRAM 重新读取，避免 CPU 或 JPEG 驱动看到旧帧。
            err = esp_cache_msync(cam.frame, RGB_BYTES, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
        } else {
            ESP_LOGE(TAG, "CSI frame timeout; check ribbon cable, MIPI LDO3 and sensor clock");
            err = ESP_ERR_TIMEOUT;
        }
    }
    if (err != ESP_OK) robot_cam_pause();
    return err;
}

esp_err_t robot_cam_capture(uint8_t *jpg, size_t capacity, size_t *written)
{
    if (!written) return ESP_ERR_INVALID_ARG;
    *written = 0;
    if (!jpg || !capacity) return ESP_ERR_INVALID_ARG;
    const bool keep_running = cam.csi_started && cam.sensor_started;
    CHECK(get_frame());
    if (!keep_running) CHECK(stop_stream());

    const uint8_t qualities[] = {80, 64, 48};
    for (size_t i = 0; i < sizeof(qualities) / sizeof(qualities[0]); ++i) {
        uint32_t bytes = 0;
        CHECK(encode_frame(qualities[i], &bytes));
        if (bytes > capacity || bytes > ROBOT_CAM_JPEG_MAX_BYTES) continue;
        memcpy(jpg, cam.jpeg, bytes);
        *written = bytes;
        return ESP_OK;
    }
    return ESP_ERR_INVALID_SIZE;
}

static inline uint16_t average_four(uint16_t a, uint16_t b, uint16_t c, uint16_t d)
{
    // 红蓝相隔足够远，可以平行累加。绿色单独处理，避免不同颜色间的进位。
    const unsigned rb = (a & 0xf81fu) + (b & 0xf81fu) + (c & 0xf81fu) + (d & 0xf81fu);
    const unsigned g = (a & 0x07e0u) + (b & 0x07e0u) + (c & 0x07e0u) + (d & 0x07e0u);
    return (uint16_t)(((rb >> 2) & 0xf81fu) | ((g >> 2) & 0x07e0u));
}

esp_err_t robot_cam_preview(uint16_t *rgb565, int width, int height)
{
    if (!rgb565 || width <= 0 || height <= 0 ||
        width > ROBOT_CAM_WIDTH || height > ROBOT_CAM_HEIGHT) return ESP_ERR_INVALID_ARG;
    CHECK(get_frame());
    update_wb();
    if (width * 2 <= ROBOT_CAM_WIDTH && height * 2 <= ROBOT_CAM_HEIGHT) {
        // 每个输出像素取对应区域的 4 个样本，覆盖完整视场，避免只截取中间区域。
        // 每一列的映射只算一次，可复用在多行，避免在内层做除法。
        uint16_t left[ROBOT_CAM_WIDTH / 2];
        const int dx = ROBOT_CAM_WIDTH / (2 * width);
        const int dy = ROBOT_CAM_HEIGHT / (2 * height);
        for (int x = 0; x < width; ++x)
            left[x] = ((4*x+1)*ROBOT_CAM_WIDTH)/(4*width);
        for (int y = 0; y < height; ++y) {
            int row = ((4*y+1)*ROBOT_CAM_HEIGHT)/(4*height);
            const uint16_t *top = cam.frame + row * ROBOT_CAM_WIDTH;
            const uint16_t *bottom = top + dy * ROBOT_CAM_WIDTH;
            for (int x = 0; x < width; ++x) {
                unsigned i = left[x];
                *rgb565++ = average_four(top[i], top[i + dx], bottom[i], bottom[i + dx]);
            }
        }
    } else if (width == ROBOT_CAM_WIDTH && height == ROBOT_CAM_HEIGHT) {
        memcpy(rgb565, cam.frame, RGB_BYTES);
    } else {
        // 其他大小按最近邻缩放，比例不同会拉伸。
        for (int y = 0; y < height; ++y) {
            const uint16_t *row = cam.frame + (y * ROBOT_CAM_HEIGHT / height) * ROBOT_CAM_WIDTH;
            for (int x = 0; x < width; ++x) *rgb565++ = row[x * ROBOT_CAM_WIDTH / width];
        }
    }
    return ESP_OK;
}

esp_err_t robot_cam_deinit(void)
{
    if (!cam.ready) return ESP_OK;
    cam.initialized = false;
    // 每一步成功后再清空句柄。若停流失败，保留 DMA 目标，允许调用者重试。
    CHECK(stop_stream());
    if (cam.encoder) {
        CHECK(jpeg_del_encoder_engine(cam.encoder));
        cam.encoder = NULL;
    }
    if (cam.awb_enabled) {
        CHECK(esp_isp_awb_controller_disable(cam.awb));
        cam.awb_enabled = false;
    }
    if (cam.awb) {
        CHECK(esp_isp_del_awb_controller(cam.awb));
        cam.awb = NULL;
    }
    if (cam.ccm_enabled) {
        CHECK(esp_isp_ccm_disable(cam.isp));
        cam.ccm_enabled = false;
    }
    if (cam.gamma_enabled) {
        CHECK(esp_isp_gamma_disable(cam.isp));
        cam.gamma_enabled = false;
    }
    if (cam.demosaic_enabled) {
        CHECK(esp_isp_demosaic_disable(cam.isp));
        cam.demosaic_enabled = false;
    }
    if (cam.isp_enabled) {
        CHECK(esp_isp_disable(cam.isp));
        cam.isp_enabled = false;
    }
    if (cam.isp) {
        CHECK(esp_isp_del_processor(cam.isp));
        cam.isp = NULL;
    }
    if (cam.csi_enabled) {
        CHECK(esp_cam_ctlr_disable(cam.csi));
        cam.csi_enabled = false;
    }
    if (cam.csi) {
        CHECK(esp_cam_ctlr_del(cam.csi));
        cam.csi = NULL;
    }
    if (cam.sensor) {
        CHECK(esp_cam_sensor_del_dev(cam.sensor));
        cam.sensor = NULL;
    }
    if (cam.sccb) {
        CHECK(esp_sccb_del_i2c_io(cam.sccb));
        cam.sccb = NULL;
    }
    free(cam.jpeg);
    free(cam.frame);
    cam.jpeg = NULL;
    cam.frame = NULL;
    vSemaphoreDelete(cam.ready);
    cam.ready = NULL;
    return ESP_OK;
}
