"""ESP-IDF 6.1 终端运行 python configure.py --gui。整份替换本工程的 settings 分区。"""
import argparse
import csv
import getpass
import io
import json
import re
from dataclasses import dataclass, field
from pathlib import Path

from esp_idf_nvs_partition_gen import nvs_partition_gen as gen

ROOT = Path(__file__).resolve().parent
OFFSET, SIZE = 0x810000, 0x6000
PROTOCOLS = ("Chat Completions", "Responses", "Gemini", "Claude")
STAGES = ("对话模型", "语音识别", "语音合成")


@dataclass(frozen=True)
class Preset:
    name: str
    url: str
    model: str
    protocol: int
    vision: bool
    voice: str


def load_presets():
    """与固件共用一张公开参数表。无需在 GUI 重复维护模型 ID。"""
    groups = [[], [], []]
    for line in (ROOT / "main/providers.def").read_text("utf-8-sig").splitlines():
        line = line.strip()
        if not line or line.startswith("//"):
            continue
        if not line.startswith("P(") or not line.endswith(")"):
            raise ValueError("请检查 main/providers.def 的格式")
        stage, name, url, model, proto, vision, voice = next(csv.reader([line[2:-1]], skipinitialspace=True))
        groups[int(stage)].append(Preset(name, url, model, int(proto), bool(int(vision)), voice))
    return groups


PRESETS = load_presets()


@dataclass
class Endpoint:
    url: str = ""
    model: str = ""
    key: str = field(default="", repr=False)


@dataclass
class Preferences:
    wifi: bool = False
    opened: bool = False
    cloud: bool = False
    protocol: int = 0
    vision: bool = True
    tts: bool = True
    context: bool = True
    volume: int = 55
    gain: int = 24
    light: int = 3
    mirror: bool = True
    ssid: str = ""
    password: str = field(default="", repr=False)
    services: list = field(default_factory=lambda: [Endpoint(g[0].url, g[0].model) for g in PRESETS])
    voice: str = PRESETS[2][0].voice

    def key_source(self, stage):
        """仅同一根地址可以依次借用前一阶段的凭据，原文不会复制到其他字段。"""
        url = self.services[stage].url
        for idx in range(stage, -1, -1):
            e = self.services[idx]
            if url and e.key and e.url == url:
                return idx
        return None

    def ready(self, stage):
        e = self.services[stage]
        return bool(self.key_source(stage) is not None and e.model and (stage != 2 or self.voice))


def fixed(value, length, title, ascii_only=True):
    if not isinstance(value, str) or "\0" in value:
        raise ValueError(title + " 内容无效")
    raw = value.encode("utf-8")
    if len(raw) >= length:
        raise ValueError(f"{title} 最多 {length-1} 字节")
    if ascii_only and any(c < 33 or c > 126 for c in raw):
        raise ValueError(title + " 只接受可见 ASCII 字符，不能含空格或换行")
    return raw.ljust(length, b"\0")


def valid_url(url):
    match = re.fullmatch(r"https://([A-Za-z0-9.\-]+)(?::([0-9]+))?(/[^@?#\\]*)?", url)
    if not match or url.endswith("/") or match[1][0] in ".-" or match[1][-1] in ".-":
        return False
    return match[2] is None or 1 <= int(match[2]) <= 65535


