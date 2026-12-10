#!/usr/bin/env bash
# ============================================================================
# 收集 libmpv 的完整依赖闭包，供 SteamOS 包内自带。
#
# 为什么需要自带：
#   SteamOS 是不可变系统，每次系统更新都会重置 /usr。用户用 pacman 装的
#   mpv 会在升级后消失，所以「让用户装依赖」在产品上走不通。
#
#   上架 Steam 时 Steam Linux Runtime 会提供 glibc / ALSA / Pulse / X11 /
#   Vulkan 等基础库，但**不提供 libmpv 与 FFmpeg**，这两样必须自带。
#
# 为什么不精简：
#   本镜像里 libmpv 的完整闭包是 226 个文件 / 238MB，其中约一半是用不到
#   的可选后端（语音合成 flite、AV1 编码器 SvtAv1Enc/libaom、科学计算
#   lapack、SVG 渲染 librsvg…）。
#
#   但我们只做「移除死重」不做「关闭功能」：不关解码器，避免用户遇到
#   某个格式播不了才发现。最终决定是全带，理由：
#     · Steam depot 体积不是硬约束（只影响下载时间）
#     · 「某个库缺失导致特定场景崩」是很贵的一类 bug
#
# 用法（在构建容器内）：
#   ./scripts/collect-mpv-libs.sh <输出目录> <可执行文件>
#
# 产物：<输出目录>/lib/ 下的全部库，以及一份 libs-manifest.txt 记录来源。
# ============================================================================

set -euo pipefail

OUT_DIR="${1:?用法: $0 <输出目录> <可执行文件>}"
BIN="${2:?缺少可执行文件路径}"

LIB_DIR="$OUT_DIR/lib"
mkdir -p "$LIB_DIR"

echo "=== 收集依赖闭包 ==="
echo "  目标二进制: $BIN"

# Python 在这里比 bash 可靠：需要递归解析、去重、路径规范化。
python3 - "$BIN" "$LIB_DIR" <<'PY'
import os
import re
import shutil
import subprocess
import sys

binary, lib_dir = sys.argv[1], sys.argv[2]

# 这些库必须用系统的，不能自带。
#
# 原因分三类：
#   1. glibc 家族 —— 自带会导致动态链接器与系统不一致，直接崩
#   2. 图形/图形驱动 —— 绑定具体 GPU 与 Mesa 版本
#   3. 系统服务客户端 —— 要与运行中的 daemon 版本匹配
#
# 判断依据是「随发行版更新而变化的系统基础设施」，而不是体积大小。
SYSTEM_PATTERNS = [
    # glibc 家族
    r"^libc\.so", r"^libm\.so", r"^libpthread\.so", r"^libdl\.so",
    r"^librt\.so", r"^libresolv\.so", r"^libnsl\.so", r"^libutil\.so",
    r"^libmvec\.so", r"^ld-linux",
    # 编译器运行时
    r"^libgcc_s\.so", r"^libstdc\+\+\.so",
    # 基础
    r"^libz\.so",
    # 图形
    r"^libGL", r"^libEGL", r"^libGLX", r"^libGLdispatch",
    r"^libdrm\.so", r"^libgbm\.so", r"^libvulkan\.so",
    r"^libX11\.so", r"^libxcb", r"^libXext", r"^libXrandr", r"^libXi\.so",
    r"^libXcursor", r"^libXinerama", r"^libXfixes", r"^libXrender",
    r"^libwayland",
    # 系统服务
    r"^libdbus-1\.so", r"^libsystemd\.so", r"^libudev\.so",
    r"^libasound\.so", r"^libpulse",
    # glib 家族（被 librsvg / gio 依赖，但系统已有）
    r"^libglib-2\.0\.so", r"^libgobject-2\.0\.so", r"^libgio-2\.0\.so",
    r"^libgmodule-2\.0\.so", r"^libgthread-2\.0\.so", r"^libffi\.so",
    r"^libpcre2-8\.so", r"^libexpat\.so", r"^libuuid\.so",
    r"^libselinux\.so",
    # libmount / libblkid 不能自带。
    #
    # 实测踩坑：把 Debian 的 libmount.so.1 打进包后，Deck 上启动报
    #   lib/libmount.so.1: version `MOUNT_2_40' not found
    #   (required by /usr/lib/libgio-2.0.so.0)
    # 因为系统的 libgio 需要更新的 libmount 符号版本，而包里的是旧的。
    # 这类「被系统库反向依赖」的库必须用系统的。
    r"^libmount\.so", r"^libblkid\.so",
    # 同理：glib 家族的依赖链（libgio 依赖它们，版本必须与系统一致）
    r"^libgirepository", r"^libgpg-error", r"^libgcrypt",
    # librsvg 本身也排除：它是 glib 依赖链的入口，而我们用不到它。
    #
    # 依赖链：libmpv → librsvg → libgio → libmount/libblkid/libselinux
    # 这条链上的库版本必须与系统一致，否则报符号版本缺失。
    # 我们的界面图标是 src/ui/icons.cpp 里的 nanoVG 手绘路径，不用 SVG。
    r"^librsvg",
]
SYSTEM_RE = [re.compile(p) for p in SYSTEM_PATTERNS]


