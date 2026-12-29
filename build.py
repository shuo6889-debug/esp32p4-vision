"""使用 ESP-IDF 6.1 终端构建 P4 机器人。只在明确指定 --port 时烧录。"""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parent
DEPS = {
    'esp_hosted': ('3.0.9','6af1558839b7a2e0950ed8a8d58d1761b347df52b7f1166ba718d1e55495b05b'),
    'esp_cam_sensor': ('2.6.0','8180F4DA45F3105D17A17D242041CA86D8B0AC9AE553901BFA921A3DE2A7CE60'),
    'esp_sccb_intf': ('0.0.9','66BFFFE19C5B5FB0227C6974D6AB3C959B28438B62C2341217CFAD32A2AF0A65'),
    'esp_codec_dev': ('1.6.2','50B5D2B7687FD7F6E93FDA110AECF00CFE12E2BD34D77B90A01EFB6DD904D88D'),
    'cjson': ('1.7.19~2','2E13F18FA612D85EEEC4001DEE87B246BEAC64CF019BC28D4C4E2E1910ADC7F1'),
    'cmake_utilities': ('0.5.3','B80BA7AC010BF76C392021586A3E0E0E7ED9C52FCDB970145D2C42DBB198B136')
}

def local_components(build):
    # EIM 随附组件可离线编译。缺任何一个则让 IDF 组件管理器按清单下载。
    if not os.getenv("IDF_TOOLS_PATH"):
        return None
    base = Path(os.environ["IDF_TOOLS_PATH"]) / "components/espressif"
    found = {}
    for name, (version, sha) in DEPS.items():
        archives = list((base/name/version).glob("*.zip"))
        if len(archives) != 1 or hashlib.sha256(archives[0].read_bytes()).hexdigest() != sha.lower():
            return None
        found[name] = archives[0]
    dest = build / 'deps'
    for name, archive in found.items():
        flag = dest / (name + '.ready')
        digest = DEPS[name][1]
        if flag.exists() and flag.read_text() == digest and (dest/name/'CMakeLists.txt').is_file():
            continue
        path = str(dest/name)
        if os.name == 'nt' and path[1:3] == ":\\":
            path = "\\\\?\\" + path
        with zipfile.ZipFile(archive) as z:
            z.extractall(path)
        flag.write_text(digest, encoding="ascii")
    return dest

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("board", choices=["p4", "p4-v1"], help="p4 对应 v3.x，p4-v1 对应 v1.x")
    p.add_argument("--port", help="指定串口才会烧录并启动监视器，例如 COM7")
    p.add_argument("--online", action="store_true", help="强制使用 IDF 组件管理器")
    args = p.parse_args()
    if not os.getenv('IDF_PATH'):
        p.error('请先激活 ESP-IDF 6.1')
    build = ROOT / 'build'
    local = None if args.online else local_components(build)
    out = build / (args.board + ('' if local else '-managed'))
    out.mkdir(parents=True, exist_ok=True)
    opts = [sys.executable, str(Path(os.environ['IDF_PATH']) / 'tools/idf.py'),
            '-B', str(out), '-DIDF_TARGET=esp32p4', '-DSDKCONFIG=' + (out/'sdkconfig').as_posix()]
    if args.board == 'p4-v1':
        opts.append('-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.p4early')
    else:
        opts.append('-DSDKCONFIG_DEFAULTS=sdkconfig.defaults')
    os.environ['PYTHONUTF8'] = '1'
    os.environ['IDF_COMPONENT_MANAGER'] = '0' if local else '1'
    if local:
        opts.append('-DROBOT_DEPS=' + local.as_posix())
    elif args.online:
        opts.append('-DROBOT_ONLINE=ON')
    opts += ['-p', args.port, 'flash', 'monitor'] if args.port else ['build']
    return subprocess.call(opts, cwd=ROOT)

if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == '--prepare-deps':
        # 由 CMake 配置阶段调用，仅解压验证过的 ZIP，不会递归编译或接触串口。
        sys.exit(0 if local_components(Path(sys.argv[2]).resolve()) else 1)
    sys.exit(main())
