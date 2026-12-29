# Wi-Fi、模型与设备设置

这块微雪 ESP32-P4 使用板载 C6 联网。**首次建议先连 Wi-Fi，确认「已联网」后再填模型密钥。** 只启用 Wi-Fi 可以继续本地录放。以下配图使用固件绘图代码、模拟网络和虚构数据生成。

## 1　用屏幕联网

| 设置首页 | 网络选择 | 密码输入 |
|---|---|---|
| ![设置首页](settings.png) | ![网络扫描](scan.png) | ![密码输入](keyboard.png) |

1. 空闲时点顶栏「设置 → Wi-Fi 网络 → 扫描附近网络」。板载 C6 首次启动需要几秒，扫描期间会短暂断开当前网络。扫描只列出网络，不会连接新热点。
2. 选自己的 2.4 GHz 网络。每页 6 项，最多取 24 条扫描记录，按名称去重。信号值越接近 0 越强。「重新扫描」刷新列表。加密网络首次选中后直接弹出密码键盘。
3. 点「大写」「符号」切换键盘。输入密码，点「确定」，再点「保存并应用」。开放网络要核对「开放网络」开关，开启后清除密码。隐藏网络可手动打开 Wi-Fi 开关并输入网络名称。中文名称优先从扫描列表中选择，也可在电脑输入。
4. 回到主页，等右上角由「连接网络」「正在校时」变成「已联网」。点「设置 → 设备状态」查看 IP、帧数与外设状态。未完成校时前，模型请求保持关闭。
5. 如果提示检查密码，回到 Wi-Fi 页点「网络密码」重填。换网络时会清掉原口令。Wi-Fi 开关关掉时一并关闭云端对话，保留原网络资料。要删除网络，点「忘记当前网络」后保存。

只保存一个网络。名称限 1–32 个 UTF-8 字节，个人加密网络密码限 8–63 字节。当前界面面向普通家庭网络和手机热点，不提供网页认证或企业账号登录。扫描失败或长时间校时请看[排查说明](WIRING.md)。

## 2　选择模型

| 平台列表 | 模型配置 | 接口测试 |
|---|---|---|
| ![平台](providers.png) | ![模型配置](models.png) | ![测试确认](confirm.png) |

1. 「设置 → 对话模型 → 服务平台」选预设。可点「下一页」切换，平台切换会填入模型、协议和是否支持图片。模型 ID 和根地址可按账号、区域或部署重新编辑。
2. 填写 API Key 时只输入密钥本身，不带 `Bearer `。更换根地址会清空该项旧密钥，先选地址再输入密钥。不要将真实密钥写进代码、模型表、截图或聊天消息。
3. 可选「测试对话接口」。只有点「确认测试」才会用当前草稿向该地址发出一条固定文字请求，可能计费。不会上传照片、录音或历史，不写入设置。成功只代表这一次对话请求可用，无法证明视觉、语音识别和合成均已开通。
4. 点「返回设置」，按需配好语音后打开「云端对话」，点「保存并应用」。只填密钥不会自动启用云端。修改设置后整个草稿一起保存，返回子页保留草稿，未保存退出会询问是否放弃。

### 预设与协议

下表列出本版固件的默认值。平台的账号权限、地域、服务地址和模型供应可能变化，请以自己的控制台为准。预设可以直接改名或改地址，无需重新编译。需要增加一项常驻预设，编辑 [providers.def](../main/providers.def) 后重新编译即可。

