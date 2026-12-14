#!/usr/bin/env python3
"""MotoNav 1.75C 圆屏烧录助手.

针对 Waveshare ESP32-S3-Touch-AMOLED-1.75C（32MB flash）设计。

为什么不能直接照搬官方 1.75 的刷法
--------------------------------
官方 1.75 是 16MB flash，MotoNav 用 `app3M_fat9M_16MB` 分区方案，
app0 落在 0x10000。而微雪 1.75C 的**出厂固件分区表完全不同**：
factory 应用在 0x110000（9MB），0x10000 落在 nvs 分区内部。

所以同一块板上可能存在两种分区布局：
  路线 A：分区表已是 MotoNav 布局（app0 @ 0x10000 / 3MB）
          → 只写 0x10000，不碰引导区，最安全
  路线 B：分区表还是微雪出厂布局（factory @ 0x110000）
          → 必须先烧完整镜像重建分区表，再谈应用固件

本脚本的 preflight 会读出真实分区表并判定属于哪条路线，
flash 前也会再校验一次，避免写到错误地址。

用法:
    python motonav-flash.py list
    python motonav-flash.py preflight --port COM3        # 到手首检（只读+备份）
    python motonav-flash.py flash     --port COM3 --bin <app_0x10000.bin> --yes
    python motonav-flash.py flashfull --port COM3 --bin <full_0x0.bin> --yes
    python motonav-flash.py restore   --port COM3 --yes  # 刷回微雪出厂固件
    python motonav-flash.py monitor   --port COM3

安全约束:
    * 任何写入都要求显式 --yes
    * flash 只写 0x10000，且写前强制校验分区表
    * flashfull 只写 0x0 完整镜像，且要求先做过备份
"""
from __future__ import annotations

import argparse
import os
import struct
import subprocess
import sys
import tempfile

APP_OFFSET = 0x10000
APP_PARTITION_SIZE = 0x300000  # 3 MB，app3M_fat9M_16MB 方案
PT_OFFSET = 0x8000
PT_SIZE = 0xC00
PT_MAGIC = 0x50AA

# 备份范围：bootloader + 分区表 + nvs + otadata + phy_init
BACKUP_LEN = 0x110000

def _resolve_root() -> str:
    """定位项目根（backup / downloads / firmware-build 所在的那一层）.

    优先用环境变量 MOTONAV_ROOT；否则从脚本所在目录往上找，谁下面有这些目录就用谁。
    这样脚本放在 <项目根>/tools/ 或仓库的 scripts/ 下都能自动找到正确位置。
    """
    env = os.environ.get("MOTONAV_ROOT")
    if env:
        return os.path.abspath(env)
    here = os.path.dirname(os.path.abspath(__file__))
    probe = here
    for _ in range(3):
        probe = os.path.dirname(probe)
        for marker in ("downloads", "firmware-build", "backup"):
            if os.path.isdir(os.path.join(probe, marker)):
                return probe
    return os.path.dirname(here)


ROOT = _resolve_root()
BACKUP_DIR = os.path.join(ROOT, "backup")
FACTORY_BIN = os.path.join(
    ROOT, "downloads", "ESP32-S3-Touch-AMOLED-1.75C_FactoryOnly_20260114.bin"
)

PART_TYPES = {0: "app", 1: "data"}
PART_SUB = {
    (0, 0x00): "factory", (0, 0x10): "ota_0", (0, 0x11): "ota_1",
    (1, 0x00): "ota", (1, 0x01): "phy", (1, 0x02): "nvs",
    (1, 0x03): "coredump", (1, 0x04): "nvs_keys",
    (1, 0x81): "fat", (1, 0x82): "spiffs", (1, 0x83): "littlefs",
}


def run(args: list[str], quiet: bool = False) -> int:
    if not quiet:
        print("+ python -m esptool " + " ".join(args), flush=True)
    return subprocess.call([sys.executable, "-m", "esptool", *args],
                           stdout=subprocess.DEVNULL if quiet else None)


def port_args(port: str, baud: int = 921600) -> list[str]:
    return ["--chip", "esp32s3", "--port", port, "--baud", str(baud)]


def parse_partition_table(data: bytes) -> list[dict]:
    """解析 ESP-IDF 分区表二进制。"""
    entries: list[dict] = []
    off = 0
    while off + 32 <= len(data):
        e = data[off:off + 32]
        if struct.unpack("<H", e[0:2])[0] != PT_MAGIC:
            break
        ptype, psub = e[2], e[3]
        p_off, p_size = struct.unpack("<II", e[4:12])
        label = e[12:28].split(b"\x00")[0].decode("ascii", "replace")
        entries.append({
            "type": ptype, "sub": psub, "offset": p_off,
            "size": p_size, "label": label,
            "type_name": PART_TYPES.get(ptype, f"?{ptype}"),
            "sub_name": PART_SUB.get((ptype, psub), hex(psub)),
        })
        off += 32
    return entries


