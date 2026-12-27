#!/usr/bin/env python3
"""检查商店素材是否符合 Valve 规范。

## 为什么需要它

这些图长期靠手工核对，出过两次问题：
- 小宣传图只有 logo 没有产品名（Valve 明确要求含产品名）
- 播放页截图实际抓的是媒体库（两图逐像素相同，但脚本仍打印 ✓）

人工核对每次都要开图看，而且看不出「两张图一模一样」这种问题。
这里用可量化的判据兜住。

## 判据来源

- 尺寸：Steamworks「Store Graphical Assets」（2024-08 后的新尺寸）
- 图标：App Icon 184×184 JPG、Shortcut Icon 256/512 PNG
- 库资产：Library Hero 无文字+中心安全区、Library Logo RGBA 透明
- 截图：必须 exclusively show the gameplay，不得有营销文字/奖项
- 宣传片：真实 gameplay 录制（时间变化检查）、规格/码率/不旧于截图
"""
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CAPS = ROOT / "docs/store-assets/capsules"
ICONS = ROOT / "docs/store-assets/icons"
SHOTS = ROOT / "docs/store-assets/screenshots"

# Valve 官方 2026 规格（2024-08 起旧尺寸不再接受）
CAPSULE_SPEC = {
    "header-capsule.png":   (920, 430),
    "small-capsule.png":    (462, 174),
    "main-capsule.png":     (1232, 706),
    "vertical-capsule.png": (748, 896),
    "library-capsule.png":  (600, 900),
    "library-header.png":   (920, 430),
    "library-hero.png":     (3840, 1240),
    "library-logo.png":     (1280, 720),
    "page-background.png":  (1438, 810),
}

# 必须含产品名的图（小图单独出现，没有上下文）
# **必须有产品名的图。**
#
# 注意 `library-hero.png` **不在这里** —— 恰恰相反，Valve 规定
# 库主视觉不得含任何文字：
#   "This image cannot include any text."（[库资产] 文档原文）
# 它原来被错误地列进 NEEDS_NAME，于是「hero 上有产品名」这个
# **违规**状态被检查当成了合格。
NEEDS_NAME = {"header-capsule.png", "small-capsule.png", "main-capsule.png",
              "vertical-capsule.png", "library-capsule.png",
              "library-header.png"}

# 反过来：**不得含文字**的图。
# 判据与 NEEDS_NAME 相反 —— 亮像素横向跨度必须很小（只有图形，无文字行）。
NO_TEXT = {"library-hero.png", "page-background.png"}
# 库标志按规范只放标志
LOGO_ONLY = {"library-logo.png"}

# **必须带透明通道的图。**
#
# Valve 库徽标规范原文（Steamworks「库资产」）：
#   「此图片应仅包含游戏的徽标文字……并应使用透明背景。」
#   「PNG 图片应具有透明背景。」
#
# 实测（第 111 轮）：`library-logo.png` 原本是 **RGB 模式**，
# 深蓝色渐变背景被烤进图里。它会被叠加在库主页图片上，
# 那块背景会显示成一个突兀的深色方块。
# 而当时的检查只验尺寸与「内容只有标志」，**完全没看 alpha 通道**。
NEEDS_ALPHA = {"library-logo.png"}

MIN_SHOTS = 5
SHOT_SIZE = (1920, 1080)