def pack_settings(p):
    """与 main/preferences.h 的 preferences_t 一致。所有字符串包含结尾 NUL。"""
    if len(p.services) != 3 or p.protocol not in range(len(PROTOCOLS)):
        raise ValueError("请检查所选接口协议")
    if p.volume not in range(101) or p.gain not in range(0, 43, 6) or p.light not in range(1, 6):
        raise ValueError("音量为 0–100，增益为 0–42（每档 6 dB），亮度为 1–5")
    if any(x not in (0, 1) for x in (p.wifi, p.opened, p.cloud, p.vision, p.tts, p.context, p.mirror)):
        raise ValueError("开关值无效")
    if p.wifi and not p.ssid:
        raise ValueError("请填写 Wi-Fi 名称")
    if p.opened and p.password:
        raise ValueError("开放网络不应填写密码")
    if p.wifi and not p.opened and len(p.password.encode()) < 8:
        raise ValueError("加密网络需输入 8–63 字节密码，开放网络请明确勾选")
    if p.cloud and not p.wifi:
        raise ValueError("启用云端对话需要先启用 Wi-Fi")
    data = bytearray([2, p.wifi, p.opened, p.cloud, p.protocol, p.vision, p.tts, p.context,
                      p.volume, p.gain, p.light, p.mirror])
    data += fixed(p.ssid, 33, "Wi-Fi 名称", False)
    data += fixed(p.password, 64, "Wi-Fi 密码", False)
    for title, e in zip(STAGES, p.services):
        data += fixed(e.url, 257, title + "服务地址")
        data += fixed(e.model, 161, title + "模型 ID")
        data += fixed(e.key, 1025, title + "密钥")
        if (e.url or e.key) and not valid_url(e.url):
            raise ValueError(title + "请使用 HTTPS 根地址，不加尾斜杠、查询参数或账号")
    data += fixed(p.voice, 161, "音色 ID")
    if p.cloud and not p.ready(0):
        raise ValueError("启用云端对话需填写对话地址、模型 ID 与密钥")
    model = p.services[0].model
    if p.protocol == 2 and model and (not re.fullmatch(r"[\w.\-]+", model) or model in (".", "..")):
        raise ValueError("Gemini 只填模型名称，不含 models/ 或接口路径")
    if len(data) != 4599:
        raise ValueError("配置长度异常，请核对固件版本")
    return bytes(data)


def nvs_image(p):
    """直接在内存生成 NVS v2 的多页 blob。避免把明文保存为配置文件。"""
    blob = pack_settings(p)
    buf = io.BytesIO()
    usable, ro = gen.check_size(hex(SIZE))
    with gen.nvs_open(buf, usable, gen.Page.VERSION2, read_only=ro) as nvs:
        nvs.write_namespace("robot")
        nvs.write_entry("cfg_v2", blob.hex(), "hex2bin")
    image = buf.getvalue()
    if len(image) != SIZE:
        raise ValueError("配置分区镜像大小异常")
    return image


def single_service(ssid, password, key, models, opened=False):
    """保留旧 models.json 用法。三个阶段共用一个兼容服务的根地址与密钥。"""
    if set(models) != {"base_url", "stt_model", "chat_model", "tts_model", "voice"} or not all(models.values()):
        raise ValueError("请核对 models.json 中的五项公开参数")
    p = Preferences(wifi=True, cloud=True, opened=opened, ssid=ssid, password=password, voice=models["voice"])
    p.services = [Endpoint(models["base_url"], models[m], key if i == 0 else "")
                  for i, m in enumerate(("chat_model", "stt_model", "tts_model"))]
    return p


def program(port, data, api=None):
    """仅在 P4 且分区表匹配时操作 0x810000 的 24 KiB。不读取用户原有设置。"""
    if data is not None and (not isinstance(data, bytes) or len(data) != SIZE):
        raise ValueError("分区大小不匹配，已取消")
    if not port.strip():
        raise ValueError("请选择 P4 的串口")
    if api is None:
        import esptool as api
    expected = (ROOT / "firmware/p4-v1/partition-table.bin").read_bytes()
    if len(expected) != 0xC00 or expected[0x64:0x74] != bytes.fromhex("0000810000600000") + b"settings":
        raise ValueError("工程分区表异常，已取消")
    with api.detect_chip(port.strip(), baud=115200) as device:
        esp = device
        try:
            if device.CHIP_NAME != "ESP32-P4":
                raise ValueError("所选串口不是 ESP32-P4，已停止")
            if device.secure_download_mode or device.get_flash_encryption_enabled():
                raise ValueError("请在对应的安全下载或加密流程中配置本设备")
            esp = api.run_stub(device)
            esp.change_baud(460800)
            api.attach_flash(esp)
            table = api.read_flash(esp, 0x8000, 0x1000, no_progress=True)
            if not table.startswith(expected):
                raise ValueError("分区表不匹配，请先烧录本工程对应版本的固件")
            if data is None:
                api.erase_region(esp, OFFSET, SIZE)
            else:
                api.write_flash(esp, [(OFFSET, data)])
            # 仅比对刚写入或擦除的区域，不输出其中的任何内容。
            fresh = api.read_flash(esp, OFFSET, SIZE, no_progress=True)
            if fresh != (data if data is not None else b"\xff" * SIZE):
                raise ValueError("写入后校验未通过，请检查供电和串口")
        finally:
            api.reset_chip(esp)


