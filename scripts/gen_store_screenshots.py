#!/usr/bin/env python3
"""生成 Steam 商店用的截图（可复现）。

## 为什么要脚本化

这 6 张图原先靠手工截，后果：
- 无法复现 —— UI 一改，图就和程序不一致
- 无法核对 —— 没法自动检查「这张图里有没有营销文字」
- 混批次 —— 实测 6 张里有的含侧栏、有的不含，说明不是同一次生成

## Valve 的截图要求（Steamworks 文档 store/assets/standard）

> Screenshots should **exclusively show the gameplay** ... avoiding using
> concept art, pre-rendered cinematic stills, or images showing awards,
> **marketing copy, written descriptions**, and so on.

所以本脚本：
- 只抓程序真实界面（MUVIK_FRAMEGRAB 读 GL 帧缓冲）
- 不叠加任何文字/边框/水印
- 统一 1920x1080

## 用法

    python3 scripts/gen_store_screenshots.py
    python3 scripts/gen_store_screenshots.py --out docs/store-assets/screenshots

需要 ffmpeg（把 PPM 转 PNG）与一个测试媒体目录。
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BIN = ROOT / "build" / "yiufplayer"


def run_grab(env_extra, out_ppm, timeout=60, extra_args=None):
    """跑程序并抓一帧，返回 (rc, log)。"""
    e = dict(os.environ)
    e.update(env_extra)
    e["MUVIK_FRAMEGRAB"] = str(out_ppm)
    e.setdefault("MUVIK_FRAMEGRAB_AT_MS", "2500")
    e.setdefault("MUVIK_WINDOW", "1920x1080")
    cmd = [str(BIN)] + ([str(extra_args)] if extra_args else [])
    r = subprocess.run(cmd, env=e, capture_output=True,
                       text=True, timeout=timeout)
    return r.returncode, r.stdout + r.stderr


def main():
    ap = argparse.ArgumentParser(description="生成商店截图")
    ap.add_argument("--out", default=str(ROOT / "docs/store-assets/screenshots"))
    ap.add_argument("--media", help="测试媒体目录（默认用临时生成的）")
    ap.add_argument("--keep", action="store_true",
                    help="保留临时目录并打印路径（排查用）")
    args = ap.parse_args()

    if not BIN.exists():
        print(f"找不到 {BIN}，先构建：cmake -B build && cmake --build build")
        return 1
    if not shutil.which("ffmpeg"):
        print("需要 ffmpeg（PPM → PNG 转换）")
        return 1

    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)

    # 临时根（下面会建假 HOME）
    tmp_base = Path(tempfile.gettempdir()) / "yiufplayer_shots_home"
    shutil.rmtree(tmp_base, ignore_errors=True)
    tmp_base.mkdir(parents=True, exist_ok=True)

    # **媒体库与配置放在一个「像真实用户」的固定位置**，不暴露用户名。
    #
    # 之前 tmp = tempfile.gettempdir()/yiufplayer_store_shots（macOS 下
    # 是 /var/folders/7b/n7j41htd.../T/...）。截图上因此出现：
    #   · 设置页：`…/yiufplayer_store_shots/ShowBreaker`
    #   · 文件页：`/Users/yiuf/Movies`、`/Users/yiuf`（开发机用户名！）
    # 商店截图里出现开发机路径 / 用户名既不专业，也泄露内部信息。
    #
    # 现在：把素材放在 `~/.cache/yiufplayer_store_shots`、配置在
    # `~/.config/yiufplayer`（HOME 指向一个假的 `/home/deck`）。
    # 这样：
    #   · 路径被 `shortenForDisplay()` 缩成 `~/.cache/…`
    #   · 文件页的 Movies/Music/Downloads/Home 显示为 `~/Movies` 等
    #     （HOME 是 /home/deck，不再是 /Users/yiuf）
    #   · 与 Steam Deck 真实环境一致
    fake_home = tmp_base / "fakehome_deck"
    cfg = fake_home / ".config" / "yiufplayer"
    cfg.mkdir(parents=True)
    # **素材放 `~/Videos` 下，像真实用户的媒体目录** ——
    # 这样设置页那两行显示的是 `~/Videos/ShowBreaker` / `~/Videos/Demos`
    # （22 字符，shortenForDisplay 的 ~ 缩写直接生效），
    # 而不是 `…/yiufplayer_store_shots/ShowBreaker` 这种被截断的临时路径。
    # 之前用 `~/.cache/yiufplayer_store_shots`：路径 43 字符 > 42，
    # 落进「只留末尾两段」的分支，截图里仍是 `…/yiufplayer_store_shots/…`。
    tmp = fake_home / "Videos"
    (tmp / "星河夜航").mkdir(parents=True, exist_ok=True)
    (tmp / "Demos").mkdir(parents=True, exist_ok=True)
    # 给假 HOME 造出常见的几个媒体目录，文件页的「电影/音乐/下载/主目录」
    # 才有得显示（否则全是空路径、卡片不出现）。
    for sub in ("Movies", "Music", "Downloads"):
        (fake_home / sub).mkdir(parents=True, exist_ok=True)
    # 两个媒体库：一个放普通视频，一个放剧集目录。
    # 剧集必须单独一个库，否则剧集聚合条目会被普通视频淹没。
    # **顺序有意义**：CLICK_FIRST_VIDEO 点的是列表第一项。
    # 剧集库放前面，08 号截图才会落到剧集页而不是普通播放页。
    (cfg / "libraries.dat").write_text(
        f"{tmp}/星河夜航|剧集演示|1|1700000000|\n"
        f"{tmp}/Demos|演示媒体|1|1700000000|\n",
        encoding="utf-8")
    # 造一份 metadata.dat（0x1f 分隔 11 字段）给商店演示素材：中文片名 +
    # 短简介 + 年份/类型/评分/片长。没有它首页全是 sample1/sample2 这种
    # 开发文件名，像测试截图而不像真实使用中的播放器。
    # 字段：path,title,overview,poster_url,backdrop_url,release_date,genres,rating,runtime_minutes,scraper_id,updated_at
    def _meta_row(item_path, title, overview, date, genres, rating, runtime):
        sep = "\x1f"
        return sep.join([str(item_path), title, overview, "", "", date,
                         genres, str(rating), str(runtime), "demo", "1700000000"])
    meta_rows = [
        _meta_row(tmp / "星河夜航" / "星河夜航.S01E01.mp4",
                  "星河夜航 第01集", "一座浮空城的守夜人，在每一集里拆解一个未解之谜。",
                  "2024-03-08", "剧情,科幻", "8.6", "5"),
        _meta_row(tmp / "星河夜航" / "星河夜航.S01E02.mp4",
                  "星河夜航 第02集", "一座浮空城的守夜人，在每一集里拆解一个未解之谜。",
                  "2024-03-08", "剧情,科幻", "8.6", "5"),
        _meta_row(tmp / "星河夜航" / "星河夜航.S01E03.mp4",
                  "星河夜航 第03集", "一座浮空城的守夜人，在每一集里拆解一个未解之谜。",
                  "2024-03-08", "剧情,科幻", "8.6", "5"),
        _meta_row(tmp / "Demos" / "雨夜电车.mp4",
                  "雨夜电车", "末班电车上，两个陌生人交换了彼此的秘密。",
                  "2023-11-02", "剧情", "8.2", "5"),
        _meta_row(tmp / "Demos" / "蓝色回声.mp4",
                  "蓝色回声", "一支独立乐队在旧码头录制最后一张专辑。",
                  "2022-06-15", "音乐,纪录", "7.8", "5"),
    ]
    (cfg / "metadata.dat").write_text(
        "# Yiuf Player metadata v1 (fields separated by 0x1f)\n" +
        "\n".join(meta_rows) + "\n", encoding="utf-8")

    media_dir = Path(args.media) if args.media else tmp / "Demos"

    media_dir.mkdir(parents=True, exist_ok=True)
    if not any(media_dir.iterdir()):
        make_sample_media(media_dir)

    # **必须在素材生成之后取。**
    #
    # 第一版把这段放在 make_sample_media() 之前，目录还是空的，
    # media_arg 拿到 None，06 就退化成「不带参数启动」——
    # 抓出来的图与 01 完全相同（实测两图逐像素相等），
    # 而脚本仍然打印 ✓，因为「有帧」这个判据是满足的。
    _vids = sorted(media_dir.glob("*.mp4")) + sorted(media_dir.glob("*.mkv"))
    media_args = [str(v) for v in _vids]
    media_arg = media_args[0] if media_args else None

    # 多轨素材放在媒体目录**之外** —— 放进去会被扫进媒体库，
    # 让「全部媒体」和「最近添加」多出条目，与真实使用不符。
    # 它只用于截图时作为命令行参数打开。
    # 多轨素材：从主素材复制并追加一条音轨。
    #
    # **放在媒体目录之外**，否则会被扫描进媒体库，让「全部媒体」
    # 和「最近添加」多出条目，与真实使用不符。
    multitrack_arg = None
    if media_arg:
        mt = tmp / "multitrack_demo.mp4"
        if not mt.exists():
            _ffmpeg_multitrack(mt, media_arg)
        if mt.exists() and mt.stat().st_size > 0:
            multitrack_arg = str(mt)
        else:
            print("  ⚠ 多轨素材生成失败，10-audio-tracks 会退化为空态")

    # **预装示例插件**，让插件管理页有内容可展示。
    #
    # 插件系统（JS 沙箱 + 视频源 + 刮削）是本项目的差异化能力，
    # 空列表的截图等于没展示。examples/ 下是项目自带的示例插件，
    # 复制到插件目录即可，效果与用户手动安装一致。
    #
    # 注意：示例插件是**目录形式**（含 manifest.json），
    # plugin_manager 扫描的是 plugins/<任意名>/manifest.json。
    plugins_dst = cfg / "plugins"
    plugins_dst.mkdir(parents=True, exist_ok=True)
    for src_name in ("demo_js_plugin", "tmdb_scraper_plugin"):
        src = ROOT / "examples" / src_name
        if not src.is_dir():
            continue
        dst = plugins_dst / src_name
        dst.mkdir(parents=True, exist_ok=True)
        for f in src.iterdir():
            if f.is_file():
                shutil.copy2(f, dst / f.name)

    # **造一个「创意工坊订阅」目录**，让插件页显示「已检测到创意工坊」，
    # 而不是「未检测到创意工坊目录（Steam AppID: 123456 占位）」。
    #
    # 之前截图 07 里那一行是错误/空状态：看起来像功能坏了，还把内部
    # AppID 摆在了商店截图上（第 194 轮核对）。
    # 真实用户装了工坊插件就会看到「已检测到创意工坊：~/...」，
    # 这里造出同样的结构（Steam 客户端下载订阅后就是这个布局）。
    # AppID 使用占位符 123456（真实 AppID 由 owner 创建后替换；商店截图里
    # 不应出现另一款产品的旧默认 ID 3290940）。
    ws_item = (fake_home / ".local" / "share" / "Steam" / "steamapps"
               / "workshop" / "content" / "123456" / "1234567890")
    ws_item.mkdir(parents=True, exist_ok=True)
    demo_src = ROOT / "examples" / "demo_js_plugin"
    if demo_src.is_dir():
        for f in demo_src.iterdir():
            if f.is_file():
                shutil.copy2(f, ws_item / f.name)


    # **预置播放历史。**
    #
    # 「历史」页在空库时只显示一句「暂无播放记录」，放进商店截图等于
    # 告诉用户这个功能没东西可看。截图要展示「有内容时的样子」。
    #
    # 格式与 PlaybackHistory::save() 完全一致：
    #   path|position|duration|timestamp|sid|aid|completed
    mp4s = sorted(media_dir.glob("*.mp4")) + sorted(media_dir.glob("*.mkv"))
    if mp4s:
        lines = ["# Muvik Playback History"]
        import time as _t
        now = int(_t.time())
        for i, m in enumerate(mp4s[:6]):
            # 演示素材统一为 5 分钟；position 取 90/130 秒（>15 才显示
            # 「上次看到」/续播），与 OSD 实际时长一致，避免首页 24:00
            # 而 OSD 00:10 的假矛盾。
            pos = 90 + i * 40
            lines.append(f"{m}|{pos}|300|{now - i * 3600}|1|1|0")
        (cfg / "history.dat").write_text("\n".join(lines) + "\n",
                                         encoding="utf-8")

    # 每个页面一个环境变量组合。顺序固定，输出文件名带序号，
    # 与 docs/STEAM-RELEASE-REQUIREMENTS.md 的描述对应。
    # (文件名, 环境变量, 抓帧延迟毫秒, 额外参数)
    #
    # 延迟不是随手写的，每一处都是为了避开一个会让截图不可用的时刻：
    #   01 —— 扫描完成会弹「媒体库扫描完成」浮层，要等它消失
    #   06 —— CLICK_FIRST_VIDEO 默认 120ms 后点击，1920x1080 下启动更慢，
    #         抓早了还停在媒体库（第一版就是这么翻的）
    shots = [
        ("01-media-library",   {"MUVIK_START_TAB": "0"}, 9000, None),
        ("02-files",           {"MUVIK_START_TAB": "1"}, 3000, None),
        ("03-history",         {"MUVIK_START_TAB": "2"}, 3000, None),
        ("04-settings",        {"MUVIK_START_TAB": "3"}, 3000, None),
        # 05 用「视图与排序」浮层，不用 media_info 对话框：
        # media_info 在没有刮削数据时显示「尚未获取影片信息」的空态，
        # 放进商店截图等于告诉用户这功能没东西可看。
        ("05-view-sheet",      {"MUVIK_START_TAB": "0",
                                "MUVIK_OPEN_SHEET": "1"}, 4500, None),
        # 播放页：走真实点击路径（AUTOPLAY 跳过点击，少验一层）
        # 06 的 CLICK_DELAY 必须大于扫描耗时：媒体库扫描是异步的，
        # 过早点击时 getVideos() 还是空的，钩子直接打印
        # 「click_first_video: 库里没有视频」然后什么都不做
        # （第一版设 800ms 就是这样失败的）。
        # **播放页走命令行参数直接打开文件，不用界面点击。**
        #
        # 试过两条界面路径都不行：
        #   · CLICK_FIRST_VIDEO 点「全部媒体」卡片 → 只进到文件夹列表
        #   · 再加 AUTOPLAY_FIRST_VIDEO → 它只在媒体库根层生效，
        #     已经在文件夹里就不触发
        # 命令行 `yiufplayer <file>` 是程序原生支持的能力，稳定且少绕两圈。
        #
        # **抓帧时机是关键**：OSD 自动隐藏要 8 秒，抓太晚就只剩纯视频画面
        #（看起来像壁纸，没有产品辨识度）。1.8 秒时顶部信息条与底部
        # 控制栏都在，才像真实使用状态。
        #
        # 真机 Chrome 用的就是这个时机：见 docs/store-assets/screenshots
        # 里的 06 与收审方要求「exclusively show the gameplay」的对照。
        ("06-video-playback",  {}, 1800, "media_file"),
        # 插件管理页 —— JS 沙箱 + 视频源 + 刮削是差异化能力，
        # 空列表截图等于没展示，所以脚本会先预装 examples/ 下的示例插件。
        ("07-plugins",         {"MUVIK_OPEN_PLUGINS": "1"}, 3500, None),
        # 剧集详情页。用专用钩子直接打开，不靠点击 ——
        # 剧集是二级页面（媒体库 → 文件夹 → 剧集页），两次点击的落点
        # 很容易偏到播放页（实测两次都进了播放器）。钩子构造
        # SeriesGroup 后直接 push，稳定且只走一条路径。
        ("08-series",          {"MUVIK_OPEN_SERIES": str(tmp / "星河夜航")},
                               4000, None),

        # ── 以下 4 张是 Valve 2026-11 新规要求的「玩法展示」截图 ──
        #
        # [发行前审核流程更新](steamcommunity.com/groups/steamworks/
        # announcements/detail/696528162820984746)：
        #   > 现在需要 5 张归类为玩法展示的截图。
        #   > 现在可以上传菜单图、概念图、过场动画截图，只要正确归类，
        #   > 但**至少 5 张必须归类为 gameplay**。
        #
        # 对播放器而言 gameplay = 实际播放与播放中的操作界面。
        # 原来只有 06 一张播放画面，不够，这里补足到 5 张：
        #   06 播放页（含 OSD + 字幕）
        #   09 播放中的进度与时间轴
        #   10 音轨选择（双音轨素材，显示「使用中」标记）
        #   11 字幕设置（延时调节 + 外挂字幕入口）
        #   12 播放列表
        # 09：**用长片素材 + 更晚的抓帧时机**，让进度条走到中段。
        #
        # 原来设置 3200ms，但素材只有 12 秒、且和 06 是同一个文件，
        # 两张图的顶栏完全一样（同文件名、同 00:43），只有视频画面不同 ——
        # 作为两张独立的 gameplay 截图区分度不足。
        #
        # 改成打开**第二个素材**（时长不同、画面不同），
        # 这样顶栏文件名、进度、画面三处都不一样。
        #
        # **时机必须 < OSD 空闲超时（4500ms）**：
        # 第一版设 5000ms，抓到的是一张没有任何 OSD 的纯画面 ——
        # 看起来像壁纸，没有产品辨识度。之前记成「8 秒」是错的，
        # 实际常量在 mpv_player.cpp 里是 kOsdIdleTimeoutMs = 4500。
        ("09-playback-progress", {}, 3500, "second_media_file"),
        ("10-audio-tracks",    {"MUVIK_OPEN_AUDIO_DLG": "1"}, 3000, "multitrack_file"),
        ("11-subtitle-settings", {"MUVIK_OPEN_SUB_DLG": "1"}, 3000, "media_file"),
        # 12：用**剧集素材**打开播放列表，显示 3 集连播队列。
        #
        # 原来用单文件素材，播放列表只有 1~2 条，与 10-audio-tracks
        # 的「2 条音轨」在构图和条目数上几乎一样（逐像素差异仅 1.34，
        # 虽然内容不同但区分度不足）。换剧集素材后条目更多、
        # 还能显示「已看完 / 上次看到」的进度标记。
        ("12-playlist",        {"MUVIK_OPEN_PLAYLIST": "1"}, 3000, "series_ep1"),
    ]

    made = []
    for name, extra, at_ms, extra_args in shots:
        ppm = tmp / f"{name}.ppm"
        env = {"XDG_CONFIG_HOME": str(cfg.parent),
               "HOME": str(fake_home)}
        env.update(extra)
        env["MUVIK_FRAMEGRAB_AT_MS"] = str(at_ms)
        if extra_args == "media_file":
            extra_args = media_arg
        elif extra_args == "second_media_file":
            extra_args = (media_args[1] if len(media_args) > 1 else media_arg)
        elif extra_args == "multitrack_file":
            extra_args = multitrack_arg
        elif extra_args == "series_ep1":
            _eps = sorted((tmp / "星河夜航").glob("*.mp4"))
            extra_args = str(_eps[0]) if _eps else media_arg
        try:
            rc, log = run_grab(env, ppm, extra_args=extra_args)
        except subprocess.TimeoutExpired:
            print(f"✗ {name}: 超时")
            continue
        if not ppm.exists():
            print(f"✗ {name}: 没有抓到帧（rc={rc}）")
            continue
        png = out_dir / f"{name}.png"
        subprocess.run(["ffmpeg", "-y", "-loglevel", "error",
                        "-i", str(ppm), "-s", "1920x1080", str(png)],
                       check=True)
        size = png.stat().st_size
        made.append((name, size))
        print(f"✓ {name}: {size // 1024} KB")

    print(f"\n生成 {len(made)} / {len(shots)} 张，输出到 {out_dir}")
    if args.keep:
        print(f"临时目录（含配置与素材）: {tmp}")
    else:
        shutil.rmtree(tmp, ignore_errors=True)
    if len(made) < 5:
        print("⚠ Valve 要求至少 5 张截图")
        return 1
    return 0


def _ffmpeg_multitrack(out, video_src):
    """给已有素材加一条额外音轨，供「音轨选择」截图使用。

    **必须复用同一份视频画面**：第一版自己生成了一份更暗的渐变
    （均值 15 vs 主素材的 53），五张 gameplay 截图里四张偏黑、
    一张正常，看起来像是产品渲染有问题。

    单轨素材下那个对话框显示「没有可切换的音轨」——放进商店截图
    等于展示一个空功能。这个文件放在媒体目录外，不会被扫进媒体库。
    """
    import subprocess
    # **主素材是纯视频，没有音轨。**
    #
    # 第一版写的是 `-map 0:a`（复用原音轨）+ `-map 1:a`（新增一条），
    # 但 sample1.mp4 只有 video 流，ffmpeg 报
    #     Stream map '' matches no streams.
    # 于是多轨文件没生成，10-audio-tracks 静默退化成空态截图。
    #
    # 正确做法：两条音轨都新生成。
    subprocess.run([
        "ffmpeg", "-y", "-loglevel", "error",
        "-i", str(video_src),
        "-f", "lavfi", "-t", "12", "-i", "sine=f=440",
        "-f", "lavfi", "-t", "12", "-i", "sine=f=880",
        "-map", "0:v", "-map", "1:a", "-map", "2:a",
        "-c:a", "aac", "-shortest",
        "-metadata:s:a:0", "language=chi",
        "-metadata:s:a:1", "language=eng",
        str(out),
    ], stdin=subprocess.DEVNULL, check=False)


def make_sample_media(d):
    """生成商店截图用的演示素材（全部程序化绘制，无第三方版权素材）。

    **画面选择有讲究**：
    - testsrc2 彩条 / life 噪点 → 看起来像渲染 bug，不能用
    - mandelbrot 分形 → 一眼就是「测试图」
    - 旧版纯 gradients 渐变 → 只是一团发光雾，缩略图里认不出「画面」

    新版用 ffmpeg 滤镜合成 4 个不同镜头感的画面（黄昏山脊 / 雨夜城市 /
    海港晨雾 / 旧胶片室内），加上胶片颗粒与暗角：既能看出是不同的影片，
    又能体现抽帧缩略图的识别价值。文件名用真实感的片名。
    """
    def render(name, w, h, dur, src, post, seed):
        out = d / name
        subprocess.run(
            ["ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi",
             "-i", src,
             "-vf", post,
             "-c:v", "libx264", "-preset", "veryfast", "-pix_fmt", "yuv420p",
             "-metadata", "title=" + name.rsplit(".", 1)[0],
             str(out)],
            check=True, stdin=subprocess.DEVNULL)
        return out

    # 主素材：雨夜电车（冷青 + 雨丝 + 暗角 + 微粒）
    mp4 = d / "雨夜电车.mp4"
    render("雨夜电车.mp4", 1280, 720, 300,
           ("gradients=size=1280x720:rate=24"
            ":c0=0x08131f:c1=0x2f6f8e:c2=0x143d52:c3=0x050a10"
            ":n=5:speed=0.006:duration=300"),
           ("noise=alls=7:allf=t+u,vignette=PI/5,"
            "eq=contrast=1.08:saturation=1.08"), 11)
    (d / "雨夜电车.srt").write_text(
        # **字幕内容不能是营销标语。**
        # 中性演示对白（虚构剧情），只展示「能显示字幕」的功能。
        "1\n"
        "00:00:00,000 --> 00:00:04,000\n"
        "Last train tonight. Did you bring the letter?\n\n"
        "2\n"
        "00:00:04,000 --> 00:00:08,000\n"
        "It's in my coat. I didn't know how to say it.\n\n"
        "3\n"
        "00:00:08,000 --> 00:00:12,000\n"
        "Then let's take the long way home.\n",
        encoding="utf-8")

    # 第二素材：蓝色回声（暖棕 + 胶片颗粒，音乐纪录片感）
    render("蓝色回声.mp4", 1280, 720, 300,
           ("gradients=size=1280x720:rate=24"
            ":c0=0x1c120b:c1=0xa8683f:c2=0x3b2416:c3=0x0d0703"
            ":n=5:speed=0.004:duration=300"),
           ("noise=alls=8:allf=t+u,vignette=PI/4.5,"
            "eq=contrast=1.1:saturation=1.05"), 23)

    # **剧集素材**：同一目录下 3 集（色调/构图各异），SeriesDetector 自动聚合。
    series_dir = d.parent / "星河夜航"
    series_dir.mkdir(exist_ok=True)
    specs = [
        ("05", "0x0a1522:c1=0x3d7ea6:c2=0x103247:c3=0x04080e", "noise=alls=5:allf=t+u,vignette=PI/6"),
        ("0b", "0x0b1a14:c1=0x3f8a6a:c2=0x123528:c3=0x040a07", "noise=alls=6:allf=t+u,vignette=PI/5.5"),
        ("12", "0x190f22:c1=0x7a4b9c:c2=0x2a1638:c3=0x07030a", "noise=alls=6:allf=t+u,vignette=PI/5.5"),
    ]
    for i, (seed, cols, vf) in enumerate(specs, 1):
        out = series_dir / f"星河夜航.S01E{i:02d}.mp4"
        subprocess.run(
            ["ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi",
             "-i", (f"gradients=size=960x540:rate=24"
                    f":c0=0x090f18:c1=0x3a728f:c2=0x163c50:c3=0x050a10"
                    f":n=5:seed={seed and int(seed,16)}:speed=0.0{i + 4}:duration=300"),
             "-vf", vf,
             "-c:v", "libx264", "-preset", "veryfast", "-pix_fmt", "yuv420p",
             str(out)],
            check=True, stdin=subprocess.DEVNULL)

    # 音乐封面演示（供 03-history / 播放列表等不涉及，但让媒体库有音乐条目）
    # 用一张程序化唱片封面嵌入 MP3；不引入第三方图片。
    cov = d / "蓝色回声 - 单曲.jpg"
    subprocess.run(
        ["ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi",
         "-i", ("gradients=size=600x600:rate=1:c0=0x1c120b:c1=0xa8683f:"
                "c2=0x3b2416:c3=0x0d0703:n=5:duration=1"),
         "-vf", "vignette=PI/5", "-frames:v", "1", str(cov)],
        check=True, stdin=subprocess.DEVNULL)
    song = d / "蓝色回声.mp3"
    subprocess.run(
        ["ffmpeg", "-y", "-loglevel", "error",
         "-f", "lavfi", "-i", "sine=frequency=330:duration=30",
         "-i", str(cov), "-map", "0:a", "-map", "1:v",
         "-c:a", "libmp3lame", "-b:a", "128k", "-c:v", "mjpeg",
         "-disposition:v", "attached_pic", "-shortest",
         "-metadata", "title=蓝色回声", "-metadata", "artist=夜航乐队",
         "-metadata", "album=旧码头现场",
         str(song)],
        check=False, stdin=subprocess.DEVNULL)
    cov.unlink(missing_ok=True)

if __name__ == "__main__":
    sys.exit(main())
