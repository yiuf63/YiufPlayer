#!/usr/bin/env python3
"""检查商店素材是否符合 Valve 规范。

## 为什么需要它

这些图长期靠手工核对，出过两次问题：
- 小宣传图只有 logo 没有产品名（Valve 明确要求含产品名）
- 播放页截图实际抓的是媒体库（两图逐像素相同，但脚本仍打印 ✓）

人工核对每次都要开图看，而且看不出「两张图一模一样」这种问题。
这里用可量化的判据兜住。

## 判据来源

- 尺寸：Steamworks「Store Graphical Assets」文档
- 截图：必须 exclusively show the gameplay，不得有营销文字/奖项
"""
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CAPS = ROOT / "docs/store-assets/capsules"
SHOTS = ROOT / "docs/store-assets/screenshots"

# Valve 规定的宣传图尺寸
CAPSULE_SPEC = {
    "header-capsule.png":   (460, 215),
    "small-capsule.png":    (231, 87),
    "main-capsule.png":     (616, 353),
    "vertical-capsule.png": (374, 448),
    "library-capsule.png":  (600, 900),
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
              "vertical-capsule.png", "library-capsule.png"}

# 反过来：**不得含文字**的图。
# 判据与 NEEDS_NAME 相反 —— 亮像素横向跨度必须很小（只有图形，无文字行）。
NO_TEXT = {"library-hero.png"}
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
    import subprocess
    cands = ["/tmp/venv_np2/bin/python", "/tmp/venv_np/bin/python"]
    for c in cands:
        if os.path.exists(c):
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
    ui_dirs = [ROOT / "src" / "activity", ROOT / "src" / "view",
               ROOT / "src" / "ui"]
    newest_ui = 0.0
    for d in ui_dirs:
        if not d.exists():
            continue
        for f in d.rglob("*.cpp"):
            newest_ui = max(newest_ui, f.stat().st_mtime)
    shots = sorted(SHOTS.glob("*.png"))
    if shots and newest_ui > 0:
        oldest_shot = min(f.stat().st_mtime for f in shots)
        lag_days = (newest_ui - oldest_shot) / 86400.0
        if lag_days > 0.5:
            ok = False
            print(f" ✗ 截图比 UI 源码旧 {lag_days:.0f} 天 —— "
                  f"商店页展示的是过期界面，请重新生成")
        else:
            print(f" ✓ 截图不旧于 UI 源码（旧 {lag_days * 24:.0f} 小时）")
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
        if a.std() < 5.0:
            print(f" ✗ {p.name:26s} 几乎是单色图（std={a.std():.1f}）")
            ok = False
        else:
            print(f" ✓ {p.name:26s} {im.size} std={a.std():.0f}")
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

    # ── Steam 库素材（steam/grid/）的命名与尺寸 ─────────────────
    #
    # 实测（第 170 轮）发现两个缺陷，都来自「Steam 的 grid 命名规则」：
    #
    #   1. `install_steam_grid.py` 把尺寸映射写反了：
    #      `<id>.png` 应是宽版 920x430、`<id>p.png` 应是竖版 600x900，
    #      它却把 600x900 给了 `""`、把 64x64 给了 `p`。
    #   2. 脚本从 shortcuts.vdf 读到的 appid 是**有符号** int32
    #      （-1236099175），拼出的文件名带负号，Steam 认不出来。
    #
    # 判据：steam/grid/ 里的素材尺寸必须符合命名约定。
    print()
    print("── Steam 库素材（steam/grid/）──")
    grid_dir = ROOT / "steam" / "grid"
    if not grid_dir.is_dir():
        ok = False
        print(" ✗ 缺少 steam/grid/ 目录")
    else:
        from PIL import Image as _Im3
        # 命名约定：后缀 → (宽, 高)
        expect = {
            "":        (920, 430),     # 宽版（最近/大屏）
            "p":       (600, 900),     # 竖版（库网格封面）
            "_hero":   (1920, 620),
            "_logo":   (None, None),   # 只查存在 + 透明
        }
        bad_grid = []
        n_grid = 0
        for f in sorted(grid_dir.glob("*.png")):
            stem_g = f.stem
            # 剥掉 AppID 前缀（全数字）
            body = stem_g
            import re as _re3
            body = _re3.sub(r"^\d+", "", body)
            if body not in expect:
                # 通用素材（poster/capsule/hero/logo）也按同样规则
                generic = {"poster": (600, 900), "capsule": (920, 430),
                           "hero": (1920, 620), "logo": None}
                if stem_g in generic:
                    want = generic[stem_g]
                    im = _Im3.open(f)
                    if want and im.size != want:
                        bad_grid.append(f"{f.name} {im.size}≠{want}")
                    n_grid += 1
                continue
            want_g = expect[body]
            im = _Im3.open(f)
            if want_g[0] and im.size != want_g:
                bad_grid.append(f"{f.name} {im.size}≠{want_g}")
            n_grid += 1
        print(f" {'✓' if not bad_grid else '✗'} 库素材尺寸符合命名约定"
              f"  ({n_grid} 张)" + (f" 异常: {bad_grid[:3]}" if bad_grid else ""))
        if bad_grid:
            ok = False

    # ── 宣传片（Valve 发版必需项）──
    #
    # 官方原文（[Trailers]）："As part of the release process on Steam,
    # you will be required to upload a trailer for your product."
    # 规格：≤1920x1080、30/29.97 或 60/59.94 fps、码率 5000+ Kbps、
    # .mov/.wmv/.mp4、H.264 + AAC。
    print()
    print("── 宣传片（Valve 发版必需）──")
    trailer = ROOT / "docs/store-assets/trailer/yiufplayer-trailer.mp4"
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
                ("含 AAC 音轨", a is not None and a["codec_name"] == "aac",
                 a["codec_name"] if a else "无音轨"),
                ("时长合理（15~90 秒）", 15 <= dur <= 90, f"{dur:.1f} 秒"),
            ]
            for label, good, detail in checks:
                print(f" {'✓' if good else '✗'} {label:22s} {detail}")
                if not good:
                    ok = False

            # **转场中点必须是黑的（fadeblack），不能重影。**
            #
            # 实测（第 158 轮）：用 `xfade=transition=fade`（交叉溶解）时，
            # 两张文字密集的界面在中间帧同时以 ~50% 叠加 —— 第 8 秒
            # 抓帧能看到「历史页」与「设置页」叠在一起，字全糊了。
            # 改成 `fadeblack` 后中间帧是纯黑。
            #
            # 判据：11 个转场中点抽帧，亮像素应为 0（允许少量残影）。
            if "✓" and dur > 5:
                import tempfile as _tf
                with _tf.TemporaryDirectory() as _td:
                    worst = 0
                    for k in range(1, 12):
                        mid = k * (3.0 - 0.4) + 0.2
                        if mid >= dur:
                            continue
                        fr = Path(_td) / f"mid{k}.png"
                        _sp.run(["ffmpeg", "-y", "-loglevel", "error",
                                 "-ss", f"{mid:.2f}", "-i", str(trailer),
                                 "-frames:v", "1", str(fr)],
                                stdin=_sp.DEVNULL)
                        if fr.exists():
                            import numpy as _np2
                            from PIL import Image as _Im2
                            _a = _np2.asarray(
                                _Im2.open(fr).convert("L"), dtype=float)
                            worst = max(worst, int((_a > 100).sum()))
                    good_t = worst == 0
                    print(f" {'✓' if good_t else '✗'} {'转场无重影（fadeblack）':22s} "
                          f"最亮中点帧亮像素 {worst}")
                    if not good_t:
                        ok = False
        except Exception as exc:              # noqa: BLE001
            ok = False
            print(f" ✗ 宣传片信息解析失败：{exc}")

    print()
    if ok:
        print(f"商店素材检查通过（宣传图 {n_caps}/{len(CAPSULE_SPEC)}，"
              f"截图 {n_shots} 张，gameplay ≥5，宣传片 1 支）")
        return 0
    print("商店素材检查未通过")
    return 1


if __name__ == "__main__":
    sys.exit(main())