def self_test():
    """只使用虚构值测试。不会打开串口、读取设置或访问网络。"""
    from copy import deepcopy
    models = json.loads((ROOT / "models.json").read_text(encoding="utf-8-sig"))
    default = Preferences()
    assert len(nvs_image(default)) == SIZE
    p = single_service("演示,WiFi", "test-only!", "fake-key", models)
    assert all(p.key_source(i) == 0 for i in range(3))
    image = nvs_image(p)
    assert b"cfg_v2\0" in image and b"fake-key\0" in image and "演示,WiFi\0".encode() in image
    p.services[0] = Endpoint("https://model.example.test/v1", "model-a", "test-a")
    assert not p.ready(1) and not p.ready(2)
    p.services[1].key = "test-b"
    assert p.key_source(2) == 1
    p.services[2].url += "/different"
    assert p.key_source(2) is None
    for i, group in enumerate(PRESETS):
        for opt in group:
            q = Preferences()
            q.services[i] = Endpoint(opt.url, opt.model, "")
            if not i:
                q.protocol, q.vision = opt.protocol, opt.vision
            if i == 2:
                q.voice = opt.voice
            assert len(pack_settings(q)) == 4599
    for path, bad in [
        ("wifi", False), ("ssid", "中"*11), ("password", ""), ("opened", True),
        ("password", "p"*64), ("protocol", 4), ("light", 0), ("volume", 101), ("gain", 25),
        ("voice", "bad\0voice"), ("key", "bad\nkey"), ("key", "x"*1025), ("key", ""),
        ("url", "https://ok.example:65536"), ("url", "https://a@example.org"),
        ("url", "http://example.org"), ("url", "https://example.org/?x=y"),
        ("url", "https://example.org/"), ("model", "x"*161), ("model", ""),
    ]:
        q = deepcopy(p)
        setattr(q.services[0] if path in ("key", "url", "model") else q, path, bad)
        try:
            pack_settings(q)
        except ValueError:
            continue
        raise AssertionError("未拦截错误字段 " + path)
    p.opened, p.password = True, ""
    p.services[0].key = "x"*1024
    assert len(nvs_image(p)) == SIZE
    print("NVS 自检通过。已测试单平台、混用平台、密钥边界与无效输入，未打开串口。")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--gui", action="store_true", help="打开多平台配置窗口")
    mode.add_argument("--test", action="store_true", help="仅用虚构数据在本机自检")
    mode.add_argument("--clear", action="store_true", help="仅清除本项目 settings 分区，需 --port")
    parser.add_argument("--port", help="P4 的串口，例如 COM5。使用前先关闭串口监视器")
    args = parser.parse_args()
    if args.test:
        self_test()
        return
    if args.gui:
        from configure_gui import launch
        launch(args.port)
        return
    if not args.port:
        parser.print_help()
        return
    if args.clear:
        if input("将清除本机机器人全部设置。输入 CLEAR 继续 > ") != "CLEAR":
            return
        data = None
    else:
        models = json.loads((ROOT / "models.json").read_text(encoding="utf-8-sig"))
        print("单平台模式，三个阶段共用", models["base_url"])
        print("多平台请用 --gui。开发版 NVS 存储明文，建议使用独立低额度密钥。")
        ssid = input("Wi-Fi SSID > ")
        password = getpass.getpass("Wi-Fi 密码 > ")
        opened = not password and input("确认使用开放网络？输入 YES 继续 > ") == "YES"
        key = getpass.getpass("API Key > ").strip()
        data = nvs_image(single_service(ssid, password, key, models, opened))
        if input("将替换全部设置并开启云端对话。输入 WRITE 继续 > ") != "WRITE":
            return
    program(args.port, data)
    print("已校验并重启。")


if __name__ == "__main__":
    try:
        main()
    except (EOFError, KeyboardInterrupt):
        raise SystemExit("操作已取消") from None
    except ValueError as exc:
        raise SystemExit(str(exc)) from None
    except Exception as exc:
        raise SystemExit(f"操作失败（{type(exc).__name__}）。请检查串口、供电和 IDF 6.1 环境。") from None
