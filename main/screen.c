// 微雪 P4 DSI + 4.3 寸 ST7102，适配 IDF 6.1 的 DPI 接口。屏幕常驻，不热插拔。
#include "screen.h"
#include "esp_check.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_timer.h"
#include "hal/mipi_dsi_host_ll.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "st7102_init_cmds.h"

static const char *TAG = "st7102";
static esp_lcd_panel_handle_t lcd;
static esp_lcd_panel_io_handle_t io;
static esp_lcd_dsi_bus_handle_t dsi;
static SemaphoreHandle_t frame;
static void *fb[2];
static int back = 1;  // IDF 启动时扫描 fb[0]

// IDF 6.1 的 DBI 默认要求面板回 ACK，HAL 写 FIFO 时会一直忙等。
// 本屏仅在上电时写 DCS（VC0、8 位命令），不读寄存器。各次等待共用一条指令
// 的 100 ms 预算，异常时让主程序继续启动音频、相机和串口，不关闭看门狗。
static esp_err_t dcs_write(uint8_t cmd, const uint8_t *data, size_t n)
{
    if (n > UINT16_MAX - 1 || (n && !data)) return ESP_ERR_INVALID_ARG;
    dsi_host_dev_t *host = MIPI_DSI_LL_GET_HOST(0);
    int64_t deadline = esp_timer_get_time() + 100000;
    mipi_dsi_data_type_t type = MIPI_DSI_DT_DCS_SHORT_WRITE_0;
    uint16_t header = cmd;
    if (n == 1) {
        type = MIPI_DSI_DT_DCS_SHORT_WRITE_1;
        header |= (uint16_t)data[0] << 8;
    } else if (n > 1) {
        type = MIPI_DSI_DT_DCS_LONG_WRITE;
        header = n + 1;  // 长包字节数包含命令，末尾补齐的字节不计入
        for (size_t i = 0; i < header; ) {
            uint32_t word = 0;
            for (unsigned shift = 0; shift < 32 && i < header; shift += 8, ++i) {
                word |= (uint32_t)(i == 0 ? cmd : data[i - 1]) << shift;
            }
            while (mipi_dsi_host_ll_gen_is_write_fifo_full(host)) {
                if (esp_timer_get_time() >= deadline) goto timeout;
                vTaskDelay(1);
            }
            mipi_dsi_host_ll_gen_write_payload_fifo(host, word);
        }
    }
    while (mipi_dsi_host_ll_gen_is_cmd_fifo_full(host)) {
        if (esp_timer_get_time() >= deadline) goto timeout;
        vTaskDelay(1);
    }
    mipi_dsi_host_ll_gen_set_packet_header(host, 0, type, header >> 8, header & 0xff);
    while (!mipi_dsi_host_ll_gen_is_cmd_fifo_empty(host) ||
           !mipi_dsi_host_ll_gen_is_write_fifo_empty(host)) {
        if (esp_timer_get_time() >= deadline) goto timeout;
        vTaskDelay(1);
    }
    return ESP_OK;
timeout:
    ESP_LOGW(TAG, "DCS 0x%02x timeout, fifo=0x%x phy=0x%x", cmd,
             (unsigned)host->cmd_pkt_status.val, (unsigned)host->phy_status.val);
    return ESP_ERR_TIMEOUT;
}

static bool IRAM_ATTR on_frame(esp_lcd_panel_handle_t panel,
                               esp_lcd_dpi_panel_event_data_t *ev, void *ctx)
{
    BaseType_t wake = pdFALSE;
    xSemaphoreGiveFromISR(frame, &wake);
    return wake == pdTRUE;
}

