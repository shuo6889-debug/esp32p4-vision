# 模块使用说明

## 主程序结构

读 [main.c](../main/main.c) 时可先看 `app_main` 和 `exchange`。启动时读取独立的 settings 分区，打开 GPIO7/8 上唯一的 I²C 主机，再开启 LDO3，依次初始化屏幕、触摸、ES8311 和 OV5647。声音采用 16 kHz、16 位有符号小端单声道，接口里的长度按采样点计。

| 任务 | 职责 | 关键约束 |
|---|---|---|
| screen | 显示状态、相机画面、转写和回答 | 只由它绘制两块 RGB565 帧缓冲，等待 DMA 完成再复用 |
| touch / console | 触摸和串口控制 | 连续三次无触点才判松手，连续五次触摸错误取消触摸录音。首帧成功前不接受触摸按键 |
| camera | 预览和拍照 | 相机驱动一次只由一个任务访问，录音松手后用信号量请求拍摄 |
| dialog | 录音、STT、问答、TTS、播放 | 录放互斥，语音和照片不自动重传 |
| network | 接收设置操作、扫描、保存、联网、校时与模型测试 | Wi-Fi 未开启时阻塞等待通知，扫描结束只恢复已保存网络。设置与会话互斥 |

项目直接复用了 `ek_i2c`、`ek_i2s`、`ek_wifi` 和 `ek_sntp`。通用封装仍在 [components](../components) 的 `ek_*` 目录，中文 API 用法在各组件的 include 目录中。音视频、AI 三个组件均可独立复制到其他 IDF 工程，迁移时也要带上依赖和 sdkconfig 选项。

## 设置的数据流

- [panel.c](../main/panel.c) 管理页面和临时草稿。[panel_draw.inc](../main/panel_draw.inc) 使用现有字库和绘图函数。坐标定义在 [panel.h](../main/panel.h)。页面只提交操作请求，网络任务在锁外执行耗时步骤。
- [preferences.c](../main/preferences.c) 定义参数校验、默认值、地址变化后清理密钥以及相同根地址的借用顺序。[providers.def](../main/providers.def) 由 C 和 Python 共用，每行按阶段、名称、根地址、模型、协议、图片能力、音色排列。阶段 0/1/2 代表对话、识别、合成。协议 0/1/2/3 代表 Chat、Responses、Gemini、Claude。
- [settings.c](../main/settings.c) 读取 `settings/robot/cfg_v2`，兼容原有八字符串格式。第一次读取旧格式只在内存转换，保存时写入新记录，提交、回读核对后再移除本应用旧字段。读取失败回落本机录放，不自动格式化。分区明文，须按实际产品要求保护凭据。
- `preferences_t` 由 12 个单字节参数、33+64 字节网络字段、三组 257+161+1025 字节服务参数和 161 字节音色组成，共 4599 字节。改变布局需更新版本、迁移函数、[电脑序列化](../configure.py)与[主机测试](../tools/settings_test/run.py)。电脑窗口按完整配置生成 NVS V2 镜像，不读取旧值。
- 保存时先校验完整草稿，读回成功后替换运行配置，更新音量、增益、镜像和相机亮度，清除本机历史与附图开关。网络参数变化或尚未在线时重新连接。`JOB_TEST` 只发送固定文字，不影响对话队列，模型调用不会与普通会话并发。
- 新增平台可先进入自定义配置测试地址、协议和模型。若有新协议，需要在 [ai_protocol.c](../components/robot_ai/ai_protocol.c) 增加路径、系统提示、历史、图像编码和回复解析，在 [ai_http.c](../components/robot_ai/ai_http.c) 增加认证头，同时调整两端协议枚举、校验与测试。

## 屏幕与触摸

本工程仅在 P4 端用 DCS 写入初始化表。IDF 6.1 默认请求面板应答，未接屏时可能堵住后续命令。创建 DBI、DPI 后，工程通过 `esp_hal_lcd` 关闭命令和帧应答请求。私有函数 `dcs_write` 按 VC0 发送短包和长包，每条命令共用 100 ms 的 FIFO 等待预算。超时会打印对应命令及状态寄存器，主程序继续提供其他功能。切换 IDF 大版本时需重新核对 LL 接口。该改动没有修改本机 SDK 或关闭任务看门狗。

显示发送和触摸探测相互独立。仅凭 0x55 不应答无法判断屏幕是否连接，因此无触摸时仍输出画面。程序在 0x36 探测到应答后才分配相机缓冲并识别 OV5647。串口输入 `?` 读取运行状态，字段见[串口说明](WIRING.md)。

