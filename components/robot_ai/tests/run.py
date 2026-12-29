"""在电脑上编译并运行离线测试，无需开发板、联网或 API 密钥。"""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
COMPONENT = HERE.parent
PROJECT = COMPONENT.parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", help="本机 gcc、clang 或 zig 的路径，使用 zig 时自动添加 cc")
    parser.add_argument("--cjson", type=Path, help="包含 cJSON.c 和 cJSON.h 的目录")
    args = parser.parse_args()
    candidates = [
        args.cjson,
        PROJECT / "build/deps/cjson/cJSON",
        PROJECT / "managed_components/espressif__cjson/cJSON",
        PROJECT / "components/cjson/cJSON",
    ]
    lib = next((p.resolve() for p in candidates
                if p and (p / "cJSON.c").is_file() and (p / "cJSON.h").is_file()), None)
    if not lib:
        parser.error("请先构建工程取得 cJSON，或传入 --cjson 指向 cJSON.c 所在目录")
    compiler = args.cc or shutil.which("cc") or shutil.which("gcc") or shutil.which("zig")
    if not compiler or not shutil.which(compiler):
        parser.error("请用 --cc 指定本机 C 编译器路径，不要使用 ESP32 交叉编译器")
    command = [compiler]
    if Path(compiler).stem.lower() == "zig":
        command.append("cc")

    # 头文件替身只出现在本次临时目录，不会加入实际 ESP-IDF 固件。
    with tempfile.TemporaryDirectory(prefix="robot-ai-") as tmp:
        temp = Path(tmp)
        for name in ("esp_err", "sdkconfig", "esp_heap_caps", "esp_random", "esp_http_client",
                     "esp_crt_bundle", "esp_log", "esp_timer"):
            (temp / (name + ".h")).write_text('#include "fake.h"\n', encoding="ascii")
        target = temp / ("test.exe" if sys.platform == "win32" else "test")
        command += ["-std=c11", "-O1", "-I" + tmp, "-I" + str(HERE), "-I" + str(lib),
                    "-I" + str(COMPONENT / "include"), str(HERE / "offline.c"),
                    *(str(COMPONENT / name) for name in ("robot_ai.c", "ai_http.c", "ai_audio.c", "ai_protocol.c")),
                    str(lib / "cJSON.c"), "-lm", "-o", str(target)]
        subprocess.run(command, check=True)
        subprocess.run([str(target)], check=True)


if __name__ == "__main__":
    main()
