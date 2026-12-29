"""用 ESP-IDF 6.1 终端烧录预编译固件，自动识别 P4 v1.x / v3.x。"""
from pathlib import Path
import argparse
import hashlib
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parent / "firmware"
FILES = ("bootloader.bin", "partition-table.bin", "p4_vision.bin")

def verify():
    hashes = dict(line.split("  ",1)[::-1] for line in (ROOT/"SHA256SUMS").read_text().splitlines())
    for board in ("p4", "p4-v1"):
        for name in FILES:
            rel = board + "/" + name
            if hashlib.sha256((ROOT/rel).read_bytes()).hexdigest() != hashes.get(rel):
                raise SystemExit("固件校验失败 " + rel)
    print("两套固件校验通过。")

def select_board(output):
    versions = set(re.findall(r"\brevision v(\d+)\.\d+\b",output,re.IGNORECASE))
    if versions == {"1"}:
        return "p4-v1"
    if versions == {"3"}:
        return "p4"
    raise SystemExit("未识别出受支持的 P4 修订版，已停止烧录。请核对主控型号和串口日志。")

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", help="P4 的串口。省略则只验证文件，不连接设备")
    parser.add_argument("--identify", action="store_true", help="识别芯片后退出，不写入")
    args = parser.parse_args()
    verify()
    if not args.port:
        return
    cmd = [sys.executable,"-m","esptool","--chip","esp32p4","-p",args.port,"-b","460800"]
    info = subprocess.run(cmd+["flash-id"],stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    print(info.stdout.decode("utf-8",errors="replace"))
    info.check_returncode()
    board = select_board(info.stdout.decode("ascii",errors="ignore"))
    print("已选择", board)
    if args.identify:
        return
    # 三个独立段，不覆盖 settings 分区。保留 esptool 的芯片、修订版和安全检查。
    subprocess.run(cmd+["write-flash","--flash-mode","dio","--flash-freq","80m","--flash-size","16MB",
                        "0x2000", FILES[0], "0x8000", FILES[1], "0x10000", FILES[2]],
                   cwd=ROOT/board,check=True)

if __name__ == "__main__":
    main()
