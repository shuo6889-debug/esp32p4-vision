"""在电脑上验证 UI、NVS、CLI 和多平台配置。仅使用虚构数据，串口接口被替换。"""
import argparse
from contextlib import nullcontext
from pathlib import Path
from unittest.mock import patch
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT))
import configure as cfg


def extract(image):
    """独立取出 V2 跨页数据块。核对索引、顺序、页边界与长度。"""
    chunks, index = {}, None
    assert len(image) == cfg.SIZE
    for page in range(0, cfg.SIZE, 4096):
        offset = page + 64
        while offset < page + 4096 and image[offset] != 0xFF:
            ns, kind, span, part = image[offset:offset+4]
            key = image[offset+8:offset+24].split(b"\0")[0]
            assert span and offset + span*32 <= page + 4096
            if key == b"cfg_v2":
                assert ns == 1
                if kind == 0x42:
                    n, = struct.unpack_from("<H", image, offset+24)
                    assert part not in chunks and 0 < n <= (span-1)*32
                    chunks[part] = image[offset+32:offset+32+n]
                elif kind == 0x48:
                    index = struct.unpack_from("<IBB", image, offset+24)
            offset += 32 * span
    size, count, first = index
    assert count == len(chunks) and count >= 2 and size == 4599
    result = b"".join(chunks[i] for i in range(first, first + count))
    assert len(result) == size
    return result


class FakeFlash:
    """只实现配置写入需要的 esptool API，并拒绝任何越界访问。"""
    CHIP_NAME = "ESP32-P4"
    secure_download_mode = False
    encrypted = False
    table = (ROOT / "firmware/p4/partition-table.bin").read_bytes() + b"\xff" * 1024
    memory = None
    resets = writes = erases = 0
    invalid = False

    def detect_chip(self, port, baud):
        assert port == "MOCK" and baud == 115200
        return nullcontext(self)

    def get_flash_encryption_enabled(self):
        return self.encrypted

    def run_stub(self, esp):
        assert esp is self
        return self

    def change_baud(self, baud):
        assert baud == 460800

    def attach_flash(self, esp):
        assert esp is self

    def read_flash(self, esp, addr, size, no_progress):
        assert esp is self and no_progress
        if addr == 0x8000 and size == 4096:
            return self.table
        assert (addr, size) == (0x810000, 0x6000) and self.memory is not None
        return self.memory if not self.invalid else b"invalid"

    def write_flash(self, esp, segments):
        assert esp is self and len(segments) == 1
        (addr, data), = segments
        assert addr == 0x810000 and len(data) == 0x6000
        self.memory = data
        self.writes += 1

    def erase_region(self, esp, addr, size):
        assert esp is self and (addr, size) == (0x810000, 0x6000)
        self.memory = b"\xff" * size
        self.erases += 1

    def reset_chip(self, esp):
        assert esp is self
        self.resets += 1


def test_program(image):
    mock = FakeFlash()
    cfg.program("MOCK", image, mock)
    assert mock.memory == image
    cfg.program("MOCK", None, mock)
    assert mock.memory == b"\xff" * cfg.SIZE
    for k, value in (("CHIP_NAME", "ESP32-C6"), ("secure_download_mode", True),
                     ("encrypted", True), ("table", b"wrong")):
        setattr(mock, k, value)
        try:
            cfg.program("MOCK", image, mock)
            raise AssertionError(k)
        except ValueError:
            pass
        delattr(mock, k)
    assert mock.resets == 6 and mock.writes == 1 and mock.erases == 1
    mock.invalid = True
    try:
        cfg.program("MOCK", image, mock)
        raise AssertionError("未识别回读错误")
    except ValueError:
        assert mock.resets == 7
    print("PASS: simulated partition checks, write/erase, wrong chip, encrypted target, readback")