def _ensure_deps():
    """确保 PIL/numpy 可用；必要时切换解释器重跑。

    本机系统 python3 常常没有 Pillow，而项目里另有一个装了依赖的 venv。
    直接报「缺依赖」会让 check-all.sh 把这项记为跳过 —— 跳过次数多了
    就没人再看，最后等于没检查。所以这里主动找一个能用的解释器。
    """
    try:
        import PIL  # noqa: F401
        import numpy  # noqa: F401
        return True
    except ImportError:
        pass

    import os
    import shutil
    import subprocess
    # 候选解释器必须先确认真的能 import PIL/numpy：
    # 只判断路径存在会让一个「存在但缺依赖 / 指向当前解释器」的 venv
    # 无限递归重跑自己（实测 /tmp/venv_np2/bin/python 就是这种情况，
    # 会 fork 出几百个进程直到 EAGAIN）。
    cands = [
        shutil.which("python3.14"),
        shutil.which("python3.13"),
        shutil.which("python3.12"),
        "/tmp/venv_np2/bin/python",
        "/tmp/venv_np/bin/python",
    ]
    seen = {os.path.realpath(__import__("sys").executable)}
    for c in cands:
        if not c or not os.path.exists(c):
            continue
        real = os.path.realpath(c)
        if real in seen:
            continue
        seen.add(real)
        try:
            probe = subprocess.run(
                [c, "-c", "import PIL, numpy"],
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                stdin=subprocess.DEVNULL, timeout=20)
        except (OSError, subprocess.SubprocessError):
            continue
        if probe.returncode != 0:
            continue
        r = subprocess.run([c, __file__] + __import__("sys").argv[1:])
        __import__("sys").exit(r.returncode)
    print("需要 Pillow 与 numpy：pip install pillow numpy")
    return False