def read_partition_table(port: str, baud: int = 921600) -> list[dict] | None:
    """从设备读出分区表并解析，失败返回 None。"""
    tmp = os.path.join(tempfile.gettempdir(), "motonav_pt.bin")
    code = run([*port_args(port, baud), "read-flash",
                hex(PT_OFFSET), hex(PT_SIZE), tmp], quiet=True)
    if code != 0 or not os.path.exists(tmp):
        return None
    with open(tmp, "rb") as f:
        data = f.read()
    os.remove(tmp)
    return parse_partition_table(data) or None


def classify(entries: list[dict] | None, image_size: int) -> tuple[str, str]:
    """判定部署路线。返回 (路线代号, 说明)。"""
    if not entries:
        return "?", "读不到有效分区表，无法判定"

    apps = [e for e in entries if e["type"] == 0]
    if not apps:
        return "?", "分区表中没有应用分区"

    first = min(apps, key=lambda e: e["offset"])

    if first["offset"] == APP_OFFSET:
        if first["size"] >= image_size:
            return "A", f"应用区在 0x10000 / {first['size']/1048576:.2f} MB，可直接写应用镜像"
        return "B", f"应用区在 0x10000 但只有 {first['size']/1048576:.2f} MB，装不下镜像"

    return "B", (f"应用区在 0x{first['offset']:X}（{first['size']/1048576:.2f} MB），"
                 "与 MotoNav 布局不符；0x10000 会落在其它分区里，必须先重建分区表")


def show_table(entries: list[dict]) -> None:
    print(f"  {'类型':<6}{'子类型':<10}{'偏移':<12}{'大小':<12}标签")
    print("  " + "-" * 58)
    for e in entries:
        print(f"  {e['type_name']:<6}{e['sub_name']:<10}"
              f"0x{e['offset']:08X}  {e['size']/1048576:>6.2f} MB   {e['label']}")


def cmd_list(_args: argparse.Namespace) -> int:
    try:
        from serial.tools import list_ports
    except ImportError:
        print("需要 pyserial：python -m pip install pyserial")
        return 1

    found = False
    for p in list_ports.comports():
        found = True
        vid = f"  VID:PID={p.vid:04x}:{p.pid:04x}" if p.vid else ""
        print(f"{p.device:10} {p.description}{vid}")
    if not found:
        print("没有检测到串口。检查 USB 线是否支持数据、板子是否已上电。")
    return 0


def cmd_info(args: argparse.Namespace) -> int:
    code = run([*port_args(args.port), "flash-id"])
    if code != 0:
        print("\n连接失败，依次排查：")
        print("  1. 这根 USB 线只能充电 → 换数据线")
        print("  2. 端口号不对 → 先跑 list")
        print("  3. 没进下载模式 → 按住 BOOT 再插 USB")
        print("  4. 驱动未装 → 设备管理器看是否有未知设备")
    return code


def _do_backup(port: str, out: str) -> bool:
    """备份引导区，失败自动降速重试。"""
    for baud in (921600, 460800, 115200):
        print(f"  尝试 {baud} 波特率…", flush=True)
        code = run([*port_args(port, baud), "read-flash",
                    "0x0", hex(BACKUP_LEN), out], quiet=True)
        if code == 0 and os.path.exists(out) and os.path.getsize(out) == BACKUP_LEN:
            return True
        print(f"  {baud} 失败，降速重试", flush=True)
        if os.path.exists(out):
            os.remove(out)
    return False


