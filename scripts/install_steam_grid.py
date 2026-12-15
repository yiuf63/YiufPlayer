#!/usr/bin/env python3
"""把商店素材装进 Steam 的 grid 目录，让非 Steam 快捷方式有封面。

非 Steam 游戏的封面文件名规则（都放在 userdata/<账户>/config/grid/）：

    <appid>p.png       竖版封面   600x900   （库网格封面）
    <appid>.png        宽版封面   920x430   （最近游戏 / 大屏）
    <appid>_hero.png   头图       1920x620  （详情页顶部）
    <appid>_logo.png   标志       透明 PNG  （压在头图上）
    <appid>_icon.png   图标

**文件名里的 appid 必须是无符号 32 位。**

`shortcuts.vdf` 里的 `appid` 字段是**有符号 int32**（add_to_steam.py 写入的
是 `-1236099175` 这种负数）；而 Steam 找封面时用的是**无符号**值
（`3058868121`）。

本脚本第一版直接把 vdf 里读到的有符号值拼进文件名，会生成
`-1236099175.png` —— Steam 永远认不出来，封面不会显示。
必须做一次 `& 0xFFFFFFFF` 转换。

不写这一步的后果：Steam 里条目显示为灰底空白卡片，用户以为是坏掉的条目。
"""
import glob
import os
import shutil
import struct
import sys

_HERE = os.path.dirname(os.path.abspath(__file__))
# 两种运行位置都要能找到素材：
#   1. 仓库里：scripts/install_steam_grid.py → 上一级是仓库根
#   2. 发布包里：脚本与 steam/ 同在包根目录 → 上级是包根
# 原来的 `dirname(dirname(__file__))` 在发布包里会指到**包的外面**，
# 于是找不到 steam/grid/，一张图都不写还「成功退出」。
if os.path.isdir(os.path.join(_HERE, "steam", "grid")):
    ROOT = _HERE          # 发布包布局：脚本在包根
else:
    ROOT = os.path.dirname(_HERE)   # 仓库布局：脚本在 scripts/
CAPS = os.path.join(ROOT, "steam", "grid")


def parse_vdf(d, p=0):
    r = {}
    while p < len(d):
        t = d[p]; p += 1
        if t == 8:
            return r, p
        i = d.find(b"\x00", p)
        k = d[p:i].decode("utf-8", "ignore"); p = i + 1
        if t == 0:
            v, p = parse_vdf(d, p); r[k] = v
        elif t == 1:
            i = d.find(b"\x00", p)
            r[k] = d[p:i].decode("utf-8", "ignore"); p = i + 1
        elif t == 2:
            r[k] = struct.unpack("<i", d[p:p + 4])[0]; p += 4
    return r, p


def main():
    try:
        from PIL import Image
    except ImportError:
        print("缺少 Pillow：python3 -m pip install pillow")
        return 1

    steam_root = os.path.expanduser("~/.local/share/Steam")
    if not os.path.isdir(steam_root):
        steam_root = os.path.expanduser("~/.steam/steam")

    # 找 Yiuf Player 条目的 appid
    appids = set()
    for f in glob.glob(os.path.join(steam_root, "userdata", "*", "config", "shortcuts.vdf")):
        try:
            d = parse_vdf(open(f, "rb").read())[0]
        except Exception:
            continue
        for _, v in d.get("shortcuts", {}).items():
            if "yiuf" in str(v.get("AppName", "")).lower():
                aid = v.get("appid")
                if isinstance(aid, int):
                    # vdf 里是**有符号** int32（如 -1236099175），
                    # 文件名要用无符号（3058868121）
                    aid = aid & 0xFFFFFFFF
                appids.add(aid)
    if not appids:
        print("没有在 shortcuts.vdf 里找到 Yiuf Player 条目")
        return 1

    # 素材映射：Steam 文件名后缀 → 源图 → 目标尺寸
    #
    # **后缀与尺寸此前是反的。**
    #
    # 原来写的是：
    #     ""    → library-capsule (600x900)    ← 其实竖版是 `p`
    #     "p"   → (64, 64)                     ← 竖版封面被缩成 64x64 小图标
    #
    # 实测（第 170 轮）：Steam 的约定是
    #     <id>p.png  = 竖版 600x900（库网格封面）
    #     <id>.png   = 宽版 920x430（最近/大屏）
    # 按原映射装进去，库里只会显示一张 64x64 的缩略图。
    #
    # 源图直接取 `steam/grid/` 里已按正确尺寸画好的素材
    #（poster 600x900 / capsule 920x430 / hero 1920x620 / logo 800x300）。
    plan = {
        "p":       ("poster.png", (600, 900)),
        "":        ("capsule.png", (920, 430)),
        "_hero":   ("hero.png", (1920, 620)),
        "_logo":   ("logo.png", (800, 300)),
    }

    written = 0
    for acct in glob.glob(os.path.join(steam_root, "userdata", "*", "config")):
        grid = os.path.join(acct, "grid")
        os.makedirs(grid, exist_ok=True)
        for aid in appids:
            for suffix, (src, size) in plan.items():
                s = os.path.join(CAPS, src)
                if not os.path.exists(s):
                    continue
                dst = os.path.join(grid, f"{aid}{suffix}.png")
                # **logo 必须保留 alpha。**
                #
                # 其余三张是带背景的整图，转 RGB 没问题；但 logo 是
                # 透明 PNG（Steam 要求它叠在头图上）。第一版对所有图
                # 都 `.convert("RGB")`，透明区被压成**黑色** ——
                # 实测 `steam/grid/logo.png` 角落像素变成 (0,0,0)，
                # 装进库里就是一块黑底方块。
                im = Image.open(s)
                if suffix != "_logo":
                    im = im.convert("RGB")
                if im.size != size:
                    # 等比填充再居中裁切，避免拉伸变形
                    sw, sh = im.size
                    tw, th = size
                    scale = max(tw / sw, th / sh)
                    im = im.resize((int(sw * scale + 0.5), int(sh * scale + 0.5)),
                                   Image.LANCZOS)
                    nw, nh = im.size
                    im = im.crop(((nw - tw) // 2, (nh - th) // 2,
                                  (nw - tw) // 2 + tw, (nh - th) // 2 + th))
                im.save(dst, "PNG")
                written += 1
    print(f"已写入 {written} 张封面图（appid: {sorted(appids)}）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