def main():
    if not _ensure_deps():
        return 2
    from PIL import Image
    import numpy as np

    ok = True
    n_caps = 0
    n_shots = 0

    # **截图必须比 UI 源码新，否则商店页展示的是过期界面。**
    #
    # 实测踩到：docs/store-assets/screenshots/ 的 12 张图拍摄于
    # 2026-12-14 00:44，之后 `player_activity.cpp` 又加了三个功能行
    #（A-B 循环 / 睡眠定时 / 字幕样式）。旧截图的播放列表对话框里
    # 一个都没有 —— 而 store 检查只数张数，照样「通过」。
    #
    # 商店页是审核的第一道关，展示的功能与实际不符比「少一张图」更糟。
    #
    # **阈值从 0.5 天收紧到 0**（第 253 轮）：0.5 天（12 小时）容差
    # 让「改完 UI 源码但还没重拍」的截图仍然通过 —— 与 package_check
    # 的教训完全相同（发布包当初用 2 小时/20 分钟容差都放过了过期包，
    # 最后改成无容差）。这里同样不给容差：源码比截图新就必须重拍。
    # 唯一允许 1 秒级时间戳精度抖动。
    #
    # 注意：`git clone` 会把所有文件 mtime 设为同一时刻，此时
    # lag_days≈0，不会误报；只有「源码确实比截图新」才会失败。
    ui_dirs = [ROOT / "src" / "activity", ROOT / "src" / "view",
               ROOT / "src" / "ui"]
    newest_ui = 0.0
    newest_ui_file = ""
    for d in ui_dirs:
        if not d.exists():
            continue
        for f in d.rglob("*.cpp"):
            mt = f.stat().st_mtime
            if mt > newest_ui:
                newest_ui, newest_ui_file = mt, f.relative_to(ROOT)
    shots = sorted(SHOTS.glob("*.png"))
    if shots and newest_ui > 0:
        oldest_shot = min(f.stat().st_mtime for f in shots)
        lag_days = (newest_ui - oldest_shot) / 86400.0
        if lag_days > 1.0 / 86400.0:   # 1 秒时间戳精度容差
            ok = False
            print(f" ✗ 截图比 UI 源码旧 {lag_days * 24:.1f} 小时 —— "
                  f"商店页展示的是过期界面，请重新生成"
                  f"（最新 UI 源码：{newest_ui_file}）")
        else:
            print(f" ✓ 截图不旧于 UI 源码（旧 {max(0.0, lag_days) * 24:.1f} 小时）")
    print("── 宣传图 ──")
    for name, (w, h) in CAPSULE_SPEC.items():
        p = CAPS / name
        if not p.exists():
            print(f" ✗ {name:24s} 缺失")
            ok = False
            continue
        im = Image.open(p)
        if im.size != (w, h):
            print(f" ✗ {name:24s} {im.size} → 应为 {w}x{h}")
            ok = False
            continue
        # **必须真的检查「有没有产品名」。**
        #
        # setUp 时定义了 NEEDS_NAME / LOGO_ONLY 却从没使用 —— 于是
        # small-capsule.png 只有 logo 没有产品名这个缺陷长期存在，
        # 而检查一直打印 ✓。变量定义了不用的守卫等于没有守卫。
        #
        # 判据：图里有文字就意味着存在「亮度较高且成块的细小区域」。
        # 纯 logo 图的大色块方差低；带产品名的图会在 logo 下方多出一块
        # 文字行，表现为下方 45% 区域存在高对比小块。
        # 判据：**最大横向跨度占图宽的比例**。
        #
        # 试过两种无效判据：
        #   · 亮像素行数 —— logo 本身在下方区域也有亮像素，纯 logo 图
        #     同样有 10 行（有文字的是 12 行），区分不开。
        #   · 亮像素总数 —— 两者接近。
        #
        # 真正的差别在**横向分布**：产品名是一行横跨较宽的文字
        #（实测跨度 82px / 231px = 35%），纯 logo 集中在中间
        #（46px / 231px = 20%）。
        #
        # 阈值取 0.28：落在两者之间，留有余量。
        a = np.asarray(im.convert("L"), dtype=np.uint8)
        h_, w_ = a.shape
        lower = a[int(h_ * 0.55):, :]
        bright = lower > 150
        max_span = 0
        for row in bright:
            idx = np.where(row)[0]
            if idx.size:
                max_span = max(max_span, int(idx[-1] - idx[0]))
        span_ratio = max_span / float(w_)

        if name in NO_TEXT:
            # 文字行的特征是「横向跨度大」；纯图形集中在中间。
            if span_ratio >= 0.28:
                print(f" ✗ {name:24s} 疑似含文字"
                      f"（横向跨度占图宽 {span_ratio:.0%}），"
                      f"Valve 规定库主视觉不得含任何文字")
                ok = False

        if name in NEEDS_NAME:
            if span_ratio < 0.28:
                print(f" ✗ {name:24s} 看不到产品名"
                      f"（横向跨度仅占图宽 {span_ratio:.0%}，疑似只有 logo）")
                ok = False
                del im, a
                continue
        elif name in LOGO_ONLY:
            # 库标志按规范只放标志，有大量文字反而不对 —— 这里只提示不判负
            pass

        print(f" ✓ {name:24s} {w}x{h}")
        n_caps += 1
        del im, a

    # ── Community / Client Icons（App Icon 与 Shortcut Icon）──
    print("\n── App Icon / Shortcut Icon ──")
    app_icon = ICONS / "app-icon.jpg"
    if not app_icon.exists():
        print(" ✗ 缺少 icons/app-icon.jpg（Valve 要求 184×184 JPG）")
        ok = False
    else:
        im = Image.open(app_icon)
        if im.size != (184, 184):
            print(f" ✗ app-icon.jpg {im.size} → 应为 184x184")
            ok = False
        elif im.format != "JPEG" or im.mode not in ("RGB", "L"):
            print(f" ✗ app-icon.jpg 格式 {im.format}/{im.mode} → 应为不透明 JPEG（alpha 会被填黑）")
            ok = False
        else:
            a = np.asarray(im.convert("RGB"))
            if a.std() < 5.0:
                print(" ✗ app-icon.jpg 几乎是单色图")
                ok = False
            else:
                print(f" ✓ app-icon.jpg             {im.size} {im.mode} JPEG std={a.std():.0f}")
    shortcut = ICONS / "shortcut-icon.png"
    if not shortcut.exists():
        print(" ✗ 缺少 icons/shortcut-icon.png（Valve 要求 256/512 PNG 或 ICO）")
        ok = False
    else:
        im = Image.open(shortcut)
        if im.size not in ((256, 256), (512, 512)):
            print(f" ✗ shortcut-icon.png {im.size} → 应为 256x256 或 512x512")
            ok = False
        elif im.format != "PNG" or im.mode not in ("RGBA", "LA"):
            print(f" ✗ shortcut-icon.png 格式 {im.format}/{im.mode} → 应为带透明通道 PNG")
            ok = False
        else:
            a = np.asarray(im.convert("RGBA"))
            if a[:, :, :3].std() < 5.0:
                print(" ✗ shortcut-icon.png 几乎是单色图")
                ok = False
            else:
                print(f" ✓ shortcut-icon.png       {im.size} {im.mode} PNG std={a[:, :, :3].std():.0f}")

    # 库徽标（完整品牌名 / 透明背景 / 内容占有足够面积）
    logo_path = CAPS / "library-logo.png"
    if logo_path.exists():
        im = Image.open(logo_path)
        if im.mode in ("RGBA", "LA"):
            rgba = np.asarray(im.convert("RGBA"))
            al = rgba[:, :, 3]
            corners_zero = all(int(al[y, x]) == 0
                               for y, x in ((0, 0), (0, -1), (-1, 0), (-1, -1)))
            ys, xs = np.where(al > 8)
            bw = int(xs.max() - xs.min() + 1) if xs.size else 0
            bh = int(ys.max() - ys.min() + 1) if ys.size else 0
            if not corners_zero or bw < im.width * 0.35 or bh < im.height * 0.05:
                print(f" ✗ library-logo 透明/内容异常：四角透明={corners_zero} "
                      f"内容 {bw}x{bh}")
                ok = False
            else:
                print(f" ✓ library-logo            RGBA 四角透明，内容 {bw}x{bh}")

    # 库主视觉中心安全区（860×380）必须包含核心图形
    hero_path = CAPS / "library-hero.png"
    if hero_path.exists():
        im = Image.open(hero_path)
        a = np.asarray(im.convert("L"), dtype=float)
        h_, w_ = a.shape
        cx0, cy0 = (w_ - 860) // 2, (h_ - 380) // 2
        safe = a[cy0:cy0 + 380, cx0:cx0 + 860]
        bright_in_safe = int((safe > 140).sum())
        if safe.std() < 2.0 or bright_in_safe < 200:
            print(f" ✗ library-hero 中心安全区内容不足（std={safe.std():.1f}，"
                  f"亮像素={bright_in_safe}）")
            ok = False
        else:
            print(f" ✓ library-hero 中心 860×380 安全区有内容"
                  f"（亮像素 {bright_in_safe}）")

    print("\n── 截图 ──")
    shots = sorted(SHOTS.glob("*.png"))
    if len(shots) < MIN_SHOTS:
        print(f" ✗ 只有 {len(shots)} 张，Valve 要求至少 {MIN_SHOTS} 张")
        ok = False
    hashes = {}
    # 透明通道检查（库徽标）
    for name in NEEDS_ALPHA:
        fp2 = CAPS / name
        if not fp2.exists():
            continue
        im2 = Image.open(fp2)
        if im2.mode not in ("RGBA", "LA"):
            print(f" ✗ {name:26s} 模式是 {im2.mode}，"
                  f"Valve 要求透明背景的 PNG（RGBA）")
            ok = False
            continue
        alpha = np.asarray(im2.getchannel("A"))
        transparent_ratio = float((alpha == 0).mean())
        # 大部分区域应当是透明的（徽标只占一小块）
        if transparent_ratio < 0.3:
            print(f" ✗ {name:26s} 透明像素仅 "
                  f"{transparent_ratio * 100:.1f}%，背景没去掉")
            ok = False
        else:
            print(f" ✓ {name:26s} RGBA，透明区域 "
                  f"{transparent_ratio * 100:.1f}%")

    for p in shots:
        im = Image.open(p)
        # Valve 接受 1920×1080 **或** 3840×2160（4K）。
        # 原来写死 1920×1080，会把合法的 4K 截图判成错误 ——
        # 那会逼着人把好素材降采样，没必要。
        if im.size not in (SHOT_SIZE, (3840, 2160)):
            print(f" ✗ {p.name:26s} {im.size} → 应为 1920x1080 或 3840x2160")
            ok = False
            continue
        a = np.asarray(im.convert("RGB"))
        # **两张图完全相同 = 一定抓错了**。
        # 实测出过：播放页截图实际抓的是媒体库，脚本因为「有帧」就
        # 打了 ✓。逐像素比一下就能立刻发现。
        h = hash(a.tobytes())
        if h in hashes:
            print(f" ✗ {p.name:26s} 与 {hashes[h]} 完全相同（抓错页）")
            ok = False
        else:
            hashes[h] = p.name
        # 非空检查：全黑或单色的图没有信息量
        #
        # **std 不够。** 第 221 轮重生成截图时抓到一张 `10-audio-tracks.png`
        # 是整屏均匀的 rgb(17,17,17)（界面已清屏但尚未绘制），
        # std=7.5 > 5.0 —— 旧的 `std < 5` 判据直接放行。
        # 加两条：唯一颜色数太少 / 大面积单色（主色占比过高）也算空白。
        if a.std() < 5.0:
            print(f" ✗ {p.name:26s} 几乎是单色图（std={a.std():.1f}）")
            ok = False
            continue
        # 唯一颜色数：正常界面截图有几百种以上（抗锯齿/渐变）。
        # 整屏单色只有 1 种；即使有极少量噪声也远低于 32。
        flat = a.reshape(-1, 3)
        uniq = len(np.unique(flat, axis=0))
        if uniq < 32:
            print(f" ✗ {p.name:26s} 只有 {uniq} 种颜色（空白帧 / 未绘制）")
            ok = False
            continue
        # 主色占比：正常界面不会有一种颜色占 95% 以上。
        vals, counts = np.unique(flat, axis=0, return_counts=True)
        dom = float(counts.max()) / float(flat.shape[0])
        if dom > 0.95:
            print(f" ✗ {p.name:26s} 主色占 {dom * 100:.0f}%（几乎空白）")
            ok = False
            continue
        print(f" ✓ {p.name:26s} {im.size} std={a.std():.0f} "
              f"色数={uniq}")
        n_shots += 1
        del a, im

    # ── Valve 2026-11 新规：≥5 张 gameplay 截图 ──
    #
    # [发行前审核流程更新]
    #   > 至少 5 张必须归类为 gameplay。
    #
    # 对播放器而言 gameplay = 实际播放画面或播放中的操作界面。
    print("\n── Gameplay 截图（Valve 要求 ≥5）──")
    gameplay = [
        "06-video-playback.png",
        "09-playback-progress.png",
        "10-audio-tracks.png",
        "11-subtitle-settings.png",
        "12-playlist.png",
    ]
    missing = [n for n in gameplay if not (SHOTS / n).exists()]
    print(f"  {len(gameplay) - len(missing)} / {len(gameplay)} 张存在")
    if missing:
        ok = False
        print(f" ✗ 不足 5 张 gameplay 截图，缺：{', '.join(missing)}")

    # **两张 gameplay 截图不能长得一样。**
    #
    # 真实发生过：10-audio-tracks 与 12-playlist 都是「2 条目的暗色对话框」，
    # 逐像素平均差异只有 1.34 —— 内容不同但构图相同，作为两张独立截图
    # 说服力不足。把 12 换成剧集素材（3 集队列）后差异 17.88。
    #
    # 阈值 8：实测正常组合最低是 17.65，雷同对是 1.34，中间留足余量。
    import itertools as _it
    loaded = {}
    for n in gameplay:
        p2 = SHOTS / n
        if p2.exists():
            try:
                loaded[n] = np.asarray(
                    Image.open(p2).convert("L"), dtype=float)
            except Exception:
                pass
    dupes = []
    for a, b in _it.combinations(sorted(loaded), 2):
        if loaded[a].shape != loaded[b].shape:
            continue
        d = float(np.abs(loaded[a] - loaded[b]).mean())
        if d < 8.0:
            dupes.append(f"{a} vs {b} ({d:.1f})")
    if dupes:
        ok = False
        print(f" ✗ gameplay 截图雷同：{'; '.join(dupes)}")

    # ── Steam 库素材（steam/grid/）的尺寸 ───────────────────────
    #
    # 第 170 轮修了 `install_steam_grid.py` 的三处缺陷（有符号 appid 拼文件名、
    # 竖版/宽版写反、logo 丢 alpha）。修完后**按 AppID 命名的副本不再需要** ——
    # 目录里只保留 4 张通用图，AppID 由脚本在用户机器上现算
    #（它取决于安装路径，写死必然对不上）。
    #
    # 第 171 轮据此删掉 8 张旧 AppID 副本（`3663855200*` / `3963364876*`，
    # 那两个 ID 是旧路径 `/home/deck/muvik/muvik.sh` 派生出来的）。
    #
    # 判据：4 张通用图的尺寸符合 Steam 命名约定；**且**目录里不再出现
    # 按数字命名的旧副本（它们永远对不上真实 AppID）。
    print()
    print("── Steam 库素材（steam/grid/）──")
    grid_dir = ROOT / "steam" / "grid"
    if not grid_dir.is_dir():
        ok = False
        print(" ✗ 缺少 steam/grid/ 目录")
    else:
        from PIL import Image as _Im3
        generic = {"poster": (600, 900), "capsule": (920, 430),
                   "hero": (1920, 620), "logo": None}
        bad_grid = []
        for f in sorted(grid_dir.glob("*.png")):
            if f.stem.isdigit() or (f.stem[:1].isdigit()
                                    and not f.stem.startswith("_")):
                bad_grid.append(f"{f.name} 是按旧 AppID 命名的副本")
                continue
            want = generic.get(f.stem)
            if want is None and f.stem != "logo":
                bad_grid.append(f"{f.name} 不是约定的 4 种素材")
                continue
            im = _Im3.open(f)
            if want and im.size != want:
                bad_grid.append(f"{f.name} {im.size}≠{want}")
            elif f.stem == "logo" and im.mode != "RGBA":
                bad_grid.append(f"{f.name} 不是 RGBA（应为透明 logo）")
        missing = [k for k in generic if not (grid_dir / f"{k}.png").exists()]
        if missing:
            bad_grid.append(f"缺 {missing}")
        print(f" {'✓' if not bad_grid else '✗'} 库素材齐全且尺寸正确"
              f"  (4 张通用图)" if not bad_grid
              else f" ✗ 库素材有问题: {bad_grid[:3]}")
        if bad_grid:
            ok = False

    # ── 手柄配置模板（steam/gamepad_template.vdf）───────────────
    #
    # 实测（第 172 轮）：`STEAM-CONTROLLER.md` 写着模板「格式校验通过
    #（括号平衡、必需键齐全）」—— 但**仓库里根本没有这样的检查**。
    # 这是一个「声称有校验、其实没有」的声明。
    #
    # 另核对出：模板缺 controller_type / export_type / revision 等
    # Steam Input 用来匹配设备的字段（真实模板都有）。文档已如实改为「部分」。
    #
    # 判据：括号平衡 + 有 version / title / group / preset；
    # 并记录「缺设备匹配字段」这一已知差距（不算失败，但必须显式输出）。
    print()
    print("── 手柄配置模板（steam/gamepad_template.vdf）──")
    tmpl = ROOT / "steam" / "gamepad_template.vdf"
    if not tmpl.exists():
        ok = False
        print(" ✗ 缺少 steam/gamepad_template.vdf")
    else:
        tv = tmpl.read_text(encoding="utf-8", errors="ignore")
        depth = 0
        balanced = True
        for ch in tv:
            if ch == "{":
                depth += 1
            elif ch == "}":
                depth -= 1
                if depth < 0:
                    balanced = False
                    break
        balanced = balanced and depth == 0
        has_top = all(k in tv for k in
                      ('"controller_mappings"', '"version"', '"title"',
                       '"group"', '"preset"'))
        print(f" {'✓' if balanced else '✗'} 括号平衡  {'深度 %d' % depth}")
        print(f" {'✓' if has_top else '✗'} 顶层键齐全（controller_mappings/version/title/group/preset）")
        if not (balanced and has_top):
            ok = False
        missing_dev = [k for k in ("controller_type", "export_type", "revision")
                       if f'"{k}"' not in tv]
        if missing_dev:
            print(f" ⚠ 缺设备匹配字段：{missing_dev}")
            print("   （文档已标为「部分」；直接当官方配置上传可能不被接受，")
            print("    需在 Steam 里手工建一个再导出对照）")
        else:
            print(" ✓ 含设备匹配字段（controller_type / export_type / revision）")

    # ── 宣传片（Valve 发版必需项）──
    #
    # 官方原文（[Trailers]）："As part of the release process on Steam,
    # you will be required to upload a trailer for your product."
    # 规格：≤1920x1080、30/29.97 或 60/59.94 fps、码率 5000+ Kbps、
    # .mov/.wmv/.mp4、H.264 + AAC。
    print()
    print("── 宣传片（Valve 发版必需）──")
    trailer = ROOT / "docs/store-assets/trailer/yiufplayer-trailer.mp4"
    # **宣传片必须比截图新**：截图/界面更新后，演示片也应重录。
    #
    # 现在宣传片是真实 gameplay 录制（scripts/record_store_trailer.py），
    # 仍保留新鲜度要求，避免出现「界面改了/截图重拍了但片子还是旧界面」。
    if trailer.exists():
        newest_shot = max((f.stat().st_mtime for f in SHOTS.glob("*.png")),
                          default=0.0)
        if newest_shot > 0 and trailer.stat().st_mtime < newest_shot - 1.0:
            lag_h = (newest_shot - trailer.stat().st_mtime) / 3600.0
            ok = False
            print(f" ✗ 宣传片比截图旧 {lag_h:.1f} 小时 —— "
                  f"请重跑 scripts/record_store_trailer.py 重录真实操作")
        elif newest_shot > 0:
            print(f" ✓ 宣传片不旧于截图（旧 {max(0.0, (newest_shot - trailer.stat().st_mtime)) / 3600:.1f} 小时）")
    if not trailer.exists():
        ok = False
        print(" ✗ 缺少宣传片 docs/store-assets/trailer/yiufplayer-trailer.mp4")
    elif not shutil.which("ffprobe"):
        ok = False
        print(" ✗ 没有 ffprobe，无法校验宣传片规格")
    else:
        import json as _json
        import subprocess as _sp
        r = _sp.run(["ffprobe", "-v", "error", "-print_format", "json",
                     "-show_streams", "-show_format", str(trailer)],
                    stdin=_sp.DEVNULL, capture_output=True, text=True)
        try:
            info = _json.loads(r.stdout)
            v = next(s for s in info["streams"]
                     if s["codec_type"] == "video")
            a = next((s for s in info["streams"]
                      if s["codec_type"] == "audio"), None)
            vw, vh = int(v["width"]), int(v["height"])
            fps_s = v["r_frame_rate"].split("/")
            fps = float(fps_s[0]) / float(fps_s[1]) if len(fps_s) == 2 \
                else float(fps_s[0])
            kbps = int(info["format"]["bit_rate"]) / 1000.0
            dur = float(info["format"]["duration"])

            checks = [
                ("分辨率 ≤1920x1080", vw <= 1920 and vh <= 1080,
                 f"{vw}x{vh}"),
                ("16:9 宽高比", abs(vw / vh - 16 / 9) < 0.02,
                 f"{vw/vh:.3f}"),
                ("帧率 30 或 60", abs(fps - 30) < 0.1 or abs(fps - 60) < 0.1,
                 f"{fps:.2f} fps"),
                ("码率 5000+ Kbps", kbps >= 5000, f"{kbps:.0f} Kbps"),
                ("H.264 视频", v["codec_name"] == "h264", v["codec_name"]),
                ("含 AAC 音轨", a is not None and a["codec_name"] == "aac"
                 and int(a.get("channels", 0)) == 2
                 and int(a.get("sample_rate", 0)) == 48000,
                 (f"{a['codec_name']} {a.get('sample_rate')}Hz "
                  f"{a.get('channels')}ch") if a else "无音轨"),
                ("时长合理（15~90 秒）", 15 <= dur <= 90, f"{dur:.1f} 秒"),
            ]
            for label, good, detail in checks:
                print(f" {'✓' if good else '✗'} {label:22s} {detail}")
                if not good:
                    ok = False

            # **真实操作画面检查**（取代旧幻灯片时代的「转场无重影」）。
            #
            # 旧的 12 张截图推近片即使删掉也能被本项区分：
            # 真实运行录制里既有静态界面停留，也有播放画面/操作动画的
            # 连续变化与界面切换；按 2fps 抽帧到 160×90 灰度比较相邻帧，
            # 要求足够比例的帧确实在变化，且没有大面积黑场。
            if dur > 5:
                import numpy as _np2
                r2 = _sp.run(
                    ["ffmpeg", "-v", "error", "-i", str(trailer),
                     "-vf", "fps=2,scale=160:90", "-f", "rawvideo",
                     "-pix_fmt", "gray", "-"],
                    stdin=_sp.DEVNULL, capture_output=True)
                raw = r2.stdout
                n_frames = len(raw) // (160 * 90)
                if n_frames < 2:
                    good_t = False
                    motion_ratio = 0.0
                    max_diff = 0.0
                    dark_ratio = 1.0
                else:
                    fr = _np2.frombuffer(raw, _np2.uint8)[:n_frames * 160 * 90]
                    fr = fr.reshape(n_frames, 90, 160).astype(float)
                    diffs = _np2.abs(_np2.diff(fr, axis=0)).mean(axis=(1, 2))
                    motion_ratio = float((diffs > 0.2).mean())
                    max_diff = float(diffs.max())
                    dark_ratio = float((fr.mean(axis=(1, 2)) < 5.0).mean())
                    good_t = (motion_ratio >= 0.25 and max_diff >= 5.0
                              and dark_ratio <= 0.10)
                print(f" {'✓' if good_t else '✗'} {'真实操作画面（抽帧变化）':20s} "
                      f"变化帧比例={motion_ratio:.0%} 最大帧差={max_diff:.1f} "
                      f"黑场={dark_ratio:.0%}")
                if not good_t:
                    ok = False
        except Exception as exc:              # noqa: BLE001
            ok = False
            print(f" ✗ 宣传片信息解析失败：{exc}")

    print()
    if ok:
        print(f"商店素材检查通过（宣传图 {n_caps}/{len(CAPSULE_SPEC)}，"
              f"图标 2 个，截图 {n_shots} 张，gameplay ≥5，"
              f"真实操作宣传片 1 支）")
        return 0
    print("商店素材检查未通过")
    return 1


if __name__ == "__main__":
    sys.exit(main())