def cmd_preflight(args: argparse.Namespace) -> int:
    print("=" * 64)
    print("MotoNav 到手首检（只读，不写入设备）")
    print("=" * 64)

    print("\n[1/4] 识别芯片")
    if run([*port_args(args.port), "chip-id"], quiet=True) != 0:
        print("  ✗ 连不上。按 info 命令的排查步骤处理。")
        return 1
    print("  ✓ 芯片有响应")

    print("\n[2/4] 读取 flash 信息")
    tmp_id = os.path.join(tempfile.gettempdir(), "motonav_flashid.txt")
    with open(tmp_id, "w") as f:
        subprocess.call([sys.executable, "-m", "esptool",
                         *port_args(args.port), "flash-id"],
                        stdout=f, stderr=subprocess.STDOUT)
    flash_text = open(tmp_id, encoding="utf-8", errors="replace").read()
    os.remove(tmp_id)
    mfr = next((ln.strip() for ln in flash_text.splitlines()
                if "Manufacturer" in ln or "Detected flash size" in ln), None)
    for ln in flash_text.splitlines():
        if "Detected flash size" in ln or "Manufacturer" in ln:
            print("  " + ln.strip())
    if "32MB" in flash_text:
        print("  ✓ 32 MB，符合 1.75C 特征")
    else:
        print("  ⚠ 没能确认 32MB。若实际是 16MB，说明这不是 1.75C，先停下来核对型号。")

    print("\n[3/4] 读取分区表并判定路线")
    plen = os.path.getsize(os.path.join(
        ROOT, "firmware-build",
        "MotoNav_universal_1.75_v7.12.10-pages.175c.9_panel0_app_0x10000.bin"))
    entries = read_partition_table(args.port)
    if not entries:
        print("  ✗ 分区表读取失败。可能是串口不稳，重跑一次 preflight。")
        route, reason = "?", "分区表不可读"
    else:
        show_table(entries)
        route, reason = classify(entries, plen)
        print(f"\n  判定：路线 {route} —— {reason}")

    print("\n[4/4] 备份引导区")
    os.makedirs(BACKUP_DIR, exist_ok=True)
    out = os.path.join(BACKUP_DIR, args.output or "head_0x0_0x110000.bin")
    if _do_backup(args.port, out):
        import hashlib
        h = hashlib.sha256(open(out, "rb").read()).hexdigest()
        print(f"  ✓ 已保存 {out}")
        print(f"    {BACKUP_LEN} 字节  sha256={h[:16]}…")
        print("    备份文件不要删，这是唯一的回滚凭证。")
        bak_ok = True
    else:
        print("  ✗ 备份失败。**不要继续烧录**，换个 USB 口或降速重试。")
        bak_ok = False

    print("\n" + "=" * 64)
    if route == "A" and bak_ok:
        print("结论：走路线 A —— 直接写应用区")
        print("  python motonav-flash.py flash --port %s \\" % args.port)
        print("    --bin firmware-build/MotoNav_universal_1.75_..._app_0x10000.bin --yes")
    elif route == "B" and bak_ok:
        print("结论：走路线 B —— 必须先重建分区表")
        print("  分区表还是微雪出厂布局，直接写 0x10000 会覆盖 nvs 且不会被引导。")
        print("  确认备份成功后执行：")
        print("  python motonav-flash.py flashfull --port %s \\" % args.port)
        print("    --bin firmware-build/MotoNav_universal_1.75_..._full_0x0.bin --yes")
    elif not bak_ok:
        print("结论：备份未完成，禁止烧录。先解决连接稳定性。")
    else:
        print("结论：判定失败，先处理上面的问题再继续。")
    print("=" * 64)
    return 0 if bak_ok else 2


def cmd_backup(args: argparse.Namespace) -> int:
    os.makedirs(BACKUP_DIR, exist_ok=True)
    out = os.path.join(BACKUP_DIR, args.output or "head_0x0_0x110000.bin")
    print(f"备份 0x0 - 0x{BACKUP_LEN:X}（bootloader + 分区表 + nvs）")
    if _do_backup(args.port, out):
        print(f"✓ 已保存 {out}（{os.path.getsize(out)} 字节）")
        return 0
    print("✗ 备份失败")
    return 1


def _check_app_image(path: str) -> bool:
    if not os.path.exists(path):
        print(f"找不到文件：{path}")
        return False
    name = os.path.basename(path).lower()
    size = os.path.getsize(path)

    if "full_0x0" in name or name.endswith("merged.bin"):
        print("拒绝：这是整片镜像（含 bootloader + 分区表）。")
        print("请用 flashfull 命令，或改用 *_app_0x10000.bin。")
        return False
    if name.endswith((".ipa", ".zip", ".json")):
        print("拒绝：这不是固件镜像。")
        return False
    if size > APP_PARTITION_SIZE:
        print(f"拒绝：{size} 字节已超过 3 MB 应用分区。")
        return False
    with open(path, "rb") as f:
        if f.read(1) != b"\xe9":
            print("拒绝：文件头不是 0xE9，不是 ESP 固件镜像。")
            return False
    print(f"✓ 镜像检查通过：{os.path.basename(path)}（{size} 字节）")
    return True


def cmd_flash(args: argparse.Namespace) -> int:
    if not _check_app_image(args.bin):
        return 1
    size = os.path.getsize(args.bin)

    print("\n校验设备分区表…")
    entries = read_partition_table(args.port)
    route, reason = classify(entries, size)
    if entries:
        show_table(entries)
    print(f"判定：路线 {route} —— {reason}")
    if route != "A":
        print("\n拒绝写入。当前分区表不适合直接写 0x10000。")
        print("先跑 preflight 做备份，再按提示走 flashfull。")
        return 1

    if not args.yes:
        print(f"\n预演（加 --yes 才真正写入）：")
        print(f"  write-flash 0x{APP_OFFSET:X} {args.bin}")
        return 0

    # esptool 5.x 把 --flash-size 归到 write-flash 子命令下，放在全局位置会报
    # "No such option '--flash-size'"（4.x 才行）。这里按 5.x 的位置传。
    code = run([*port_args(args.port), "write-flash", "--flash-size", "keep",
                hex(APP_OFFSET), args.bin])
    if code == 0:
        print("\n✓ 写入完成。串口应出现：MotoNav ready, firmware v7.12.*")
        print(f"  看日志：python motonav-flash.py monitor --port {args.port}")
    return code