def is_system(name: str) -> bool:
    return any(r.search(name) for r in SYSTEM_RE)


def ldd_deps(path: str):
    """解析 ldd 输出，返回真实路径集合。"""
    try:
        out = subprocess.run(["ldd", path], capture_output=True, text=True,
                             timeout=30).stdout
    except Exception:
        return set()
    found = set()
    for line in out.splitlines():
        if "=>" not in line and not line.strip().startswith("/"):
            continue
        if "=>" in line:
            tail = line.split("=>", 1)[1].strip()
        else:
            tail = line.strip()
        part = tail.split(" ")[0].strip()
        if not part.startswith("/") or not os.path.exists(part):
            continue
        found.add(os.path.realpath(part))
    return found


# 递归收集
seen = set()
stack = [os.path.realpath(binary)]
while stack:
    cur = stack.pop()
    for dep in ldd_deps(cur):
        if dep in seen:
            continue
        seen.add(dep)
        stack.append(dep)

# 分类
system_libs, bundled = [], []
for p in sorted(seen):
    name = os.path.basename(p)
    if is_system(name):
        system_libs.append(p)
    else:
        bundled.append(p)

copied = 0
skipped_dup = 0
total_bytes = 0
manifest = []

for src in bundled:
    name = os.path.basename(src)
    dst = os.path.join(lib_dir, name)
    if os.path.exists(dst):
        skipped_dup += 1
        continue
    try:
        shutil.copy2(src, dst)
    except Exception as e:
        print(f"  警告：复制 {name} 失败: {e}", file=sys.stderr)
        continue
    size = os.path.getsize(dst)
    total_bytes += size
    copied += 1
    manifest.append(f"{name}\t{size}\t{src}")

# soname 软链：ldd 里的依赖是按 SONAME 引用的（如 libFLAC.so.12），
# 而实际文件名常带完整版本号（libFLAC.so.12.0.0）。只拷实际文件会让
# 动态链接器找不到。
#
# **必须读 ELF 里的真实 SONAME，不能靠文件名推断**。
# 第一版用「去掉末尾一到两段版本号」来猜，对 libFLAC.so.12.0.0 猜成
# libFLAC.so.12.0（多留了一段），结果 179 个软链全是错的。
# 真实 SONAME 是 libFLAC.so.12。
def read_soname(path: str):
    """从 ELF 的动态段里读 SONAME。失败返回 None。"""
    try:
        with open(path, "rb") as f:
            data = f.read()
    except Exception:
        return None
    if data[:4] != b"\x7fELF" or data[4] != 2:
        return None   # 只处理 64 位
    import struct
    try:
        e_shoff = struct.unpack_from("<Q", data, 0x28)[0]
        e_shentsize = struct.unpack_from("<H", data, 0x3A)[0]
        e_shnum = struct.unpack_from("<H", data, 0x3C)[0]
        e_shstrndx = struct.unpack_from("<H", data, 0x3E)[0]
        if e_shoff == 0 or e_shnum == 0:
            return None
        def sh(i):
            off = e_shoff + i * e_shentsize
            return struct.unpack_from("<IIQQQQIIQQ", data, off)
        strtab = sh(e_shstrndx)
        str_base = strtab[4]
        for i in range(e_shnum):
            s = sh(i)
            name_off = s[0]
            name = data[str_base + name_off:data.index(b"\0", str_base + name_off)].decode()
            if name == ".dynamic":
                dyn_off, dyn_size, link = s[4], s[5], s[6]
                dynstr = sh(link)
                dstr_base = dynstr[4]
                # DT_SONAME = 14
                for j in range(0, dyn_size, 16):
                    tag, val = struct.unpack_from("<QQ", data, dyn_off + j)
                    if tag == 0:
                        break
                    if tag == 14:
                        end = data.index(b"\0", dstr_base + val)
                        return data[dstr_base + val:end].decode()
                break
    except Exception:
        return None
    return None


linked = 0
for src in bundled:
    real = os.path.basename(src)
    soname = read_soname(src)
    if soname and soname != real:
        link_path = os.path.join(lib_dir, soname)
        if not os.path.exists(link_path):
            try:
                os.symlink(real, link_path)
                linked += 1
            except Exception:
                pass

with open(os.path.join(lib_dir, "libs-manifest.txt"), "w") as f:
    f.write("# 文件名\t字节\t来源路径\n")
    for line in manifest:
        f.write(line + "\n")

print(f"  自带库:  {copied} 个, {total_bytes / 1024 / 1024:.1f} MB")
print(f"  soname 软链: {linked} 个")
print(f"  用系统库: {len(system_libs)} 个")
if skipped_dup:
    print(f"  跳过重复: {skipped_dup} 个")
PY

echo "=== 完成 ==="
du -sh "$LIB_DIR"