esp_err_t screen_init(void)
{
    const esp_lcd_dsi_bus_config_t bus = {
        .bus_id = 0, .num_data_lanes = 2, .phy_clk_src = MIPI_DSI_PHY_CLK_SRC_DEFAULT,
        .lane_bit_rate_mbps = 820,
    };
    const esp_lcd_dbi_io_config_t dbi = {
        .virtual_channel = 0, .lcd_cmd_bits = 8, .lcd_param_bits = 8,
    };
    const esp_lcd_dpi_panel_config_t dpi = {
        .dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT, .dpi_clock_freq_mhz = 37.8f,
        .in_color_format = LCD_COLOR_FMT_RGB565, .out_color_format = LCD_COLOR_FMT_RGB565,
        .num_fbs = 2, .virtual_channel = 0,
        .video_timing = {
            .h_size = 480, .v_size = 800,
            .hsync_back_porch = 40, .hsync_pulse_width = 2, .hsync_front_porch = 40,
            .vsync_back_porch = 10, .vsync_pulse_width = 2, .vsync_front_porch = 310,
        },
    };
    frame = xSemaphoreCreateBinary();
    if (!frame) return ESP_ERR_NO_MEM;
    ESP_RETURN_ON_ERROR(esp_lcd_new_dsi_bus(&bus, &dsi), TAG, "DSI");
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_dbi(dsi, &dbi, &io), TAG, "DBI");
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_dpi(dsi, &dpi, &lcd), TAG, "DPI");
    // 只写方式兼容未接屏的裸板。发送成功仅说明 P4 在输出，不代表屏已接好。
    dsi_host_dev_t *host = MIPI_DSI_LL_GET_HOST(0);
    mipi_dsi_host_ll_enable_cmd_ack(host, false);
    mipi_dsi_host_ll_dpi_enable_frame_ack(host, false);
    ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_get_frame_buffer(lcd, 2, &fb[0], &fb[1]), TAG, "FB");
    const esp_lcd_dpi_panel_event_callbacks_t cb = { .on_frame_buf_complete = on_frame };
    ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_register_event_callbacks(lcd, &cb, NULL), TAG, "callback");

    // 转接板上电复位。按附件使用软件复位、默认方向、RGB565，J2 无需接 GPIO。
    const uint8_t zero = 0, fmt = 0x55;
    ESP_RETURN_ON_ERROR(dcs_write(0x01, NULL, 0), TAG, "reset");
    vTaskDelay(pdMS_TO_TICKS(120));
    ESP_RETURN_ON_ERROR(dcs_write(0xf0, &zero, 1), TAG, "page");
    ESP_RETURN_ON_ERROR(dcs_write(0x36, &zero, 1), TAG, "RGB");
    ESP_RETURN_ON_ERROR(dcs_write(0x3a, &fmt, 1), TAG, "565");
    for (size_t i = 0; i < lcd_init_cmds_size; ++i) {
        const st7102_lcd_init_cmd_t *p = &lcd_init_cmds[i];
        ESP_RETURN_ON_ERROR(dcs_write(p->cmd, p->data, p->data_bytes),
                            TAG, "cmd %02x", p->cmd);
        if (p->delay_ms) vTaskDelay(pdMS_TO_TICKS(p->delay_ms));
    }
    // 附件表末尾已有 0x11、0x29 和延时，进入视频模式后不用重复发命令。
    return esp_lcd_panel_init(lcd);
}

uint16_t *screen_back(void) { return fb[back]; }

esp_err_t screen_present(void)
{
    // 传入驱动自己的整帧地址。IDF 回写 cache 并在下次 DMA 帧边界切换。
    ESP_RETURN_ON_ERROR(esp_lcd_panel_draw_bitmap(lcd, 0, 0, 480, 800, fb[back]), TAG, "draw");
    xSemaphoreTake(frame, 0); // 丢掉提交前积累的帧完成信号
    // 等两个边界，规避提交与另一核 DMA 中断恰好重叠。超时后调用方停止绘制。
    for (int i = 0; i < 2; ++i)
        if (!xSemaphoreTake(frame, pdMS_TO_TICKS(150))) return ESP_ERR_TIMEOUT;
    back ^= 1;
    return ESP_OK;
}