def cmd_flashfull(args: argparse.Namespace) -> int:
    if not os.path.exists(args.bin):
        print(f"找不到文件：{args.bin}")
        return 1
    name = os.path.basename(args.bin).lower()
    if not ("full_0x0" in name or name.endswith("merged.bin")):
        print("拒绝：flashfull 只接受完整镜像（*_full_0x0.bin）。")
        return 1

    bak = os.path.join(BACKUP_DIR, "head_0x0_0x110000.bin")
    if not args.skip_backup_check and not os.path.exists(bak):
        print("拒绝：还没找到引导区备份。")
        print("先跑：python motonav-flash.py preflight --port <端口>")
        return 1

    print("=" * 64)
    print("写入完整镜像到 0x0（会替换 bootloader 与分区表）")
    print("=" * 64)
    print(f"  镜像：{os.path.basename(args.bin)}（{os.path.getsize(args.bin)} 字节）")
    print("  影响：分区表变成 app3M_fat9M_16MB，原厂 factory 分区不再被引用")
    print("  回滚：python motonav-flash.py restore --port <端口> --yes")
    if not args.yes:
        print("\n确认后加 --yes。")
        return 0

    code = run([*port_args(args.port), "write-flash", "0x0", args.bin])
    if code == 0:
        print("\n✓ 写入完成，分区表已重建为 app3M_fat9M_16MB")
        print(f"  看日志：python motonav-flash.py monitor --port {args.port}")
    return code


def cmd_restore(args: argparse.Namespace) -> int:
    if not os.path.exists(FACTORY_BIN):
        print(f"找不到出厂固件：{FACTORY_BIN}")
        return 1
    print("=" * 64)
    print("刷回微雪官方出厂固件（写 0x0，32MB 整片）")
    print("=" * 64)
    if not args.yes:
        print("确认后加 --yes。")
        return 0
    return run([*port_args(args.port), "write-flash", "0x0", FACTORY_BIN])


def cmd_monitor(args: argparse.Namespace) -> int:
    try:
        import serial
    except ImportError:
        print("需要 pyserial：python -m pip install pyserial")
        return 1
    print(f"监听 {args.port} @ {args.baud}，Ctrl+C 退出")
    with serial.Serial(args.port, args.baud, timeout=1) as ser:
        try:
            while True:
                line = ser.readline()
                if line:
                    print(line.decode("utf-8", errors="replace").rstrip())
        except KeyboardInterrupt:
            print("\n已退出")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="MotoNav 1.75C 烧录助手")
    sub = ap.add_subparsers(dest="cmd", required=True)

    sub.add_parser("list", help="列出串口").set_defaults(func=cmd_list)

    p = sub.add_parser("info", help="读芯片与 flash 信息")
    p.add_argument("--port", required=True)
    p.set_defaults(func=cmd_info)

    p = sub.add_parser("preflight", help="到手首检：识别+读分区表+备份（只读）")
    p.add_argument("--port", required=True)
    p.add_argument("--output", help="备份文件名")
    p.set_defaults(func=cmd_preflight)

    p = sub.add_parser("backup", help="只做引导区备份")
    p.add_argument("--port", required=True)
    p.add_argument("--output")
    p.set_defaults(func=cmd_backup)

    p = sub.add_parser("flash", help="写应用区 0x10000（需分区表匹配）")
    p.add_argument("--port", required=True)
    p.add_argument("--bin", required=True)
    p.add_argument("--yes", action="store_true")
    p.set_defaults(func=cmd_flash)

    p = sub.add_parser("flashfull", help="写完整镜像到 0x0（重建分区表）")
    p.add_argument("--port", required=True)
    p.add_argument("--bin", required=True)
    p.add_argument("--yes", action="store_true")
    p.add_argument("--skip-backup-check", action="store_true")
    p.set_defaults(func=cmd_flashfull)

    p = sub.add_parser("restore", help="刷回微雪出厂固件")
    p.add_argument("--port", required=True)
    p.add_argument("--yes", action="store_true")
    p.set_defaults(func=cmd_restore)

    p = sub.add_parser("monitor", help="查看串口日志")
    p.add_argument("--port", required=True)
    p.add_argument("--baud", type=int, default=115200)
    p.set_defaults(func=cmd_monitor)

    args = ap.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