def test_gui():
    import tkinter as tk
    from configure_gui import Window
    root = tk.Tk()
    root.withdraw()
    with patch("serial.tools.list_ports.comports", return_value=[]), patch("configure_gui.program") as mock:
        window = Window(root, "MOCK")
        assert window.read() == cfg.Preferences() and len(window.tabs.tabs()) == 5
        v = window.vars
        for stage, group in enumerate(cfg.PRESETS):
            for i, opt in enumerate(group):
                window.providers[stage].current(i)
                window.choose(stage)
                p = window.read()
                assert p.services[stage].url == opt.url and p.services[stage].model == opt.model
                if stage == 0:
                    assert p.protocol == opt.protocol and p.vision == opt.vision
                if stage == 2:
                    assert p.voice == opt.voice
                cfg.pack_settings(p)
            window.providers[stage].current(0)
            window.choose(stage)
        v["key0"].set("example-a")
        assert window.read().key_source(2) == 0
        window.providers[0].current(1)
        window.choose(0)
        assert not v["key0"].get() and window.read().key_source(1) is None
        v["key0"].set("test-2")
        window.providers[0].current(2)
        window.choose(0)
        assert v["key0"].get() == "test-2"
        v["url0"].set("https://model.example.test/v1")
        assert not v["key0"].get()
        v["password"].set("test-only!")
        v["opened"].set(True)
        window.toggle_open()
        assert not v["password"].get()
        v["wifi"].set(True)
        v["ssid"].set("示例")
        v["cloud"].set(True)
        v["key0"].set("example-3")
        assert all(w.cget("show") == "*" for _, w in window.secrets)
        assert len(cfg.nvs_image(window.read())) == cfg.SIZE
        with patch("configure_gui.messagebox.askokcancel", return_value=False):
            window.submit()
        mock.assert_not_called()
        window.clear_inputs()
        assert not any(v[k].get() for k in ("password", "key0", "key1", "key2"))
        window.close()
    print("PASS: GUI controls, provider changes, masking, open networks, cancel")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", help="本机 gcc、clang 或 zig 路径")
    parser.add_argument("--gui", action="store_true", help="在桌面上附加运行 Tk 窗口控件测试")
    args = parser.parse_args()
    compiler = args.cc or shutil.which("cc") or shutil.which("gcc") or shutil.which("zig")
    if not compiler:
        parser.error("请用 --cc 指定电脑端编译器")
    base = [compiler] + (["cc"] if Path(compiler).stem.lower() == "zig" else [])
    base += ["-std=c11", "-O1", "-Wall", "-Wextra", "-Werror", "-I" + str(ROOT / "main")]
    cfg.self_test()
    p = cfg.Preferences(wifi=True, cloud=True, protocol=2, volume=70, gain=30,
                        light=2, context=False, mirror=False, ssid="样例网络", password="test-only!")
    p.services[0] = cfg.Endpoint("https://model.example.test/v1", "test-gemini", "example-a")
    p.services[1].key = "example-b"
    p.voice = "test-voice"
    image = cfg.nvs_image(p)
    assert extract(image) == cfg.pack_settings(p)
    test_program(image)
    if args.gui:
        test_gui()
    with tempfile.TemporaryDirectory(prefix="p4-settings-") as temp:
        d = Path(temp)
        for name in ("nvs_flash", "nvs", "esp_err", "esp_heap_caps"):
            (d/(name + ".h")).write_text('#include "fake.h"\n', encoding="ascii")
        fake = d/"test-input.bin"
        fake.write_bytes(extract(cfg.nvs_image(cfg.Preferences())) + extract(image))
        exe = d/("test.exe" if sys.platform == "win32" else "test")
        files = [ROOT/"main/preferences.c", ROOT/"main/settings.c", HERE/"offline.c"]
        subprocess.run(base + ["-I" + str(HERE), "-I" + temp, "-I" + str(ROOT/"components/robot_ai/include"),
                              *map(str, files), "-o", str(exe)], cwd=d, check=True)
        subprocess.run([str(exe), str(fake)], cwd=d, check=True)
        files = [ROOT/"main"/name for name in ("ui.c", "panel.c", "preferences.c")] + [ROOT/"tools/preview.c"]
        subprocess.run(base + ["-DHOST_PREVIEW", *map(str, files), "-o", str(exe)], cwd=d, check=True)
        subprocess.run([str(exe), str(ROOT/"main/glyphs.bin")], cwd=d, check=True)
        pictures = list(d.glob("*.ppm"))
        assert len(pictures) >= 14 and all(f.stat().st_size == 480*800*3+15 for f in pictures)
        print("PASS:", len(pictures), "RGB565 UI scenes")


if __name__ == "__main__":
    main()
