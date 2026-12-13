#!/usr/bin/env python3
"""把商店素材装进 Steam 的 grid 目录，让非 Steam 快捷方式有封面。

非 Steam 游戏的封面文件名规则（都放在 userdata/<账户>/config/grid/）：

    <appid>.png        竖版封面   600x900   （库列表 / 收藏夹）
    <appid>p.png       小图标     64x64     （最近游戏那一行）
    <appid>_hero.png   头图       3840x1240（详情页顶部）
    <appid>_logo.png   标志       1280x720  （压在头图上）

appid 用**有符号 32 位**（与 shortcuts.vdf 里的 "appid" 字段一致）。

不写这一步的后果：Steam 里条目显示为灰底空白卡片，用户以为是坏掉的条目。
"""
import glob
import os
import shutil
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CAPS = os.path.join(ROOT, "docs", "store-assets", "capsules")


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
                appids.add(v.get("appid"))
    if not appids:
        print("没有在 shortcuts.vdf 里找到 Yiuf Player 条目")
        return 1

    # 素材映射：Steam 文件名后缀 → 源图 → 目标尺寸
    plan = {
        "":        ("library-capsule.png", (600, 900)),
        "p":       ("library-capsule.png", (64, 64)),
        "_hero":   ("library-hero.png", (3840, 1240)),
        "_logo":   ("library-logo.png", (1280, 720)),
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
                im = Image.open(s).convert("RGB")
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
