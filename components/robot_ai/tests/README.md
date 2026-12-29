# 在电脑上离线验证 robot_ai

用 Python 3、本机 C 编译器和工程已取得的 cJSON 运行测试。支持 GCC、Clang 或 Zig 作为本机编译器。ESP-IDF 的 RISC-V 交叉编译器生成的是板端程序，不能直接运行这组电脑测试。

在工程根目录运行

    python components/robot_ai/tests/run.py

如果编译器不在 PATH，或 cJSON 存放在别处，可显式提供路径。例如 Windows 下使用 Zig 时运行

    python components/robot_ai/tests/run.py --cc D:\tools\zig\zig.exe --cjson build\deps\cjson\cJSON

脚本只编译本地源文件。测试用内存中的 HTTP 替身校验请求体、配置和响应处理，不使用实际密钥或联网，不产生云端费用，也不会访问麦克风、相机或扬声器。

- 检查 WAV 头、表单边界、JPEG Base64、纯文本提问、最近两轮记忆与清除。
- 检查 Chat Completions、Responses、Gemini、Claude Messages 的路径、认证头、文本和图片格式，核对不携带历史的接口测试。另测部分写入、分块响应、超时、重定向、429、JSON 异常和缓冲区不足。
- 验证 24 kHz 转 16 kHz 的样本数、直流增益、1 kHz 通带和 10 kHz 抑制效果。

配置、NVS、菜单和电脑工具另有 [离线自检](../../../tools/settings_test/run.py)，在项目根目录运行 `python tools/settings_test/run.py --gui`。两套测试使用相同的本机编译器选项 `--cc`。

末行出现 PASS 表示离线检查通过。仍需上板验证 TLS 握手、服务端当前模型、Wi-Fi 稳定性和实际音质。