- [screen.c](../main/screen.c) 使用 IDF 6.1 原生 DSI、DBI、DPI，按用户资料顺序软件复位，设置 0x36 和 0x3A，再逐条下发 [st7102_init_cmds.h](../main/st7102_init_cmds.h) 的命令和延时。旧例程的像素格式字段已换成 `in_color_format`、`out_color_format`。一块帧缓冲为 768,000 字节，整帧提交后交给驱动做 cache 同步。
- [touch.h](../main/touch.h) 用同一条 I²C 总线读取 0x55。参考[乐鑫 ST7123 协议实现](https://github.com/espressif/esp-iot-solution/tree/master/components/display/lcd_touch/esp_lcd_touch_st7123)。无触点和读失败要分别处理。
- [ui.c](../main/ui.c) 的 `ui_draw` 和 `ui_hit` 分别负责绘制与命中测试。更改按钮位置时同步调整两个函数。字库是从 Noto Sans SC 生成的 24×24、2 位灰度点阵，覆盖常用简繁汉字、数字、英文和标点。未收录的字符会显示为问号。参见 [OFL 授权](../OFL.txt)。
- 如需重制字库，在普通 Python 环境安装 Pillow、fonttools，执行 `python tools/font.py C:/Windows/Fonts/NotoSansSC-VF.ttf`。更改字形尺寸或位深后需同时修改绘图函数。
- 在工程根目录使用本机 C 编译器执行 `cc -std=c11 -DHOST_PREVIEW -Imain main/ui.c main/panel.c main/preferences.c tools/preview.c -o preview`，然后运行 `./preview main/glyphs.bin`。输出 14 张 PPM，可检查设置页、密码遮挡、翻页、按钮和预览镜像。也可运行 `python tools/settings_test/run.py --gui`，使用 `--cc` 指定本机编译器。Windows 上也可以用 `zig cc`。

## 录放音、照片和大模型

### OV5647 图像通路

- `CONFIG_CAMERA_OV5647_MIPI_RAW10_1280X960_BINNING_45FPS` 提供基础时序。驱动配置完成并停流后，[robot_cam.c](../components/robot_cam/robot_cam.c) 的 `set_full_window` 按 [OV5647 的全视场 2×2 合并模式](https://github.com/torvalds/linux/blob/master/drivers/media/i2c/ov5647.c) 设置读出窗口、偏移和输出尺寸。程序读回 0x3800～0x380B、0x3810～0x3815、0x3820 和 0x3821，核对窗口及合并模式，再按 1296×972 启动。移植时同时检查 `sdkconfig.defaults` 和现用 `sdkconfig`，无需改动组件缓存。
- P4 v1.3 的 CSI 桥不支持请求的格式转换，可参考[乐鑫问题记录](https://github.com/espressif/esp-idf/issues/18405)。此工程让 ISP 接收 RAW10、输出 RGB565，CSI 桥两端都声明 RGB565，保持直通。初始化检查备用缓冲恰好为 1296 × 972 × 2 = 2,519,424 字节。CSI、ISP、JPEG 和缩放器共用 `ROBOT_CAM_WIDTH` 与 `ROBOT_CAM_HEIGHT`，不能从基础时序表取最终宽高。
- 预览任务以 4:3 缩至 352×264，各点取四个样本平均。传感器基础模式标称 45 fps，`frames` 是实际成功提交给预览任务的累计帧数。左右镜像只在 `ui_draw` 绘制每行时生效，默认开启。需要改变默认值时修改 `prefs_defaults` 的 `mirror` 和电脑对应默认值。界面文字、触摸坐标和 JPEG 不翻转。
- ISP 以矩阵校正前的统计数据调整白平衡。`start_wb` 设置初值，`update_wb` 每 6 次预览采样一次，参考点少于 1500 个时保持上次增益。对红、蓝增益限幅并平滑过渡。若连续 3 次统计失败，暂停调整，继续取帧。白平衡不会改变界面文字颜色。
- 亮度调整使用 OV5647 自动曝光目标和 ISP 三通道伽马，参数在 `apply_light`。第 2 档对应 80 和 0.72，第 3 档为 100 和 0.60。相机任务在取帧之间调用 `robot_cam_set_light(3)`，合法参数为 1～5。预览与后续 JPEG 使用同一组参数。
- 首次开流前用全黑缓冲验证 JPEG 硬件编码。`encode_frame` 检查 JPEG 首尾标志和 SOF0 宽高。真实拍照时按 80、64、48 的质量顺序尝试，直到结果能放入调用者缓冲且不超过 512 KiB。

下列示例展示一次阻塞式的视觉问答。先初始化音频和相机，确保已联网、系统时间正确，`prefs` 指向已验证的运行配置。示例应由单独任务独占相机和音频，不能直接与主工程正在运行的相机任务并发调用。录音至少准备 160000 个样本，合成缓冲建议 560000 个样本，JPEG 至少 512 KiB。为节省内存，录音和合成可复用同一个 PCM 缓冲。

```c
#include "esp_check.h"
#include "robot_audio.h"
#include "robot_cam.h"
#include "robot_ai.h"
#include "settings.h"

esp_err_t ask_once(const preferences_t *prefs, int16_t *pcm, uint8_t *jpg,
                   bool (*released)(void))
{
    if (!prefs || !prefs->cloud || !prefs->vision || !prefs_ready(prefs,SVC_STT)
        || !prefs_ready(prefs,SVC_CHAT)) return ESP_ERR_INVALID_STATE;
    robot_ai_config_t stt = settings_ai(prefs,SVC_STT);
    robot_ai_config_t chat = settings_ai(prefs,SVC_CHAT);
    robot_ai_config_t tts = settings_ai(prefs,SVC_TTS);
    static char question[2049], answer[4097];
    size_t n = 0, bytes = 0;
    ESP_RETURN_ON_ERROR(robot_audio_record(pcm, 160000, &n, released), "ask", "record");
    if (!released || !released() || n < 5333) return ESP_ERR_INVALID_SIZE;
    ESP_RETURN_ON_ERROR(robot_cam_capture(jpg, ROBOT_CAM_JPEG_MAX_BYTES, &bytes), "ask", "photo");
    ESP_RETURN_ON_ERROR(robot_ai_transcribe(&stt, pcm, n, question, sizeof(question)), "ask", "STT");
    ESP_RETURN_ON_ERROR(robot_ai_chat(&chat, question, jpg, bytes, answer, sizeof(answer)), "ask", "chat");
    // 这里可以先把 answer 送给界面。即使语音合成出错，文字也能保留。
    if (!prefs->tts || !prefs->volume || !prefs_ready(prefs,SVC_TTS)) return ESP_OK;
    ESP_RETURN_ON_ERROR(robot_ai_speak(&tts, answer, pcm, 560000, &n), "ask", "TTS");
    return robot_audio_play(pcm, n);
}
```

- 只用语音时略去 `robot_cam_capture`，给 `robot_ai_chat` 传 `NULL, 0`。摄像头的流控制、预热和缩放见 [robot_cam.h](../components/robot_cam/include/robot_cam.h)。
- [robot_audio.h](../components/robot_audio/include/robot_audio.h) 中的 `robot_audio_set_volume(55)` 控制输出，范围 0～100。`robot_audio_set_mic_gain(24)` 控制录音增益，支持 0～42 dB，每步 6 dB。
- [robot_ai.h](../components/robot_ai/include/robot_ai.h) 描述请求格式、返回错误和内存归属。历史只保留最近两轮文字。若更换使用者，调用 `robot_ai_clear()`。助手的系统提示词在 [robot_ai.c](../components/robot_ai/robot_ai.c) 的 `prompt` 中。

## 兼容接口约定

平台预设、接口路径与认证头见[设置指南](SETTINGS.md)。使用非流式 HTTPS POST，校验证书和主机名，禁止自动重定向。对话和语音服务可分别设置地址、令牌、模型。语音使用 Bearer。单平台命令行兼容入口保留 [models.json](../models.json)。

| 接口 | 请求和返回处理 |
|---|---|
| [Chat Completions](https://docs.siliconflow.cn/docs/api/chat-completions-post) | 发送 messages，图片为 image_url 中的 JPEG data URL。解析 choices[0].message.content，要求 finish_reason 为 stop |
| [Responses](https://developers.openai.com/api/reference/resources/responses/methods/create) | 发送 instructions、input 和 store=false。读取 completed 状态的 assistant message 中的 output_text |
| [Gemini generateContent](https://ai.google.dev/api/generate-content) | 发送 systemInstruction、contents，图像用 inlineData。读取 STOP 候选的文本，跳过 thought |
| [Claude Messages](https://platform.claude.com/docs/en/api/messages/create) | 发送 system、messages，图像用 base64 source。读取 end_turn 或 stop_sequence 对应的 text 块 |
| [转写](https://docs.siliconflow.cn/docs/api/audio-transcriptions-post) | multipart 的 model、file，文件为 WAV，返回 JSON 顶层 text |
| [合成](https://docs.siliconflow.cn/docs/api/audio-speech-post) | model、voice、input、response_format=pcm。原始单声道 16 位小端音频从 24 kHz 重采样至 16 kHz，最多播放 35 秒 |

硅基流动合成分支显式要求 24000 Hz。Chat 兼容路径主要用 max_tokens，OpenAI 主机的 Chat 路径用 max_completion_tokens。硅基流动 Qwen 3.5 与 3.8 预设禁用思考，DeepSeek 和智谱 GLM-4.6V 分支发送 thinking.type=disabled。模型如不支持某个可选字段，修改 [ai_protocol.c](../components/robot_ai/ai_protocol.c) 中对应的主机和模型判断，并补一条[离线请求测试](../components/robot_ai/tests/offline.c)。

## 文件和存储

| 分区 | 偏移 | 大小 | 用途 |
|---|---|---|---|
| nvs | 0x9000 | 0x6000 | 默认 NVS |
| phy_init | 0xF000 | 0x1000 | PHY |
| factory | 0x10000 | 8 MiB | 单应用，含点阵字库 |
| settings | 0x810000 | 0x6000 | 网络和模型配置，命名空间 robot |

该分区表针对 16 MiB Flash，不包含 OTA 分区。量产前请根据产品需求重新评估设备认证、凭据保护和升级机制。需要自定义分区时同时修改 `partitions.csv`、`configure.py` 和分区核对逻辑。