| 服务平台 | 默认模型或需要填写的值 | 协议 | 本版预设附图能力 |
|---|---|---|---|
| [硅基流动](https://cloud.siliconflow.cn/models/Qwen%2FQwen3.8-27B) | `Qwen/Qwen3.8-27B` | Chat Completions | 开 |
| [DeepSeek Flash](https://api-docs.deepseek.com/zh-cn/guides/vision/) | `deepseek-flash` | Chat Completions | 开 |
| [DeepSeek Pro](https://api-docs.deepseek.com/zh-cn/) | `deepseek-v4-pro` | Chat Completions | 关 |
| [通义千问](https://help.aliyun.com/zh/model-studio/compatibility-of-openai-with-dashscope) | `qwen3-vl-plus`，按地域核对根地址 | Chat Completions | 开 |
| [智谱 GLM](https://docs.bigmodel.cn/cn/guide/models/vlm/glm-4.6v) | `glm-4.6v-flash` | Chat Completions | 开 |
| [Kimi](https://platform.kimi.com/docs/api/chat) | `kimi-k3.2-flash` | Chat Completions | 开 |
| [豆包 · 方舟](https://api.volcengine.com/api-explorer/?action=ChatCompletions&serviceCode=ark&version=2024-01-01) | 填入自己开通的模型或接入点 ID | Chat Completions | 按接入点核对 |
| [OpenAI](https://developers.openai.com/api/docs/models/gpt-5.4-mini) | `gpt-5.4-mini` | Responses | 开 |
| [Gemini](https://ai.google.dev/api/generate-content) | `gemini-3.5-flash-lite` | Gemini | 开 |
| [Claude](https://platform.claude.com/docs/en/api/messages/create) | `claude-haiku-5-5` | Claude | 开 |
| 自定义兼容 | 可信 HTTPS 根地址、模型 ID、令牌 | 点击协议行循环选择 | 默认关 |

「模型支持图片」表示是否允许该模型接收图片。主页默认「附图关」，只有主动选择本次需要附图时才发送。更换成纯文本模型后请关闭该能力。

自定义地址填到根路径，例如 `https://api.example.org/v1`，不带尾斜杠、接口名、查询参数或用户信息。仅支持 HTTPS 和受信任证书。程序按所选协议追加以下路径。

| 协议 | 自动追加 | 认证 |
|---|---|---|
| Chat Completions | `/chat/completions` | Bearer |
| Responses | `/responses` | Bearer |
| Gemini | `/models/{模型名}:generateContent` | x-goog-api-key，模型只填名称 |
| Claude | `/messages` | x-api-key 及 anthropic-version |

## 3　语音服务可独立选

**方案一　只用一把密钥。** 三项保留硅基流动预设，只在对话页填密钥。识别和合成页应显示「沿用对话」。账号需要分别开通对应模型。若没有语音权限，可在识别页清空模型 ID，关闭「语音播报」。

**方案二　DeepSeek 对话，硅基流动负责语音。** 对话选 DeepSeek Flash 并填自己的 DeepSeek 密钥。识别选硅基流动并填该平台密钥。合成选硅基流动，密钥留空，核对显示「沿用识别」。默认音色 `FunAudioLLM/CosyVoice2-0.5B:alex`。两把密钥各自只用于匹配的服务根地址。

**方案三　只接图文模型。** 在对话页配置一个支持图片的模型，清空识别页的模型 ID，关闭「语音播报」。开启云端对话后点主页的「快捷提问」，可以描述画面、读文字或识别电子元件。点「输入问题」可手动输入英文、数字和符号，支持附图。确认页会明确提示是否拍照。

| 合成参数 | 快捷提问 |
|---|---|
| ![语音合成](voice.png) | ![快捷提问](quick.png) |

- [转写](https://docs.siliconflow.cn/docs/api/audio-transcriptions-post)支持硅基流动 SenseVoice、TeleAI、[OpenAI 转写](https://developers.openai.com/api/docs/guides/speech-to-text) 和同格式自定义服务。接口接收 multipart 的 16 kHz 单声道 WAV，返回 JSON 顶层 `text`。
- 合成支持[硅基流动 CosyVoice2](https://docs.siliconflow.cn/docs/api/audio-speech-post) 和兼容的 `/audio/speech` 服务，需返回 24 kHz 单声道 16 位小端裸 PCM。MP3、WAV 容器或流式事件不直接兼容。更换模型后需核对音色。没有合成配置、关闭播报或音量为 0 时，只显示文字。
- 各自可以单独填写密钥。识别密钥留空时可沿用对话，合成留空时依次查找识别、对话。**仅 HTTPS 根地址逐字一致时才能沿用。** 切换对话平台后，留意语音页是否从「已配置」变成「待配置」。
- 语音提问先把录音发给转写服务，再将文字问题、可选历史和本轮 JPEG 发给对话服务。开启合成后，回答文字还会交给合成服务。快捷提问跳过录音和转写。三阶段可能分别计费。

## 4　电脑上粘贴长密钥

1. 双击项目根目录的 [打开配置工具.cmd](../打开配置工具.cmd)，或在 ESP-IDF 6.1 终端运行 `python configure.py --gui --port COM5`。核对所选串口，关闭 VS Code 的串口监视器。
2. 电脑窗口从默认值开始，不读取设备已有密码或密钥。依次填写网络、对话和需要的语音服务。支持复制粘贴，用「仅检查配置」验证格式，不联网，不校验账号权限。
3. **电脑写入会替换板上整份设置。** 屏幕上先前保存的网络、模型和设备参数也要重新填入。只改一项时优先用屏幕。确认地址和串口后点「写入并重启 P4」，等待写入校验结束。
4. 工具在内存生成 24 KiB NVS 镜像，核对 ESP32-P4 和分区表后才写入并回读验证。密钥不经命令行传递。如果使用剪贴板，请自行管理剪贴板历史。

## 5　声音、画面和隐私

| 声音与画面 | 设备状态 |
|---|---|
| ![声音与画面](device.png) | ![设备状态](info.png) |

- 默认音量 55%，增益 24 dB，相机亮度 3/5，预览镜像开启。镜像不影响发给模型的 JPEG。主页的亮度和镜像属临时调整，打开设置后保存即可记住。恢复声音与画面默认值不影响网络和密钥。
- 「保留两轮上下文」只在内存里保留最近两轮文字，不保留照片或录音。关闭后不传历史。主页「清空」、保存设置、重启均清空本机对话，已提交给平台的内容无法由此撤回。
- 屏幕密码和密钥只显示填写状态。进入编辑框不回填旧值，空白退出保留。按「清空 → 确定」才明确删除。可显示刚输入的值。地址最长 256 字节、模型和音色 ID 各 160 字节、密钥 1024 字节。
- 「设置 → 设备状态 → 恢复默认 → 确认清除」会立即以默认值覆盖当前设置。NVS 使用明文，旧记录可能残留在闪存。转交设备前撤销密钥并用 `python configure.py --port COM5 --clear` 确认擦除独立设置分区。
- 测试提示 401/403 时重新核对令牌与权限，404 核对模型和根地址，429 检查额度与限流。网络、TLS 或响应解析失败时不会自动重新提交问题。

[返回快速开始](../README.md) · [开发说明](DEVELOP.md) · [实测边界](TEST.md)
