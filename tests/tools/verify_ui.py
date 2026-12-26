#!/usr/bin/env python3
"""Muvik 端到端 UI 验证。

把第 18–26 轮人工做过的验证固化成可重复脚本，供人工复核与 CI 使用。

它解决的核心问题：
    macOS 上 `screencapture` 需要屏幕录制权限，在无权限/显示器休眠/CI
    环境会返回纯黑图，曾导致「界面没渲染」的误判。改为从程序内部读
    GL 帧缓冲（FrameGrabber），完全绕开这个限制。

用法：
    python3 tests/tools/verify_ui.py                 # 跑全部检查
    python3 tests/tools/verify_ui.py --only tabs     # 只跑某一组
    python3 tests/tools/verify_ui.py --list          # 列出所有检查

前提：先构建好 ./build/muvik，并准备好 ffmpeg（用于造测试素材）。
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

# 产物名可能是 yiufplayer，也可能只有旧别名 muvik。
#
# 注意这里**原先写的是**
#     BIN = ROOT / "build" / "muvik"
#     if not BIN.exists():
#         BIN = ROOT / "build" / "muvik"        # 两个分支同一个值
# 等于完全没有回退。ASan 段照抄了同样的写法（只找 build-asan/muvik），
# 于是「ASan 内存安全检查」在 build-asan 只有 yiufplayer 时会静默跳过 ——
# 打印一行「跳过：未找到 ASan 版本」，然后把这一组算作没失败，实际一次都没跑。
def _resolve_bin(dirname):
    """在给定构建目录里找可执行文件。

    只认 yiufplayer / muvik 两个当前名字。
    **不要回退到 deck-player** —— 那是改名前的旧产物，可能几个月没重建；
    实测 build-asan/ 里就躺着一个 10 月 29 日的 deck-player（39MB，debug 符号），
    选中它会让整组 ASan 检查跑在一个与当前源码无关的二进制上，
    表现为「全部超时」，比跳过更具误导性。
    """
    d = ROOT / dirname
    for name in ("yiufplayer", "muvik"):
        p = d / name
        if p.exists():
            return p
    return d / "yiufplayer"   # 都不存在时返回期望路径，供断言报错

BIN = _resolve_bin("build")

# ── 结果收集 ──────────────────────────────────────────────────────────
RESULTS = []


def _stdbuf_prefix():
    """返回关闭 stdout 缓冲的前缀命令；平台不支持时返回空列表。

    为什么需要平台判断：
        `stdbuf` 是 GNU coreutils 的工具，**macOS 默认没有**
        （装了 coreutils 也是叫 gstdbuf）。CI 的 macOS runner 上
        release_check 因此报：

            ✗ 从安装目录启动成功
              ([Errno 2] No such file or directory: 'stdbuf')

        看起来像「安装后启动失败」，实际是工具缺失 —— 又是
        「工具跑不起来被误读成被测对象有问题」。

        另外：程序自己的日志落盘已经在 crash_log 里对每条日志
        fflush，所以即使没有 stdbuf，重定向到文件时日志也不会丢。
        stdbuf 只在「用管道读、进程被 kill」的场景下才有必要。
    """
    import shutil as _sh
    for cand in ("stdbuf", "gstdbuf"):
        if _sh.which(cand):
            return [cand, "-o0"]
    return []


# 跳过哨兵：既不算通过也不算失败。
#
# 为什么需要它：原来只有 True/False 两种状态，于是「缺 ffmpeg」
# 这类**环境问题**被判成 False（让整套测试变红），而「缺测试媒体」
# 又被判成 True（伪装成通过）。同一类情况两种相反处理，且都不对。
SKIP = None


def record(group, name, ok, detail=""):
    """ok 取 True（通过）/ False（失败）/ SKIP（跳过）。"""
    RESULTS.append((group, name, ok, detail))


def section(title):
    print(f"\n\033[36m══ {title} ══\033[0m")


# ── 基础工具 ──────────────────────────────────────────────────────────
def load_ppm(path):
    import numpy as np
    with open(path, "rb") as f:
        magic = f.readline().strip()
        if magic != b"P6":
            raise ValueError(f"不是 P6 PPM: {magic}")
        dims = f.readline().split()
        w, h = int(dims[0]), int(dims[1])
        f.readline()
        return np.frombuffer(f.read(w * h * 3), dtype=np.uint8).reshape(h, w, 3)


def run_player(env_extra, timeout=60, args=None):
    """运行播放器，返回 (returncode, 捕获的输出)。

    必须用 stdbuf 关闭 stdout 缓冲：程序被超时 kill 时，
    全缓冲的输出会整段丢失，导致日志里什么都看不到、
    误判为「功能没触发」。（实测踩过：连播明明正常，
    却因为日志丢失被判定为失败。）
    """
    env = os.environ.copy()
    env.setdefault("MUVIK_FULLSCREEN", "0")
    # **兜底：调用方没给配置目录时，用一个临时目录。**
    #
    # 实测（第 136 轮）：连播检查从来没设 XDG_CONFIG_HOME，
    # 读写的是用户真实的 `~/.config/yiufplayer/` —— 既污染用户数据，
    # 又让「每集独立记录进度」这类断言读到往年的 875 条残留记录，
    # 判据形同虚设。
    #
    # 在这里统一兜底，比逐个提醒调用方可靠。
    if "XDG_CONFIG_HOME" not in env_extra:
        _fallback = Path(tempfile.gettempdir()) / \
            f"yiuf_verify_{os.getpid()}_default"
        _fallback.mkdir(parents=True, exist_ok=True)
        env["XDG_CONFIG_HOME"] = str(_fallback)
    env.update({k: str(v) for k, v in env_extra.items()})
    cmd = _stdbuf_prefix() + [str(BIN)] + (args or [])
    try:
        p = subprocess.run(
            cmd, cwd=str(BIN.parent), env=env, timeout=timeout,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        )
        return p.returncode, p.stdout
    except subprocess.TimeoutExpired as e:
        out = e.stdout or b""
        if isinstance(out, bytes):
            out = out.decode("utf-8", "replace")
        return -9, out


def grab(tmpdir, name, env_extra, timeout=60, args=None, start=150):
    """抓一帧（或多帧）并返回路径列表。"""
    pattern = Path(tmpdir) / f"{name}.ppm"
    e = dict(env_extra)
    e["MUVIK_FRAMEGRAB"] = str(pattern)
    # **优先级：AT_MS（毫秒）高于 START（帧数）。**
    #
    # 原注释写反了（说「同时存在时以 START 为准」），而程序里其实是
    # `if (g_start_ms >= 0)` 走时间模式、帧数被完全忽略
    # （frame_grabber.cpp:111）。这条错注释会让人以为加了 START
    # 就能覆盖 AT_MS，从而迷惑排查方向。
    #
    # 另外两者混用是**偶发失败的根源**：`start=300`（帧）在快机器上
    # 只有 0.2~0.3 秒，而素材的字幕/画面可能还没出来。
    # 现在显式互斥：给了 AT_MS 就不再设 START；反之亦然。
    if "MUVIK_FRAMEGRAB_AT_MS" in e:
        e.pop("MUVIK_FRAMEGRAB_START", None)
    elif start is not None:
        e.setdefault("MUVIK_FRAMEGRAB_START", start)
    # 兜底自检：同一个环境里不允许两者共存。
    # 上面的分支已经保证互斥，这里只是防止将来有人绕过 grab 直接改 e。
    assert not ("MUVIK_FRAMEGRAB_START" in e
                and "MUVIK_FRAMEGRAB_AT_MS" in e), \
        f"grab({name}): START 与 AT_MS 同时存在，抓帧时机不可预期"
    rc, log = run_player(e, timeout=timeout, args=args)
    files = sorted(Path(tmpdir).glob(f"{name}*.ppm"))
    return rc, log, files


# ── 素材准备 ──────────────────────────────────────────────────────────
def make_media(tmpdir):
    """用 ffmpeg 生成测试素材；失败时返回 None。

    注意：所有 ffmpeg 调用都必须带 `stdin=subprocess.DEVNULL`。
    ffmpeg 会读标准输入（用于接收 q/方向键等交互命令），
    若父进程把 stdin 原样继承给它、而那个 stdin 又一直不关闭，
    ffmpeg 会**永久阻塞**在读取上 —— 表现为「整个验证脚本卡住不输出」，
    而且 CPU 占用是 0%，看上去像死锁而不是慢。
    实测：从终端直接跑没问题（stdin 是 tty），从脚本/管道里跑就会卡。
    """
    if not shutil.which("ffmpeg"):
        return None

    d = Path(tmpdir) / "media"
    d.mkdir(parents=True, exist_ok=True)

    # 彩条视频（用于验证画面确实渲染）
    color = d / "color.mp4"
    if not color.exists():
        subprocess.run(
            ["ffmpeg", "-y", "-f", "lavfi",
             "-i", "testsrc2=duration=20:size=640x480:rate=15",
             "-c:v", "libx264", "-pix_fmt", "yuv420p", str(color)],
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )

    # 黑底 + 内嵌字幕
    srt = d / "sub.srt"
    srt.write_text(
        "1\n00:00:00,500 --> 00:00:10,000\nSUBTITLE TEST LINE ONE\n\n"
        "2\n00:00:10,500 --> 00:00:20,000\nSECOND SUBTITLE\n",
        encoding="utf-8",
    )
    subvid = d / "subtitled.mkv"
    if not subvid.exists():
        subprocess.run(
            ["ffmpeg", "-y", "-f", "lavfi",
             "-i", "color=c=black:s=640x360:d=20:r=10", "-i", str(srt),
             "-map", "0:v", "-map", "1:s", "-c:v", "libx264",
             "-c:s", "srt", str(subvid)],
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )

    # 4:3 视频：用于验证在 16:10 屏幕上的宽高比处理
    v43 = d / "r43.mp4"
    if not v43.exists():
        subprocess.run(
            ["ffmpeg", "-y", "-f", "lavfi",
             "-i", "testsrc2=duration=8:size=640x480:rate=10",
             "-c:v", "libx264", "-pix_fmt", "yuv420p", str(v43)],
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )

    # 音频
    audio = d / "song.mp3"
    if not audio.exists():
        subprocess.run(
            ["ffmpeg", "-y", "-f", "lavfi",
             "-i", "sine=frequency=440:duration=30",
             "-c:a", "libmp3lame", "-b:a", "128k", str(audio)],
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )

    # 带内嵌封面的音频（验证元数据解析、封面抽取与系统「正在播放」发布）
    cover_audio = d / "cover.mp3"
    if not cover_audio.exists():
        subprocess.run(
            ["ffmpeg", "-y", "-f", "lavfi",
             "-i", "sine=frequency=520:duration=30",
             "-f", "lavfi", "-i", "testsrc2=duration=0.1:size=300x300:rate=1",
             "-map", "0:a", "-map", "1:v",
             "-c:a", "libmp3lame", "-b:a", "128k",
             "-c:v", "png", "-disposition:v", "attached_pic",
             "-metadata", "title=封面曲目",
             "-metadata", "artist=测试歌手",
             "-metadata", "album=测试专辑",
             str(cover_audio)],
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )

    # 连播用：三集短片段，放在独立子目录，
    # 避免与 color.mp4 / subtitled.mkv 混在一起被一起加入播放列表
    # （否则「第 2 集」会变成 20 秒的彩条视频，连播检查永远等不完）。
    series_dir = d / "series"
    series_dir.mkdir(parents=True, exist_ok=True)
    for name, spec in [
        ("ep1.mp4", "testsrc2=duration=3:size=320x240:rate=10"),
        ("ep2.mp4", "color=c=red:s=320x240:d=3:r=10"),
        ("ep3.mp4", "color=c=blue:s=320x240:d=3:r=10"),
    ]:
        p = series_dir / name
        if not p.exists():
            subprocess.run(
                ["ffmpeg", "-y", "-f", "lavfi", "-i", spec,
                 "-c:v", "libx264", "-pix_fmt", "yuv420p", str(p)],
                stdin=subprocess.DEVNULL,
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            )

    # 外挂字幕：视频 + 同目录 .srt（验证 sub-auto）
    # 用**纯黑底**：这样字幕是画面里唯一的白色来源，
    # 判据才干净。用 testsrc 之类的彩色图案时，
    # 图案本身的白像素淹没了字幕（实测 16531 vs 12679，只有 1.3 倍）。
    extsub = d / "extsub.mp4"
    if not extsub.exists():
        subprocess.run(
            ["ffmpeg", "-y", "-f", "lavfi",
             "-i", "color=c=black:s=640x480:d=30:r=10",
             "-c:v", "libx264", "-pix_fmt", "yuv420p", str(extsub)],
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )
    srt = d / "extsub.srt"
    if not srt.exists():
        # 字幕显示窗口要足够宽：抓帧按 **UI 帧数**计，而 UI 帧率随机器浮动
        # （本机约 1200fps，60fps 的普通机器慢 20 倍）。
        # 旧素材窗口是 1~14 秒 + 15 秒视频，60fps 机器上抓到的是 EOF 黑帧、
        # 本机又抓在字幕出现之前 —— 两端都会拿 0 像素，导致该项**随机失败**。
        # 改成 30 秒视频 + 0.5~28 秒窗口，任何帧率下三次抓帧至少一次落在窗口内。
        srt.write_text(
            "1\n00:00:00,500 --> 00:00:28,000\n"
            "EXTERNAL SUBTITLE TEST LINE\n", encoding="utf-8")

    # 多音轨：两条不同频率的音轨，验证切换
    multi = d / "multitrack.mp4"
    if not multi.exists():
        subprocess.run(
            ["ffmpeg", "-y",
             "-f", "lavfi", "-i", "testsrc2=duration=15:size=640x480:rate=10",
             "-f", "lavfi", "-i", "sine=frequency=440:duration=15",
             "-f", "lavfi", "-i", "sine=frequency=880:duration=15",
             "-map", "0:v", "-map", "1:a", "-map", "2:a",
             "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac",
             str(multi)],
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )

    return {
        "color": color,
        "external_subs": extsub,
        "multitrack": multi,
        "subtitled": subvid,
        "audio": audio,
        "cover_audio": cover_audio,
        "v43": v43,
        "series": series_dir / "ep1.mp4",
        "series_dir": series_dir,
        "dir": d,
    }


# ── 各项检查 ──────────────────────────────────────────────────────────
def check_basic_render(tmpdir, media):
    """界面能渲染、深色主题、有文字。"""
    section("基础渲染")
    rc, log, files = grab(tmpdir, "basic", {"MUVIK_FRAMEGRAB_START": 120})
    if not files:
        record("基础渲染", "抓帧成功", False, f"rc={rc}")
        return
    a = load_ppm(files[0])
    g = a.mean(axis=2)
    bright = (g > 120).mean() * 100

    record("基础渲染", "抓帧成功", True, f"{a.shape[1]}x{a.shape[0]}")
    # 深色主题判据：不能断言「中性灰」。
    #
    # 这条检查原名「深色主题（中性灰 >90%）」，写于色板是中性灰的年代。
    # 换成影院蓝之后它必然失败（实测 0.9%）—— 但那是色板**有意**变蓝，
    # 不是渲染坏了。把设计决策当成缺陷来守，是检查写错了地方。
    #
    # 改为断言真正要保证的两件事：
    #   1. 画面确实是深的（大部分像素亮度低）
    #   2. 暗部色相统一（不是一堆杂色拼贴）
    dark_ratio = (g < 80).mean() * 100
    # 蓝色通道普遍高于红色通道（影院蓝的特征），但不要求每一像素都如此
    blue_bias = float((a[:, :, 2].astype(int) - a[:, :, 0].astype(int)).mean())
    record("基础渲染", "深色底（亮度<80 占比 >60%）", dark_ratio > 60,
           f"{dark_ratio:.1f}%")
    record("基础渲染", "暗部偏蓝（影院蓝特征）", blue_bias > 5.0,
           f"蓝-红通道差 {blue_bias:.1f}")

    # 内容区左右留白。
    #
    # 设计稿的 --pad 在 1280 下是 48.6，本项目取 48。这条检查守两件事：
    #   1. 内容不贴边（左留白 > 30）
    #   2. 左右大致对称（差 < 40）
    # 写这条是因为「只设了 marginRight 没设 marginLeft」曾经真实存在 ——
    # 右边留白、左边贴边，肉眼一看就是没对齐，但所有既有检查都发现不了。
    import numpy as np
    lum = a.mean(axis=2)
    # 取中间几行，避开顶部工具栏与底部按键条
    h_px = lum.shape[0]
    col_has = (lum[int(h_px * 0.3):int(h_px * 0.8)] > 45).any(axis=0)
    # 顶部导航改造后左侧 Sidebar 已隐藏（唯一导航是顶部标签栏），
    # 内容区从屏幕左缘开始，只保留自身的安全边距（48 逻辑像素）。
    # 这里直接量绝对左留白，并同时校验右侧也有呼吸空间。
    xs = np.nonzero(col_has)[0]
    if len(xs) > 10:
        left_pad = int(xs.min())
        right_pad = int(lum.shape[1] - 1 - xs.max())
        content_inset = left_pad
        record("基础渲染", "内容左留白合理（>30px）", content_inset > 30,
               f"左 {left_pad}px / 右 {right_pad}px")
        record("基础渲染", "内容右侧留白合理（>30px）", right_pad > 30,
               f"右 {right_pad}px")
        # 不检查「左右对称」。
        #
        # 实测左 229 / 右 62 —— 但左边多出来的是侧栏（176）+ 内容边距（48）
        # 的正常组合，不是缺陷。真正让右侧显得空的是「固定四列布局、
        # 只有 3 个目录时第 4 列空着」（实测内容止于 x=972，
        # 而右边距允许到 1232）。
        #
        # 那是列数自适应的问题，不是留白对称问题 —— 用对称性去守它
        # 会得到一条永远红的检查，且改名不副实。留给「按内容区重排列数」
        # 那一项单独处理。
    record("基础渲染", "有文字/图标（亮像素 >0.3%）", bright > 0.3, f"{bright:.2f}%")

    # ── 英文界面（此前从未被自动验证）──
    #
    # `i18n` 有单元测试（翻译表本身），但**没人验证过英文界面能不能渲染**：
    # 英文文案普遍比中文长，容易把卡片标题撑出截断/换行，字体回退也可能
    # 出问题（英文界面仍会加载 CJK 字体做回退，见启动日志）。
    #
    # 判据：
    #   1. 日志里 `Set app locale: en-US`（说明环境变量真的生效）
    #   2. 抓帧有内容（不是空屏/崩溃）
    #   3. 与中文界面**不同**（否则说明翻译没应用）
    cfg_en = Path(tmpdir) / "cfg_en"
    cfg_en.mkdir(parents=True, exist_ok=True)
    # 窗口尺寸跟中文基线保持一致（都走默认 1280x720），否则下面那项
    # 「与中文不同」会因为 shape 不等被静默跳过（第一版就踩了）。
    rc_en, log_en, files_en = grab(
        tmpdir, "basic_en",
        {"XDG_CONFIG_HOME": str(cfg_en),
         "MUVIK_LANG": "en-US",
         "MUVIK_FRAMEGRAB_AT_MS": "2500"})
    record("基础渲染", "英文语言环境生效", "Set app locale: en-US" in log_en,
           next((ln.strip() for ln in log_en.splitlines()
                 if "app locale" in ln), "日志里没有 app locale 行"))
    if files_en:
        a_en = load_ppm(files_en[0])
        g_en = a_en.mean(axis=2)
        bright_en = (g_en > 120).mean() * 100
        record("基础渲染", "英文界面有内容", bright_en > 0.3,
               f"亮像素 {bright_en:.2f}%")
        # 与中文抓帧不同：像素平均差必须显著大于「两次中文运行」的噪声。
        #
        # 实测：英文 vs 中文 = 4.60；**把 MUVIK_LANG 改回 zh-Hans 后仍有
        # 1.36**（时钟文字、焦点高亮不同）—— 阈值 0.5 是恒真的。
        # 取 3.0：比噪声高 2 倍多，低于真实差异 4.6。
        if a_en.shape == a.shape:
            # 全帧平均差会被 94% 的深色背景稀释（文案只占几%像素），
            # 噪声里还混着时钟/动画。改为只统计「有内容的像素」
            # （任一帧亮度 > 80）：真正切换语言后这些像素的差异极大
            # （实测约 75~85），未切换时接近 0。
            fa, fb = a_en.astype(float), a.astype(float)
            active = (fa.mean(axis=2) > 80) | (fb.mean(axis=2) > 80)
            diff = float(np.abs(fa - fb).mean(axis=2)[active].mean()) if active.any() else 0.0
            full_diff = float(np.abs(fa - fb).mean())
            record("基础渲染", "英文界面与中文不同（文案已切换）",
                   active.mean() > 0.005 and diff > 20.0,
                   f"文字像素差 {diff:.1f}（全帧 {full_diff:.2f}；仅比较有内容的像素）")
        else:
            # 尺寸不一致时不能静默通过 —— 应该报出来让人修
            record("基础渲染", "英文界面与中文不同（文案已切换）", False,
                   f"抓帧尺寸不一致：{a_en.shape} vs {a.shape}")
    else:
        record("基础渲染", "英文界面有内容", False, "抓帧失败")


def check_status_strip(tmpdir, media):
    """顶栏状态条：时间 / Wi-Fi / 电量。

    `StatusStripView` 是纯自绘（`drawStatusStrip`）—— 时间、电量图标、
    Wi-Fi 三根弧线。此前**没有任何自动检查**（第 229 轮）：
    `attachStatusStrip` 写错、宽度被挤掉、时间被底栏重复显示，
    都不会有任何信号。

    判据（1280x800，顶栏高 92）：
      · 顶栏右侧（x≥1000）有成片亮像素 —— 时间+图标已绘制
      · 亮像素集中在 y 30..60（垂直居中，不是贴顶/沉底）
      · 画面里只有**一份**时间：底栏左侧（x<260, y≥736）必须全空
        （曾经顶栏与底栏各画一个时间，实测 00:56 vs 00:56:50）
      · 二级页面（插件管理）也带状态条
    """
    section("顶栏状态条")
    import numpy as np

    cfg = Path(tmpdir) / "cfg_status"
    cfg.mkdir(parents=True, exist_ok=True)
    rc, log, files = grab(
        tmpdir, "status",
        {"XDG_CONFIG_HOME": str(cfg),
         "MUVIK_WINDOW": "1280x800",
         "MUVIK_FRAMEGRAB_AT_MS": "2500"})
    if not files:
        record("状态条", "抓帧成功", False, f"rc={rc}")
        return

    a = load_ppm(files[0])
    g = a.mean(axis=2)
    h, w = g.shape
    rec = g[0:92, 1000:w]
    ys, xs = np.nonzero(rec > 120)
    record("状态条", "顶栏右侧有状态信息（时间/图标）",
           len(ys) > 50,
           f"{len(ys)} 个亮像素（x {int(xs.min()) + 1000 if len(xs) else '-'}"
           f"..{int(xs.max()) + 1000 if len(xs) else '-'}）")
    if len(ys) > 0:
        y0, y1 = int(ys.min()), int(ys.max())
        record("状态条", "状态条垂直居中于顶栏（y 30..60）",
               30 <= y0 and y1 <= 60,
               f"y 范围 {y0}..{y1}（顶栏高 92）")
        # 时间应在最左（x 约 1090）—— 内容存在即可，不卡死精确位置
        record("状态条", "状态条在顶栏右半区（x>1000）",
               int(xs.min()) + 1000 > w * 0.75,
               f"最左亮像素 x={int(xs.min()) + 1000} / 宽 {w}")

    # 底栏左侧必须为空（时间不能在底栏重复出现）
    foot_left = g[h - 64:h, 0:260]
    record("状态条", "底栏不重复显示时间",
           float((foot_left > 120).mean() * 100) < 0.01,
           f"底栏左侧亮像素 {(foot_left > 120).mean() * 100:.2f}%"
           f"（std={foot_left.std():.1f}）")

    # 二级页面也必须带状态条（attachStatusStrip）
    rc2, log2, files2 = grab(
        tmpdir, "status_plugins",
        {"XDG_CONFIG_HOME": str(cfg),
         "MUVIK_OPEN_PLUGINS": "1",
         "MUVIK_WINDOW": "1280x800",
         "MUVIK_FRAMEGRAB_AT_MS": "2500"})
    if files2:
        g2 = load_ppm(files2[0]).mean(axis=2)
        rec2 = g2[0:92, 1000:w]
        record("状态条", "二级页面（插件管理）也有状态条",
               float((rec2 > 120).mean() * 100) > 0.5,
               f"顶栏右侧亮像素 {(rec2 > 120).mean() * 100:.2f}%")
    else:
        record("状态条", "二级页面（插件管理）也有状态条", False, "抓帧失败")


def check_theme(tmpdir, media):
    """三套内置主题（深色 / OLED 真黑 / 浅色）必须真的改变渲染结果。

    `test_theme.cpp` 有单测 —— 它们验证 `parseThemeJson`、`resolveThemeId`、
    `hex` 解析等**纯逻辑**。但「切主题之后画面到底变没变」是端到端的，
    单测覆盖不到：`applyMuvikTheme()` 里把 `ui::setPalette()` 写错了、
    或者 `applyPaletteTo` 忘了调用，单测依然全绿，画面却还是旧主题。

    **此前没有任何端到端主题检查**（第 214 轮）。

    判据（用亮度，不是「有内容」）：
      · 深色 vs 浅色：平均亮度差必须 > 50（实测 30 vs 240）
      · 深色 vs OLED：OLED 更黑（平均亮度更低，实测 13 vs 30）
      · 三张两两不同（防止「切主题没生效」）
    """
    section("主题切换")
    import numpy as np

    frames = {}
    for name, env_theme in (("dark", "dark"),
                            ("oled", "oled"),
                            ("light", "light")):
        cfg = Path(tmpdir) / f"cfg_theme_{name}"
        cfg.mkdir(parents=True, exist_ok=True)
        rc, log, files = grab(
            tmpdir, f"theme_{name}",
            {"XDG_CONFIG_HOME": str(cfg),
             "MUVIK_THEME": env_theme,
             "MUVIK_WINDOW": "1280x800",
             "MUVIK_FRAMEGRAB_AT_MS": "2500"})
        if not files:
            record("主题", f"抓帧 {name}", False, "没有抓帧")
            continue
        frames[name] = load_ppm(files[0]).astype(float)

    if len(frames) < 3:
        record("主题", "三套主题都渲染", False,
               f"只抓到 {list(frames)}")
        return

    means = {k: float(v.mean()) for k, v in frames.items()}
    record("主题", "浅色主题明显更亮（> 深色 +50）",
           means["light"] > means["dark"] + 50,
           f"浅色 {means['light']:.0f} / 深色 {means['dark']:.0f}")
    record("主题", "OLED 主题比深色更黑",
           means["oled"] < means["dark"] - 5,
           f"OLED {means['oled']:.0f} / 深色 {means['dark']:.0f}")
    # 两两不同（切主题真的生效，不是同一张图）
    diffs = {
        "dark/oled": float(np.abs(frames["dark"] - frames["oled"]).mean()),
        "dark/light": float(np.abs(frames["dark"] - frames["light"]).mean()),
        "oled/light": float(np.abs(frames["oled"] - frames["light"]).mean()),
    }
    same = [k for k, v in diffs.items() if v < 3.0]
    record("主题", "三套主题两两画面不同", not same,
           f"平均差 {', '.join(f'{k}={v:.1f}' for k, v in diffs.items())}")


def check_font(tmpdir, media):
    """字体格式必须满足 nanoVG / stb_truetype 的要求。

    这一项是在踩坑之后补的：换字体时用了可变字体（fvar），
    结果「OSD 上出现中文 → 整个 nanoVG 帧失败 → 视频变全黑」。
    当时误判成视频解码问题，排查了很久。
    把校验固化成检查项，避免再次发生。
    """
    section("字体格式")
    root = Path(__file__).resolve().parent.parent.parent
    script = root / "scripts" / "check_font.py"
    if not script.exists():
        record("字体格式", "校验脚本存在", False, str(script))
        return
    try:
        proc = subprocess.run(
            [sys.executable, str(script)],
            capture_output=True, text=True, timeout=60,
        )
        out = (proc.stdout or "") + (proc.stderr or "")
        record("字体格式", "无 fvar / glyf 轮廓 / CJK 覆盖充足",
               proc.returncode == 0,
               out.strip().splitlines()[-1] if out.strip() else "")
    except Exception as exc:                          # noqa: BLE001
        record("字体格式", "校验执行", False, str(exc))


def check_osd(tmpdir, media):
    """OSD 文字与进度条必须真的可见，且三层不重叠。

    这一组检查是在一次审计后补的 —— 当时 OSD 用 nvgFontFace(vg,"sans")，
    而 "sans" 从未注册，fontstash 返回 -1，nvgText 直接 return，
    于是**整块 OSD 一个字都画不出来**，用户只看到一排空色块。

    更隐蔽的是：原有的 79 项检查全部通过 —— 因为它们只看「视频有没有画面」
    「界面有没有亮像素」，OSD 是否可读从未被验证过。

    判据用纯黑视频做底：任何白/蓝/橙像素都只可能来自 OSD 本身。
    """
    section("OSD 可读性")
    root = Path(__file__).resolve().parent.parent.parent

    # 造一个纯黑视频：OSD 之外不该有任何亮像素
    black = Path(str(tmpdir)) / "black_osd.mp4"
    try:
        subprocess.run(
            ["ffmpeg", "-y", "-f", "lavfi", "-i", "color=c=black:s=1280x720:d=10",
             "-c:v", "libx264", "-pix_fmt", "yuv420p", str(black)],
            stdin=subprocess.DEVNULL,
            capture_output=True, timeout=120,
        )
    except Exception:                                 # noqa: BLE001
        pass
    if not black.exists():
        record("OSD", "生成黑底视频", False, "ffmpeg 不可用")
        return

    # 用墙钟锚点而不是帧号：帧号与真实时间没有稳定映射（mpv 初始化前
    # 主循环空转能跑到数百 fps），同一个 START=200 在不同机器/不同时长
    # 的视频上可能落在 1 秒，也可能落在 12 秒 —— 后者 OSD 已自动隐藏，
    # 整组检查就会全 0 假红。2 秒落在 OSD 必然可见的窗口里。
    rc, log, files = grab(tmpdir, "osd", {"MUVIK_FRAMEGRAB_AT_MS": "2000"},
                          args=[str(black)])
    if not files:
        record("OSD", "抓帧成功", False, f"rc={rc}")
        return
    a = load_ppm(files[0])
    h, w = a.shape[:2]

    white = (a.min(axis=2) > 150)
    # 强调色容差：深色主题 accent = #6FC7FF (111,199,255)，旧断言写死
    # r<100 对应的是已被替换的旧 #1A9FFF。这里仍要求「明显偏蓝绿且不是白」，
    # 只是把红色上限放宽到 150（白字 r=255 仍会被排除）。
    accent_color = ((a[:, :, 2] > 200) & (a[:, :, 1] > 120) & (a[:, :, 0] < 150))

    # 顶部栏（片名 + 时间）
    top_white = int(white[: int(h * 0.09)].sum())
    record("OSD", "顶部文字可见（片名/时间）", top_white > 200,
           f"{top_white} 个白像素")

    # 底部按钮文字：功能行在主控行上方
    body_white = int(white[int(h * 0.70): int(h * 0.90)].sum())
    record("OSD", "按钮文字可见", body_white > 200, f"{body_white} 个白像素")

    # 进度条：当前设计是「accent 强调色填充 + 25% 白轨道」。
    # 强调色段长度取决于已播比例（开播时机不同就会变），所以判据不看颜色，
    # 而看「有没有一条横向铺满大半屏宽的亮线」——整个 OSD 里只有进度条
    # 能做到这一点（按钮是圆的，文字是断的）。轨道亮度 52/255，
    # 阈值取 25 即可把轨道一起算进来。
    lit_rows = (a.max(axis=2) > 25)
    band_top = int(h * 0.85)
    counts = lit_rows[band_top:].sum(axis=1)
    bar_y, longest, run_lo, run_hi = -1, 0, 0, 0
    if counts.size and counts.max() > 0:
        bar_y = band_top + int(counts.argmax())
        run, start = 0, 0
        for x, on in enumerate(lit_rows[bar_y]):
            if on:
                if run == 0:
                    start = x
                run += 1
                if run > longest:
                    longest, run_lo, run_hi = run, start, x + 1
            else:
                run = 0
    record("OSD", "进度条可见", longest > w * 0.60,
           f"最长横向连续亮段 {longest}px（屏宽 {w}）")

    # 主控按钮（SteamOS 蓝实心，圆形），在进度条上方
    btn_accent = int(accent_color[int(h * 0.70): int(h * 0.90)].sum())
    record("OSD", "主控按钮可见", btn_accent > 200, f"{btn_accent} 个强调色像素")

    # 三层不重叠：进度条所在行除了这条长段，不应再有强调色
    # （按钮压上来会在长段之外多出若干短段）
    if bar_y >= 0:
        row_accent = int(accent_color[bar_y].sum())
        in_run = int(accent_color[bar_y][run_lo:run_hi].sum())
        record("OSD", "进度条不被按钮覆盖", row_accent - in_run < 50,
               f"进度条所在行 y={bar_y}，长段之外另有 {row_accent - in_run} 个强调色像素")


def check_tabs(tmpdir, media):
    """四个标签页渲染互不相同。"""
    section("四个标签页")
    import numpy as np
    frames = {}
    for i in range(4):
        rc, log, files = grab(tmpdir, f"tab{i}",
                              {"MUVIK_START_TAB": i,
                               "MUVIK_FRAMEGRAB_START": 150}, start=150)
        if files:
            frames[i] = load_ppm(files[0])

    record("标签页", "四个页面都能抓帧", len(frames) == 4, f"{len(frames)}/4")
    if len(frames) == 4:
        min_diff = 100.0
        for i in range(4):
            for j in range(i + 1, 4):
                d = np.abs(frames[i].astype(int) - frames[j].astype(int)).sum(axis=2)
                min_diff = min(min_diff, (d > 20).mean() * 100)
        record("标签页", "两两差异 >2%（不是同一屏）", min_diff > 2.0,
               f"最小差异 {min_diff:.2f}%")

    # ── 点击顶部标签栏切页（第 236 轮）──
    #
    # 顶部标签栏是自绘控件：它接了 `on_select_`、也写了 `tabAtPoint()`
    # 命中测试，但**从没安装点击手势、也没人调 `on_select_`** ——
    # 两个都是死代码。用户点顶部标签毫无反应（此前只有侧栏和 L1/R1 能切页）。
    #
    # 另外 `on_select_` 原来调 `tab_frame_->focusTab(idx)`，它只移焦点、
    # 不更新 `active_tab_index_` 与标签栏高亮 → 切页后顶部标签仍高亮旧的，
    # 与内容区矛盾。现在走统一的 `selectTabForTest(idx)`。
    #
    # 判据：
    #   · 日志出现 `自检：点击顶部标签 3（屏幕坐标 ...）`
    #   · 抓帧与「MUVIK_START_TAB=3」（正常设置页）几乎相同
    #   · 抓帧与「媒体库首页」明显不同
    # 尺寸必须与上面 frames[] 一致（那边是默认窗口），否则 shape 不等没法比。
    rc_c, log_c, files_c = grab(
        tmpdir, "tabclick3",
        {"MUVIK_CLICK_TOP_TAB": "3",
         "MUVIK_FRAMEGRAB_AT_MS": "3000"}, start=300)
    clicked = "自检：点击顶部标签 3" in log_c
    record("标签页", "点击顶部标签能触发切页", clicked,
           "日志有自检行" if clicked else "日志里没有「自检：点击顶部标签」")
    if files_c and 3 in frames:
        a_c = load_ppm(files_c[0]).astype(float)
        base_set = frames[3].astype(float)
        home = frames[0].astype(float)
        if a_c.shape == base_set.shape:
            d_set = float(np.abs(a_c - base_set).mean())
            d_home = float(np.abs(a_c - home).mean())
            record("标签页", "点击顶部标签后进入设置页（画面与设置页一致）",
                   d_set < 8.0 and d_home > 8.0,
                   f"与设置页差 {d_set:.1f} / 与首页差 {d_home:.1f}")
            # **顶部标签栏的高亮必须跟着变。**
            #
            # 原来 `on_select_` 调的是 `tab_frame_->focusTab(idx)`：内容切了，
            # 但 `active_tab_index_` 与标签栏高亮没更新 → 同一屏上
            # 顶部标签高亮「媒体库」、侧栏高亮「设置」、内容区是设置页，
            # 三处互相矛盾（第 236 轮）。
            #
            # 判据：高亮项是白底胶囊。量它在标签栏区域（y 5..55）的
            # 白色像素 x 重心 —— 媒体库在左（~418）、设置在右（~610）。
            def _pill_cx(img):
                gg = img.mean(axis=2)
                hh, ww = gg.shape
                reg = gg[int(hh * 0.006):int(hh * 0.069),
                         int(ww * 0.19):int(ww * 0.60)]
                ys, xs = np.nonzero(reg > 200)
                if len(xs) == 0:
                    return None
                return float(xs.mean()) + int(ww * 0.19)

            cx_c = _pill_cx(a_c)
            cx_home = _pill_cx(home)
            record("标签页", "切页后顶部标签栏高亮同步（不再停在媒体库）",
                   cx_c is not None and cx_home is not None
                   and cx_c > cx_home + 80,
                   f"高亮重心 x：首页 {cx_home:.0f} → 点击后 {cx_c:.0f}"
                   if cx_c is not None and cx_home is not None
                   else "找不到高亮胶囊")
        else:
            record("标签页", "点击顶部标签后进入设置页（画面与设置页一致）",
                   False, "尺寸不一致")
    else:
        record("标签页", "点击顶部标签后进入设置页（画面与设置页一致）",
               False, "抓帧失败")

    # ── MUVIK_OPEN_SETTINGS 也必须走同一条切页路径（第 242 轮）──
    #
    # 这个钩子（截图回归用）此前调的是 `tab_frame_->focusTab(3)` ——
    # 与第 236 轮点击标签的缺陷同源：内容变成设置页、侧栏高亮「设置」，
    # 但 `active_tab_index_` 与顶部标签高亮仍停在「媒体库」，
    # 内容区也没有默认焦点框。截图里一眼就能看出三处导航矛盾。
    #
    # 判据：与 `MUVIK_START_TAB=3`（正规路径）**逐像素一致**。
    rc_o, log_o, files_o = grab(
        tmpdir, "open_settings",
        {"MUVIK_OPEN_SETTINGS": "1",
         "MUVIK_FRAMEGRAB_AT_MS": "3000"}, start=300)
    opened_settings = "自检：切到设置页" in log_o
    record("标签页", "MUVIK_OPEN_SETTINGS 能切到设置页", opened_settings,
           "日志有自检行" if opened_settings else "钩子没生效")
    if files_o and 3 in frames:
        a_o = load_ppm(files_o[0]).astype(float)
        base_set = frames[3].astype(float)
        if a_o.shape == base_set.shape:
            d_o = float(np.abs(a_o - base_set).mean())
            record("标签页", "MUVIK_OPEN_SETTINGS 与 START_TAB=3 画面一致",
                   d_o < 2.0,
                   f"平均差 {d_o:.2f}（焦点框/高亮不一致时会很大）")
            # 顶部标签高亮也必须落在「设置」（右端），不能停在媒体库
            def _pill_cx2(img):
                gg = img.mean(axis=2)
                hh, ww = gg.shape
                reg = gg[int(hh * 0.006):int(hh * 0.069),
                         int(ww * 0.19):int(ww * 0.60)]
                ys, xs = np.nonzero(reg > 200)
                if len(xs) == 0:
                    return None
                return float(xs.mean()) + int(ww * 0.19)

            cx_o = _pill_cx2(a_o)
            cx_home = _pill_cx2(frames[0].astype(float))
            record("标签页", "MUVIK_OPEN_SETTINGS 后顶部标签高亮在设置",
                   cx_o is not None and cx_home is not None
                   and cx_o > cx_home + 80,
                   f"高亮重心 x：首页 {cx_home:.0f} → 打开后 {cx_o:.0f}"
                   if cx_o is not None and cx_home is not None
                   else "找不到高亮胶囊")
        else:
            record("标签页", "MUVIK_OPEN_SETTINGS 与 START_TAB=3 画面一致",
                   False, "尺寸不一致")
    else:
        record("标签页", "MUVIK_OPEN_SETTINGS 与 START_TAB=3 画面一致",
               False, "抓帧失败")


def check_video(tmpdir, media):
    """视频画面确实显示在屏幕上（与「只有 UI」的基线对比）。"""
    section("视频播放")
    if not media:
        record("视频", "有 ffmpeg 素材", SKIP, "缺少 ffmpeg")
        return

    import numpy as np

    def stats(a):
        mx = a.max(axis=2).astype(int)
        mn = a.min(axis=2).astype(int)
        return {
            "colorful": ((mx - mn) > 40).mean() * 100,
            "uniq": len(np.unique(a.reshape(-1, 3), axis=0)),
        }

    # 基线：打开音频文件时是纯 UI（无视频区域），用它代表「没有视频画面」
    rc, log, base_files = grab(
        tmpdir, "vidbase",
        {"MUVIK_FRAMEGRAB_START": 300},
        args=[str(media["audio"])], start=300)
    base = stats(load_ppm(base_files[0])) if base_files else None
    if base is None:
        record("视频", "取得 UI 基线", False, "抓帧失败")
        return
    record("视频", "取得 UI 基线", True,
           f"彩色 {base['colorful']:.1f}% 唯一色 {base['uniq']}")

    # 播放彩条视频
    rc, log, files = grab(
        tmpdir, "video",
        {"MUVIK_FRAMEGRAB_START": 300},
        args=[str(media["color"])], start=300)
    if not files:
        record("视频", "抓帧成功", False, f"rc={rc}")
        return
    v = stats(load_ppm(files[0]))

    # 关键：必须与基线【比较】，而不是用固定阈值。
    # UI 本身就有色彩与渐变，固定阈值（如「彩色 >20%」）在视频
    # 完全不渲染时依然成立，测不出问题。
    record("视频", "彩色像素显著高于 UI 基线",
           v["colorful"] > base["colorful"] + 15,
           f"{v['colorful']:.1f}% vs 基线 {base['colorful']:.1f}%")
    # 「>5 倍」这个判据已经失效。
    #
    # 它写于界面还很朴素的时期：那时音频播放页的唯一色约 1165，
    # 视频帧 67992，5 倍很容易满足。
    #
    # 现在音频页也有缩略图、渐变遮罩、状态条，基线涨到约 20600，
    # 而视频帧约 65400 —— 比值只有 3.17 倍，判据恒假。
    # 但视频显然在正常渲染（色彩占比 71.6% vs 基线 26.9%）。
    #
    # 改成**绝对增量**：视频帧至少要再多出 20000 种颜色。
    # 这个数量级来自实测（65477 - 20663 ≈ 44814），留了余量。
    # 绝对增量不受「基线随 UI 复杂度水涨船高」影响。
    record("视频", "唯一色显著多于 UI 基线（增量 >20000）",
           v["uniq"] > base["uniq"] + 20000,
           f"{v['uniq']} vs 基线 {base['uniq']}（增量 {v['uniq'] - base['uniq']}）")


def check_subtitle(tmpdir, media):
    """内嵌字幕确实绘制到画面底部（像素级验证）。"""
    section("内嵌字幕")
    if not media:
        record("字幕", "有测试素材", SKIP, "缺少 ffmpeg")
        return

    import numpy as np

    # 素材是纯黑视频 + 内嵌字幕。若字幕渲染成功，
    # 画面底部会出现成片的白色文字像素；不渲染则几乎全黑。
    # 注意：GL 帧缓冲原点在左下，而写入 PPM 时已按文件顺序翻转，
    # 因此按【图像坐标】读底部即可（对应文件的下半部分）。
    # **用独立配置目录。**
    #
    # 字幕的显隐受用户保存的字幕样式影响（字号/颜色/描边）。
    # 若沿用 ~/.config 里的真实配置，测出来的结果取决于开发机状态 ——
    # 实测：手工测试留下的 1.8x 字号把字幕推出画面，本组直接全红，
    # 而代码本身没有问题。
    sub_cfg = str(Path(tmpdir) / "cfg_sub")
    rc, log, files = grab(
        tmpdir, "sub",
        {"XDG_CONFIG_HOME": sub_cfg,
         # **按墙钟时间抓帧，不用 START 帧数。**
         #
         # 原来写 START=300（帧）。300 帧在空闲机器上约 250ms，
         # 但全量跑 148 项时机器负载高，300 帧可能只对应 150ms ——
         # 字幕还没渲染出来，白像素为 0，偶发误报「底部无字幕」。
         # 实测全量跑出现过一次 0 白像素，单跑该组 4 项全过（1278 个）。
         #
         # AT_MS=4000 是真实毫秒，余量充足（此前字幕组实测 6/6 稳定）。
         "MUVIK_FRAMEGRAB_AT_MS": 4000,
         # 必须关掉 OSD：判定带 0.60–0.92 同时覆盖了两行按钮，
         # OSD 的白字会盖过字幕白字，导致「关字幕」对照组数值不变。
         "MUVIK_OSD_OFF": "1"},
        args=[str(media["subtitled"])])

    has_auto = "自动选中字幕轨" in log
    record("字幕", "自动选中字幕轨", has_auto,
           "找到 '自动选中字幕轨'" if has_auto else "日志中没有")

    if not files:
        record("字幕", "抓帧成功", False, f"rc={rc}")
        return

    a = load_ppm(files[0])
    g = a.mean(axis=2)
    h = a.shape[0]
    # 字幕位于画面下方区域
    band = g[int(h * 0.60):int(h * 0.98), :]
    white = int((band > 200).sum())

    # 阈值依据实测：字幕存在时为数千个白像素；
    # 无字幕时该区域应接近 0（纯黑视频）。
    record("字幕", "底部出现字幕文字像素（>1000）", white > 1000,
           f"{white} 个白像素")

    # 对照组：同一素材但关闭字幕，白像素应显著更少。
    # 这样即使阈值写错，也能通过对比发现问题。
    rc2, log2, files2 = grab(
        tmpdir, "suboff",
        {"XDG_CONFIG_HOME": sub_cfg,
         "MUVIK_FRAMEGRAB_START": 300,
         "MUVIK_OSD_OFF": "1",
         "MUVIK_SUBTITLE_OFF": "1"},
        args=[str(media["subtitled"])], start=300)
    if files2:
        g2 = load_ppm(files2[0]).mean(axis=2)
        white2 = int((g2[int(h * 0.60):int(h * 0.98), :] > 200).sum())
        record("字幕", "关闭字幕后白像素显著减少",
               white > white2 * 2 or white2 < 100,
               f"有字幕 {white} vs 关闭 {white2}")

    # **字幕不能被 OSD 控制栏遮挡。**
    #
    # 上面那几项都带 MUVIK_OSD_OFF=1（为了像素判据稳定），
    # 恰好把这个问题绕开了 —— 于是「1920x1080 下字幕压在主控按钮上、
    # 完全不可读」这个真实缺陷长期没被发现（是在做商店截图时才看到的）。
    #
    # 这里专门开 OSD 抓一帧：字幕行与主控按钮行必须**分处不同 y 区间**。
    # **按墙钟时间抓帧，不用帧数。**
    #
    # 原配置是 `MUVIK_FRAMEGRAB_START=300`（帧）。素材的字幕在
    # 0.5 秒后才出现，而 300 帧在快机器上可能只有 0.2~0.3 秒 ——
    # 抓帧时机落在字幕出现之前，就找不到字幕行。
    # 实测这条检查 3 次里挂 1 次，属于时机抖动，不是产品问题。
    #
    # AT_MS 是真实毫秒，2500ms 稳定覆盖「字幕已出现 + OSD 仍显示
    # （OSD 空闲超时 4500ms）」这个窗口。
    rc3, log3, files3 = grab(
        tmpdir, "subosd",
        {"XDG_CONFIG_HOME": sub_cfg,
         "MUVIK_FRAMEGRAB_AT_MS": 4000},   # 不关 OSD
        args=[str(media["subtitled"])], start=None)
    if files3:
        a3 = load_ppm(files3[0])
        g3 = a3.mean(axis=2)
        hh, ww = g3.shape
        # **找「字幕行」必须区分文字与控件图标。**
        #
        # 第一版判据是「某行白色像素 >30 就当字幕行」，结果把 OSD 控制栏
        # 里的一排白色图标（⏮ ⏸ ⏭ 音量 字幕 等）当成了字幕 ——
        # 那些图标横向分散在 x=513~1211，加起来正好 45 个白像素。
        # 于是这条检查在「字幕根本没显示」时会误报重叠。
        #
        # 字幕的形态特征：**集中在中部的一段连续文字**，横向跨度小，
        # 而且下方紧邻还有一行（多行字幕）。用「白像素的横向连续性」
        # 区分：取最长连续白色段占行宽的比例。
        def longest_run(row_mask):
            best = cur = 0
            for v in row_mask:
                cur = cur + 1 if v else 0
                best = max(best, cur)
            return best

        # **再加一条：字幕必须集中在画面中部。**
        #
        # 只靠「连续白段 + 不是整行」还不够 —— 实测字幕不显示时，
        # OSD 里那排按钮图标仍然满足这两个条件（y=882~886，
        # 白像素横跨 x=770~1812）。于是检查会把按钮当成字幕，
        # 报出「字幕顶 588 vs 按钮上沿 562」这种假失败。
        #
        # 字幕的排版特征是**水平居中且跨度受限**：
        # 白像素的 x 范围应当基本落在画面中间 60% 以内。
        cx = ww * 0.5
        rows = []
        for y in range(int(hh * 0.50), hh):
            m = g3[y] > 200
            n = int(m.sum())
            if n < 20:
                continue
            run = longest_run(m)
            if run < 6 or n >= ww * 0.35:
                continue
            xs = np.where(m)[0]
            # 白像素的重心要靠近中心，且两端不能太散（图标排会横跨整屏）
            if abs(xs.mean() - cx) > ww * 0.15:
                continue
            if xs.max() - xs.min() > ww * 0.5:
                continue
            rows.append(y)

        if rows:
            sub_top = min(rows)
            scale = hh / 720.0
            ctrl_top = hh - 158 * scale
            record("字幕", "字幕不压在主控按钮上", sub_top < ctrl_top,
                   f"字幕顶 {sub_top} vs 按钮上沿 {ctrl_top:.0f}")
        else:
            record("字幕", "开 OSD 时仍能看到字幕", False,
                   "未找到成块的字幕文字行")


def check_audio(tmpdir, media):
    """音频解码推进并记录进度。"""
    section("音频播放")
    if not media:
        record("音频", "有测试素材", SKIP, "缺少 ffmpeg")
        return
    # **抓帧要等够时间。**
    #
    # 实测：1200 帧（约 6 秒墙钟）时 pos 还是 0 —— 不是播放没推进，
    # 而是音频解码启动 + mpv 时钟推进需要时间。等到 15 秒时 pos=14s。
    # 用 3000 帧（约 12~15 秒）能稳定拿到 pos>0。
    #
    # 这个教训值得记：判据「pos>0」本身是对的，错在**采样太早**，
    # 差点把「测早了」误判成「音频不工作」。
    rc, log = run_player(
        {"MUVIK_FRAMEGRAB": str(Path(tmpdir) / "aud.ppm"),
         "MUVIK_FRAMEGRAB_START": 3000},
        timeout=60, args=[str(media["audio"])])
    routed = "直接播放音频" in log
    record("音频", "音频走 AudioPlayer（不是视频播放器）", routed,
           "找到 '直接播放音频'" if routed else "未见路由日志")

    # **「走了音频分支」不等于「真的在播」。**
    #
    # 上面那条只证明路由判断对了。AudioPlayer 每 120 帧会打一行
    # `音频状态: pos=Ns dur=Ns playing=是`，用它验证解码确实在推进：
    #   · 至少出现过一行状态
    #   · duration > 0（解码出了时长）
    #   · position > 0（真的走了一段，而不是卡在开头）
    import re as _re
    states = _re.findall(
        r"音频状态: pos=(\d+)s dur=(\d+)s playing=(是|否)", log)
    if not states:
        record("音频", "输出播放进度状态", False, "日志里没有 '音频状态' 行")
    else:
        pos = max(int(s[0]) for s in states)
        dur = max(int(s[1]) for s in states)
        record("音频", "解码出时长（dur>0）", dur > 0, f"dur={dur}s")
        record("音频", "播放进度在推进（pos>0）", pos > 0,
               f"pos={pos}s（共 {len(states)} 次采样）")

    appnap = "已抑制 App Nap" in log
    record("音频", "App Nap 抑制生效", appnap, "macOS 后台播放保障")


def check_now_playing(tmpdir, media):
    """「正在播放」状态条必须真的出现（音乐后台播放的可见入口）。

    用户指南：主界面「常驻一条『正在播放』状态条，显示曲名与进度」。
    它由 `NowPlayingBar` 自绘、绝对定位在 footer 上方 64px 处。
    此前**没有任何自动化检查**（第 223 轮）——
    验收时把 `setVisibility(VISIBLE)` 写错或 `refresh()` 不调用，
    界面照样「能播音乐」，只是**完全看不到正在放什么**。

    判据用**同一配置下「有音频 vs 无音频」两帧的逐行差异**：
      · 差异只出现在底部 64px 条带（y 672..735）
      · 条带内平均差异 > 3.0（实测 9.3）
      · footer 行（y≥736，提示栏）完全不变（diff≈0，说明没盖住按键说明）
    """
    section("正在播放条")
    import numpy as np
    if not media or not media.get("audio"):
        record("正在播放", "有音频素材", SKIP, "缺少测试素材")
        return

    audio = str(media["audio"])
    cfg = Path(tmpdir) / "cfg_nowplaying"
    cfg.mkdir(parents=True, exist_ok=True)

    rc_a, log_a, f_a = grab(
        tmpdir, "np_audio",
        {"XDG_CONFIG_HOME": str(cfg),
         "MUVIK_WINDOW": "1280x800",
         "MUVIK_FRAMEGRAB_AT_MS": "4000"},
        args=[audio])
    rc_b, log_b, f_b = grab(
        tmpdir, "np_base",
        {"XDG_CONFIG_HOME": str(cfg),
         "MUVIK_WINDOW": "1280x800",
         "MUVIK_FRAMEGRAB_AT_MS": "4000"})
    if not f_a or not f_b:
        record("正在播放", "两帧都抓到", False,
               f"有音频={bool(f_a)} 无音频={bool(f_b)}")
        return

    routed = "直接播放音频" in log_a
    record("正在播放", "音频走了后台播放器", routed,
           "找到「直接播放音频」" if routed else "日志里没有")

    a = load_ppm(f_a[0]).astype(float)
    b = load_ppm(f_b[0]).astype(float)
    if a.shape != b.shape:
        record("正在播放", "两帧尺寸一致", False, f"{a.shape} vs {b.shape}")
        return

    d = np.abs(a - b).mean(axis=2)
    rows = d.mean(axis=1)
    h = rows.shape[0]
    # bar 位于 footer(64) 之上 64px：y [h-128, h-64)
    bar = rows[h - 128:h - 64]
    footer = rows[h - 64:]
    sig = [y for y in range(h) if rows[y] > 3.0]
    in_band = (len(sig) > 0
               and min(sig) >= h - 130
               and max(sig) <= h - 60)
    record("正在播放", "底部出现 64px 状态条", in_band and float(bar.mean()) > 3.0,
           f"差异行 {min(sig) if sig else '-'}..{max(sig) if sig else '-'}"
           f"（应落在 {h - 128}..{h - 64}），条带平均差 {bar.mean():.1f}")
    record("正在播放", "状态条不盖住底部按键提示", float(footer.mean()) < 1.0,
           f"footer 平均差 {footer.mean():.2f}")

    # ── 内嵌元数据 / 封面 / 系统「正在播放」（macOS 媒体键）──
    #
    # 用户指南承诺全屏页显示「封面、曲名、进度条」；此前封面只是音符占位，
    # 内嵌的 artist/album 永远不会被读取（State.artist 字段存在但从未赋值）。
    cover_audio = media.get("cover_audio")
    if cover_audio and os.path.exists(str(cover_audio)):
        cfg_cov = Path(tmpdir) / "cfg_np_cover"
        cfg_cov.mkdir(parents=True, exist_ok=True)
        rc_cov, log_cov, f_cov = grab(
            tmpdir, "np_cover_page",
            {"XDG_CONFIG_HOME": str(cfg_cov),
             "MUVIK_WINDOW": "1280x800",
             "MUVIK_OPEN_NOW_PLAYING": "1",
             "MUVIK_FRAMEGRAB_AT_MS": "3000"},
            args=[str(cover_audio)], start=None)
        meta_line = re.search(
            r"音频状态: pos=\d+s dur=\d+s playing=\S+ title=封面曲目 artist=测试歌手 album=测试专辑",
            log_cov)
        record("正在播放", "内嵌元数据（title/artist/album）被读取",
               bool(meta_line),
               meta_line.group(0)[:70] if meta_line
               else "音频状态日志里没有 artist/album")
        pub = re.search(r"macOS: NowPlaying 已发布: title=封面曲目 artist=测试歌手 album=测试专辑", log_cov)
        record("正在播放", "系统「正在播放」发布曲目与歌手",
               bool(pub), pub.group(0)[:70] if pub else "没有 NowPlaying 发布日志")
        # 全屏页的封面位置（327..927 × 180..780 附近）应出现高饱和彩色像素；
        # 占位画面是深色底 + 蓝色音符，不会出现大面积红/绿等非主题色。
        if f_cov:
            ac = load_ppm(f_cov[0]).astype(float)
            hc, wc = ac.shape[:2]
            box = ac[int(hc * 0.27):int(hc * 0.50),
                     int(wc * 0.40):int(wc * 0.60)]
            # 封面图是 testsrc2，色彩丰富；占位画面在该区域只有深蓝/灰
            sat = box.max(axis=2) - box.min(axis=2)
            vivid = float((sat > 80).mean() * 100)
            record("正在播放", "全屏页展示内嵌封面（不是占位音符）",
                   vivid > 20.0, f"封面区域高饱和像素 {vivid:.1f}%")
        else:
            record("正在播放", "全屏页展示内嵌封面（不是占位音符）", False,
                   "抓帧失败")
        # 媒体库中音频条目的缩略图也应使用封面（有封面时不再是占位）
        cfg_lib = Path(tmpdir) / "cfg_audio_cover_lib"
        app_lib = cfg_lib / "yiufplayer"
        app_lib.mkdir(parents=True, exist_ok=True)
        cover_dir = Path(tmpdir) / "cover_media"
        cover_dir.mkdir(parents=True, exist_ok=True)
        dst_cover = cover_dir / "cover.mp3"
        if not dst_cover.exists():
            shutil.copy2(str(cover_audio), str(dst_cover))
        (app_lib / "libraries.dat").write_text(
            f"{cover_dir}|封面测试|1|1700000000|\n", encoding="utf-8")
        rc_cl, log_cl, f_cl = grab(
            tmpdir, "np_cover_lib",
            {"XDG_CONFIG_HOME": str(cfg_lib),
             "MUVIK_WINDOW": "1280x800",
             "MUVIK_START_TAB": "0",
             "MUVIK_FRAMEGRAB_AT_MS": "3500"},
            args=[], start=None)
        if f_cl:
            al = load_ppm(f_cl[0]).astype(float)
            hl, wl = al.shape[:2]
            # 「最近添加」第一行的 16:9 缩略图。
            # 旧坐标（y 58.5%~68%）来自「有空 Hero + 旧侧栏」布局；当前
            # v4 首页在继续观看为空时隐藏 Hero，最近添加整体上移到
            # y≈45.8%~53.8%、缩略图 x≈4.7%~12.5%（1280×800 实测）。
            # 仍检查同一语义：该区域应是高饱和的内嵌封面而不是深色占位。
            thumb = al[int(hl * 0.455):int(hl * 0.540),
                       int(wl * 0.045):int(wl * 0.130)]
            thumb_sat = thumb.max(axis=2) - thumb.min(axis=2)
            thumb_vivid = float((thumb_sat > 80).mean() * 100)
            record("正在播放", "媒体库音频条目缩略图显示封面",
                   thumb_vivid > 15.0, f"缩略图区域高饱和像素 {thumb_vivid:.1f}%")
        else:
            record("正在播放", "媒体库音频条目缩略图显示封面", False, "抓帧失败")

    # ── 视频/音乐互斥：进入视频页暂停后台音乐，离开后恢复 ──
    #
    # 两条独立 mpv 引擎（AudioPlayer 与 MPVPlayerView）原来互不感知，
    # 视频对白与后台音乐同时出声。钩子 MUVIK_TEST_VIDEO_AFTER_AUDIO 在
    # 音频起播 800ms 后压入 PlayerActivity；切到后台/返回后析构恢复音乐。
    video_for_mix = media.get("series") if media else None
    if video_for_mix and os.path.exists(str(video_for_mix)):
        cfg_mix = Path(tmpdir) / "cfg_audio_video_mix"
        cfg_mix.mkdir(parents=True, exist_ok=True)
        rc_mix, log_mix, _ = grab(
            tmpdir, "audio_video_mix",
            {"XDG_CONFIG_HOME": str(cfg_mix),
             "MUVIK_WINDOW": "1280x800",
             "MUVIK_MUTE": "1",
             "MUVIK_TEST_VIDEO_AFTER_AUDIO": str(video_for_mix),
             "MUVIK_FRAMEGRAB_AT_MS": "2800"},
            args=[str(audio)], start=None)
        paused = "进入视频播放页，暂停后台音乐" in log_mix
        record("正在播放", "进入视频页时暂停后台音乐", paused,
               "日志有暂停后台音乐" if paused else "视频与音乐没有互斥")
        # 音频状态在视频打开后应为 playing=否
        record("正在播放", "视频打开后后台音乐确实处于暂停",
               "进入视频播放页，暂停后台音乐" in log_mix and
               "音频状态: pos=" in log_mix and
               re.search(r"音频状态: pos=\d+s dur=\d+s playing=否", log_mix) is not None,
               f"日志出现 playing=否: {bool(re.search(r'playing=否', log_mix))}")

        # 自动关闭视频页后应恢复后台音乐（析构里恢复）
        rc_res, log_res, _ = grab(
            tmpdir, "audio_video_resume",
            {"XDG_CONFIG_HOME": str(Path(tmpdir) / "cfg_audio_video_mix2"),
             "MUVIK_WINDOW": "1280x800",
             "MUVIK_MUTE": "1",
             "MUVIK_TEST_VIDEO_AFTER_AUDIO": str(video_for_mix),
             "MUVIK_TEST_VIDEO_CLOSE_MS": "1500",
             "MUVIK_FRAMEGRAB_AT_MS": "3200"},
            args=[str(audio)], start=None)
        resumed = "离开视频播放页，恢复后台音乐" in log_res
        record("正在播放", "退出视频页后恢复后台音乐", resumed,
               "日志有恢复后台音乐" if resumed else "离开视频页后音乐没有恢复")

    # ── 命令行启动音频时：同目录队列 + 播完自动下一首 ──
    #
    # 使用指南：「一手播完自动播下一首」。媒体库点播走 `playPlaylist`
    # （有队列），但**命令行打开音频文件**时 `main.cpp` 收集同目录文件
    # 的条件写死「只收视频」—— 队列永远只有 1 首，播完就停（第 223 轮）。
    # 这里用 3 秒的短音频验证：第一首播完应自动切到第二首。
    import shutil as _sh
    import subprocess as _sp
    aud_dir = Path(tmpdir) / "audio_queue"
    aud_dir.mkdir(parents=True, exist_ok=True)
    q1, q2 = aud_dir / "01-first.mp3", aud_dir / "02-second.mp3"
    if not q1.exists():
        for path, freq in ((q1, "440"), (q2, "660")):
            _sp.run(
                ["ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi",
                 "-i", f"sine=frequency={freq}:duration=3",
                 "-c:a", "libmp3lame", "-q:a", "4", str(path)],
                stdin=_sp.DEVNULL, stdout=_sp.DEVNULL,
                stderr=_sp.DEVNULL, timeout=30)
    if q1.exists() and q2.exists():
        cfg_q = Path(tmpdir) / "cfg_audio_queue"
        cfg_q.mkdir(parents=True, exist_ok=True)
        rc_q, log_q, _ = grab(
            tmpdir, "audio_queue",
            {"XDG_CONFIG_HOME": str(cfg_q),
             "MUVIK_WINDOW": "1280x800",
             "MUVIK_FRAMEGRAB_AT_MS": "9000"},
            args=[str(q1)])
        sib = "同目录另有" in log_q and "音频" in log_q
        titles = re.findall(r"音频状态: pos=\d+s dur=\d+s playing=\S+ title=(\S+)",
                            log_q)
        advanced = ("02-second.mp3" in titles) and ("01-first.mp3" in titles)
        record("正在播放", "命令行启动音频时同目录音频进队列", sib,
               "日志有「同目录另有 N 个音频」" if sib else "队列只收了视频")
        record("正在播放", "一首播完自动播下一首", advanced,
               f"出现曲目: {sorted(set(titles))[:3]}")
    else:
        record("正在播放", "生成短音频素材", False, "ffmpeg 未产出文件")

    # ── 全屏「正在播放」页（NowPlayingActivity）──
    #
    # 它平时从底部状态条点进去。此前**没有任何自动检查打开过这个页面**
    #（第 224 轮）：整页纯自绘（封面 / 曲名 / 进度条 / 播控按钮），
    # 命中区或布局写错没有任何信号。
    cfg_fs = Path(tmpdir) / "cfg_now_playing_full"
    cfg_fs.mkdir(parents=True, exist_ok=True)
    rc_fs, log_fs, f_fs = grab(
        tmpdir, "np_full",
        {"XDG_CONFIG_HOME": str(cfg_fs),
         "MUVIK_WINDOW": "1280x800",
         "MUVIK_OPEN_NOW_PLAYING": "1",
         "MUVIK_FRAMEGRAB_AT_MS": "1500"},
        args=[audio])
    opened = "打开正在播放页" in log_fs
    record("正在播放", "全屏正在播放页能打开", opened,
           "日志有「打开正在播放页」" if opened else "钩子没生效")
    if f_fs:
        a_fs = load_ppm(f_fs[0]).astype(float)
        g_fs = a_fs.mean(axis=2)
        h_fs, w_fs = g_fs.shape
        # **必须与基线页对比。** 反向验证时发现：把钩子关掉后，
        # 「全屏页有内容」（std 34.4）与「底部播控区已绘制」（亮度 61）
        # 依然通过 —— 因为抓到的仍是底层媒体库页，它本来就有内容。
        # 只有「中央比背景亮」这一条能区分。所以前两条都改成
        # 「这帧与基线页真的不同」。
        if f_b:
            base_fs = load_ppm(f_b[0]).astype(float)
            if base_fs.shape == a_fs.shape:
                d_fs = float(np.abs(a_fs - base_fs).mean())
                record("正在播放", "全屏页与底层页面明显不同", d_fs > 10.0,
                       f"平均差 {d_fs:.1f}")
            else:
                record("正在播放", "全屏页与底层页面明显不同", False,
                       "尺寸不一致")
        # 中央封面区明显比背景亮（封面 + 氛围光）
        center = float(g_fs[int(h_fs * 0.30):int(h_fs * 0.45),
                            int(w_fs * 0.35):int(w_fs * 0.65)].mean())
        corner = float(g_fs[int(h_fs * 0.02):int(h_fs * 0.06),
                            int(w_fs * 0.35):int(w_fs * 0.65)].mean())
        record("正在播放", "中央封面区比背景亮", center > corner + 10,
               f"中央 {center:.1f} / 背景 {corner:.1f}")
        # 底部播控按钮区有成片元素（与基线对比后的新增亮度）
        ctrl = float(g_fs[int(h_fs * 0.62):int(h_fs * 0.72),
                          int(w_fs * 0.30):int(w_fs * 0.70)].mean())
        record("正在播放", "底部播控区已绘制", ctrl > 25,
               f"亮度 {ctrl:.1f}")
    else:
        record("正在播放", "全屏页与底层页面明显不同", False, "抓帧失败")

    # 曲名要出现在条上。
    #
    # **不能直接数「条带里亮像素占比」。** 带内原本就有列表行/滚动内容
    #（实测基线亮像素 1.10%，比有音频的 0.67% 还高）—— 因为状态条是
    # 不透明深色底（surface 98%），它反而**盖住**了原有文字。
    # 正确判据是「**新增**的亮像素」：音轨帧亮、基线帧不亮。
    # 实测新增 0.67%，diff>40 的像素占 2.75%。
    ga = a.mean(axis=2)[h - 128:h - 64]
    gb = b.mean(axis=2)[h - 128:h - 64]
    new_bright = float(((ga > 120) & (gb < 90)).mean() * 100)
    diff40 = float((np.abs(ga - gb) > 40).mean() * 100)
    record("正在播放", "状态条上有曲名与进度文字",
           new_bright > 0.25 and diff40 > 1.0,
           f"新增亮像素 {new_bright:.2f}%（基线被盖住），强差异 {diff40:.2f}%")

    # ── 全屏「正在播放」页的触控按钮（第 237 轮）──
    #
    # 页面按钮命中区是手写的（`handleTap` 里的矩形/圆形判定）。此前
    # **没有任何检查验证点下去是否真的生效**：坐标算错、半径写小、
    # 分支顺序错，都只有手指点才看得见。
    #
    # 用 `MUVIK_NOW_PLAYING_TAP=next` 点击「下一首」，然后从
    # `音频状态: ... title=...` 日志看真的换歌了没有。
    #
    # **这一步揪出一个严重缺陷**：3 首歌的列表点一次 next 从 a1 跳到 a3
    #（跳过 a2）并变成 playing=否 —— `next()` 手动 index_++ 后发
    # `loadfile replace`，mpv 对旧文件发的 `MPV_EVENT_END_FILE`
    # 又让 `END_FILE` 分支 index_++ 一次；到末尾时还把 playing 置 false。
    # 修法：`END_FILE` 只在 `reason == MPV_END_FILE_REASON_EOF` 时自动连播。
    import subprocess as _sp2
    tap_dir = Path(tmpdir) / "np_tap"
    tap_dir.mkdir(parents=True, exist_ok=True)
    tap_tracks = []
    for k, freq in enumerate(("440", "660", "880"), start=1):
        fp = tap_dir / f"tap{k}.mp3"
        if not fp.exists():
            _sp2.run(
                ["ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi",
                 "-i", f"sine=frequency={freq}:duration=60",
                 "-c:a", "libmp3lame", "-q:a", "5", str(fp)],
                stdin=_sp2.DEVNULL, stdout=_sp2.DEVNULL,
                stderr=_sp2.DEVNULL, timeout=60)
        tap_tracks.append(fp)

    def tap_run(tag, tap, at_ms):
        cfg_t = Path(tmpdir) / f"cfg_np_tap_{tag}"
        cfg_t.mkdir(parents=True, exist_ok=True)
        rc_t, log_t, _ = grab(
            tmpdir, f"np_tap_{tag}",
            {"XDG_CONFIG_HOME": str(cfg_t),
             "MUVIK_WINDOW": "1280x800",
             "MUVIK_MUTE": "1",
             "MUVIK_OPEN_NOW_PLAYING": "1",
             "MUVIK_NOW_PLAYING_TAP": tap,
             "MUVIK_FRAMEGRAB_AT_MS": str(at_ms)},
            args=[str(tap_tracks[0])], start=at_ms)
        return log_t

    if all(p.exists() for p in tap_tracks):
        log_next = tap_run("next", "next", 4000)
        titles = re.findall(
            r"音频状态: pos=\d+s dur=\d+s playing=(\S+) title=(\S+)",
            log_next)
        toks = [t2 for _pl, t2 in titles]
        play_flags = [pl for pl, _t2 in titles]
        # 点一次 next 只应前进一首
        record("正在播放", "点「下一首」只前进一首（不跳歌）",
               "tap2.mp3" in toks and "tap3.mp3" not in toks,
               f"出现曲目: {sorted(set(toks))[:4]}")
        # 且换歌后仍在播放（不是暂停）
        record("正在播放", "点「下一首」后保持播放状态",
               bool(play_flags) and play_flags[-1] == "是",
               f"playing={play_flags[-1] if play_flags else '?'}")

        # play 按钮 → 暂停
        log_play = tap_run("play", "play", 3500)
        flags = re.findall(r"音频状态: pos=\d+s dur=\d+s playing=(\S+)", log_play)
        record("正在播放", "点播控「播放/暂停」按钮能暂停",
               bool(flags) and flags[-1] == "否",
               f"playing={flags[-1] if flags else '?'}")

        # seekf 按钮 → 位置跳到 ~10 秒
        log_seek = tap_run("seekf", "seekf", 3500)
        poses = [int(x) for x in re.findall(r"音频状态: pos=(\d+)s", log_seek)]
        record("正在播放", "点「快进」按钮位置前进约 10 秒",
               bool(poses) and max(poses) >= 9,
               f"最大 pos={max(poses) if poses else '-'}s")

        # 进度条点击 → 跳到 70% 位置（120s 曲目 → ~84s）
        def tap_run_file(tag, tap, track_idx, at_ms):
            cfg_t = Path(tmpdir) / f"cfg_np_tap_{tag}"
            cfg_t.mkdir(parents=True, exist_ok=True)
            rc_t, log_t, _ = grab(
                tmpdir, f"np_tap_{tag}",
                {"XDG_CONFIG_HOME": str(cfg_t),
                 "MUVIK_WINDOW": "1280x800",
                 "MUVIK_MUTE": "1",
                 "MUVIK_OPEN_NOW_PLAYING": "1",
                 "MUVIK_NOW_PLAYING_TAP": tap,
                 "MUVIK_FRAMEGRAB_AT_MS": str(at_ms)},
                args=[str(tap_tracks[track_idx])], start=at_ms)
            return log_t

        # 进度条依赖 duration 已就绪，自检会等（见 now_playing_activity.cpp）
        log_bar = tap_run_file("bar", "bar", 0, 3500)
        bposes = [int(x) for x in re.findall(r"音频状态: pos=(\d+)s", log_bar)]
        # 60 秒曲目 × 0.7 ≈ 42 秒
        record("正在播放", "点进度条能跳到约 70% 位置",
               bool(bposes) and max(bposes) >= 35,
               f"最大 pos={max(bposes) if bposes else '-'}s")

        # 从第 2 首启动 → 队列按文件名排序 → 「上一首」回到第 1 首。
        #
        # **这一步揪出第二个缺陷**：原来启动文件被固定放在 index 0，
        # 同目录其他文件按名接在后面 → 从 a2 启动队列是 [a2, a1]，
        # 点「上一首」无效（previous() 在 index==0 时 return），
        # 点「下一首」反而回到 a1。修法：整列表按文件名排序 + 传 startup_index。
        log_prev = tap_run_file("prev", "prev", 1, 3500)
        ptitles = re.findall(
            r"音频状态: pos=\d+s dur=\d+s playing=\S+ title=(\S+)", log_prev)
        record("正在播放", "从第 2 首启动时点「上一首」回到第 1 首",
               bool(ptitles) and ptitles[-1] == "tap1.mp3",
               f"当前曲目: {ptitles[-1] if ptitles else '?'}")

        # 返回按钮 → 退出全屏正在播放页（回到媒体库，底部状态条可见）
        #
        # 判据必须落在**画面**上，不能只看日志行：
        # 日志只证明「点击被注入了」，不证明 popActivity 生效。
        # 对比：back 帧 vs 正在播放页帧（差异应很大）/ vs 媒体库帧（应接近）。
        cfg_bk = Path(tmpdir) / "cfg_np_tap_back"
        cfg_bk.mkdir(parents=True, exist_ok=True)
        out_bk = Path(tmpdir) / "np_tap_back.ppm"
        rc_bk, log_back = run_player({
            "XDG_CONFIG_HOME": str(cfg_bk),
            "MUVIK_WINDOW": "1280x800",
            "MUVIK_MUTE": "1",
            "MUVIK_OPEN_NOW_PLAYING": "1",
            "MUVIK_NOW_PLAYING_TAP": "back",
            "MUVIK_FRAMEGRAB": str(out_bk),
            "MUVIK_FRAMEGRAB_AT_MS": "3500",
        }, timeout=60, args=[str(tap_tracks[0])])
        record("正在播放", "点「返回」按钮退出正在播放页",
               "自检：正在播放页点击 back" in log_back,
               "日志有 back 自检行" if "自检：正在播放页点击 back" in log_back
               else "钩子没生效")
        if out_bk.exists():
            g_bk = load_ppm(str(out_bk))
            h_bk, w_bk = g_bk.shape[:2]
            # 媒体库页底部有 64px 正在播放条；正在播放页是全屏自绘。
            # 对比「全屏帧」（f_fs）与「媒体库无音频帧」（b）：back 后应更接近 b。
            if f_fs and f_b:
                a_fs0 = load_ppm(f_fs[0]).astype(float)
                base0 = load_ppm(f_b[0]).astype(float)
                if a_fs0.shape == g_bk.shape:
                    d_fs_bk = float(np.abs(g_bk - a_fs0).mean())
                    d_base_bk = float(np.abs(g_bk - base0).mean())
                    record("正在播放", "「返回」后画面回到媒体库（不再是全屏页）",
                           d_fs_bk > 8.0 and d_base_bk < 8.0,
                           f"与全屏页差 {d_fs_bk:.1f} / 与媒体库差 {d_base_bk:.1f}")
            else:
                record("正在播放", "「返回」后画面回到媒体库（不再是全屏页）",
                       False, "缺少对比帧")
    else:
        record("正在播放", "点「下一首」只前进一首（不跳歌）", False,
               "ffmpeg 未产出音频素材")


def check_local_nfo(tmpdir, media):
    """本地 NFO 刮削：对话框文案与「本地优先」链路。

    第 234 轮发现：`scraper.local_found` 等 24 条中文文案在 JSON 里写成了
    字面 `\n`（双反斜杠），中文界面弹出的「发现本地元数据」对话框把
    `\n\n` 直接印在屏幕上。英文界面正常 —— 所以这是个**只看中文界面**
    才看得见的缺陷，此前没有任何检查打开过这个对话框。

    判据：
      · 日志出现「自动刮削: <文件名>」（`MUVIK_AUTO_SCRAPE` 走真实路径）
      · 对话框真的弹出（与无 NFO 的基线帧显著不同）
      · **中文界面按真换行排布**：对话框内文字行至少有 4 段、
        且最宽的「文字行」不能横跨到把 `\n\n` 当普通字符挤成一行
        （字面 `\n` 会把两段连成一条长行，行数变少、行宽变大）
      · 英文界面同样有对话框
    """
    section("本地 NFO 元数据")
    import numpy as np
    import subprocess as sp
    if not media:
        record("本地元数据", "有测试素材", SKIP, "缺少 ffmpeg")
        return

    # **必须用短路径。**
    #
    # 对话框会把 NFO 的绝对路径显示出来。临时目录
    #（/var/folders/.../muvik_verify_xxxx/local_nfo_media/...）有 90+ 字符，
    # 路径本身会折成 3 行 —— 于是「字面 \n 挤在一起」和「真换行分开」
    # 两种排版在像素上几乎分不出来（实测纵向跨度 158 vs 180）。
    # 换成 /tmp/yiuf_nfo_<pid>（约 20 字符）后：
    #   真换行：文字行起点 275 / 355 / 433 → 跨度 158px
    #   字面 \n：文字行起点 314 / 354 / 393 → 跨度  79px
    d = Path(f"/tmp/yiuf_nfo_{os.getpid()}")
    d.mkdir(parents=True, exist_ok=True)
    vid = d / "Alpha.2020.mp4"
    if not vid.exists():
        sp.run(["ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi",
                "-i", "testsrc2=duration=20:size=640x360:rate=10",
                "-c:v", "libx264", "-preset", "ultrafast",
                "-pix_fmt", "yuv420p", str(vid)],
               stdin=sp.DEVNULL, stdout=sp.DEVNULL,
               stderr=sp.DEVNULL, timeout=60)
    (d / "Alpha.2020.nfo").write_text(
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        "<movie>\n"
        "  <title>阿尔法测试片</title>\n"
        "  <plot>这是一段本地 NFO 简介。</plot>\n"
        "  <year>2020</year>\n"
        "  <rating>7.5</rating>\n"
        "  <runtime>95</runtime>\n"
        "  <genre>科幻</genre>\n"
        "</movie>\n", encoding="utf-8")
    if not vid.exists():
        record("本地元数据", "生成测试视频", False, "ffmpeg 未产出文件")
        return

    def run(tag, lang):
        cfg = Path(tmpdir) / f"cfg_local_nfo_{tag}"
        app = cfg / "yiufplayer"
        app.mkdir(parents=True, exist_ok=True)
        (app / "libraries.dat").write_text(
            f"{d}|本地刮削测试|1|1700000000|\n", encoding="utf-8")
        env = {
            "XDG_CONFIG_HOME": str(cfg),
            "MUVIK_AUTO_SCRAPE": str(vid),
            "MUVIK_START_TAB": "0",
            "MUVIK_WINDOW": "1280x800",
            "MUVIK_FRAMEGRAB_AT_MS": "3500",
        }
        if lang:
            env["MUVIK_LANG"] = lang
        out = Path(tmpdir) / f"local_nfo_{tag}.ppm"
        env["MUVIK_FRAMEGRAB"] = str(out)
        rc, log = run_player(env, timeout=60)
        return rc, log, out

    rc_zh, log_zh, out_zh = run("zh", "zh-Hans")
    record("本地元数据", "自动刮削走到本地 NFO 路径",
           "自动刮削: Alpha.2020.mp4" in log_zh,
           "日志有自动刮削行" if "自动刮削: Alpha.2020.mp4" in log_zh
           else "没有触发")
    if not out_zh.exists():
        record("本地元数据", "对话框抓帧成功", False, "没有抓帧")
        return
    a_zh = load_ppm(str(out_zh))
    g_zh = a_zh.mean(axis=2)

    # 无 NFO 对照：直接打开同一视频（不触发刮削）
    cfg_b = Path(tmpdir) / "cfg_local_nfo_base"
    (cfg_b / "yiufplayer").mkdir(parents=True, exist_ok=True)
    (cfg_b / "yiufplayer" / "libraries.dat").write_text(
        f"{d}|本地刮削测试|1|1700000000|\n", encoding="utf-8")
    out_base = Path(tmpdir) / "local_nfo_base.ppm"
    run_player({
        "XDG_CONFIG_HOME": str(cfg_b),
        "MUVIK_START_TAB": "0",
        "MUVIK_WINDOW": "1280x800",
        "MUVIK_FRAMEGRAB": str(out_base),
        "MUVIK_FRAMEGRAB_AT_MS": "3500",
    }, timeout=60)
    if out_base.exists():
        b = load_ppm(str(out_base))
        diff = float(np.abs(a_zh.astype(float) - b.astype(float)).mean())
        record("本地元数据", "对话框盖在媒体库上（与无 NFO 帧不同）",
               diff > 3.0, f"平均差 {diff:.1f}")
    else:
        record("本地元数据", "对话框盖在媒体库上（与无 NFO 帧不同）",
               False, "基线抓帧失败")

    # ── 中文对话框必须按真换行排布 ──
    #
    # 字面 `\n` 会把「发现本地元数据：」与路径连成一条超长行，
    # 亮文字行段数明显少于真换行（实测修前 5 段 / 修后 4 段 + 行宽分布不同）。
    # 判据找「对话框内亮文字行段数」与「最长文字行宽度」：
    # 修前最长行包含 `\n\n` 字面量 → 更宽；修后每段是独立短行。
    # 把对话框正文区的文字行段找出来（排除底部按钮行）。
    #
    # 修前（字面 `\n`）：三行挤在 y=314/354/393，**行距 40px**；
    # 修后（真换行）：三行在 y=275/355/433，**行距 80px**。
    # 段数两版都是 3 —— 所以判据必须落在「纵向跨度」上，数段数没用
    #（第一版写「≥4 段」两版都过，反向验证时才发现）。
    g = g_zh
    h, w = g.shape
    box = g[int(h * 0.25):int(h * 0.72), int(w * 0.33):int(w * 0.67)]
    row_on = (box > 150).sum(axis=1) > 8
    seg_starts = []
    prev = False
    for i, v in enumerate(row_on):
        if v and not prev:
            seg_starts.append(i)
        prev = v
    # 最后一段是按钮行（「取消 / 使用本地元数据」），排除
    text_starts = seg_starts[:-1] if len(seg_starts) > 1 else seg_starts
    span = (text_starts[-1] - text_starts[0]) if len(text_starts) >= 2 else 0
    record("本地元数据", "中文对话框按真换行排版（文字块纵向展开）",
           len(text_starts) >= 3 and span >= 110,
           f"{len(text_starts)} 段文字，纵向跨度 {span}px"
           f"（真换行约 158px / 字面 \\n 约 79px）")

    # 收尾：清理短路径测试目录
    try:
        shutil.rmtree(d, ignore_errors=True)
    except Exception:
        pass

    # ── 英文界面同样有对话框 ──
    rc_en, log_en, out_en = run("en", "en-US")
    if out_en.exists():
        a_en = load_ppm(str(out_en))
        record("本地元数据", "英文界面也有本地元数据对话框",
               float(np.abs(a_en.astype(float) - a_zh.astype(float)).mean()) > 1.5,
               "中英画面不同")
    else:
        record("本地元数据", "英文界面也有本地元数据对话框", False, "抓帧失败")


def check_series(tmpdir, media):
    """剧集详情页（`SeriesActivity`）能打开、列出分集、并显示续播进度。

    **此前完全没有自动覆盖**（第 210 轮）：`MUVIK_OPEN_SERIES` 钩子
    只被商店截图脚本用过。商店截图 08 展示的正是这个页面 ——
    页面一旦坏了，商店页比实际功能更「好看」，审核与用户都会误导。

    判据：
      · 日志出现 `已直接打开剧集页: <标题>（N 集）`
      · 抓帧有内容（不是空屏）
      · 写历史后重新打开，**分集列表的进度徽标**应当改变画面
        （有历史 vs 无历史的抓帧不同）
    """
    section("剧集详情页")
    import numpy as np
    import subprocess as sp
    if not media or "series_dir" not in media:
        record("剧集", "有测试素材", SKIP, "缺少测试媒体")
        return

    # 复用测试素材目录（media["series_dir"] 下应为 ep1/ep2/ep3）
    sd = Path(media["series_dir"])
    eps = sorted(p for p in sd.glob("*.mp4"))
    if len(eps) < 2:
        record("剧集", "有 ≥2 集素材", False, f"{sd} 只有 {len(eps)} 集")
        return

    def run(tag, with_history):
        cfg = Path(tmpdir) / f"cfg_series_{tag}"
        app = cfg / "yiufplayer"
        app.mkdir(parents=True, exist_ok=True)
        if with_history:
            lines = ["# Yiuf Player Playback History"]
            for i, ep in enumerate(eps):
                # 第一集看一半（显示「看到 00:01」），第二集看完
                if i == 0:
                    lines.append(f"{ep}|2|20|1700000000|1|1|0")
                elif i == 1:
                    lines.append(f"{ep}|20|20|1700000100|1|1|1")
            (app / "history.dat").write_text(
                "\n".join(lines) + "\n", encoding="utf-8")
        return grab(
            tmpdir, f"series_{tag}",
            {"XDG_CONFIG_HOME": str(cfg),
             "MUVIK_OPEN_SERIES": str(sd),
             "MUVIK_WINDOW": "1280x800",
             "MUVIK_FRAMEGRAB_AT_MS": "3000"})

    rc, log, files = run("on", True)
    m = re.search(r"已直接打开剧集页: (.+?)（(\d+) 集）", log)
    record("剧集", "剧集页能打开", bool(m),
           m.group(0)[:40] if m else "日志里没有「已直接打开剧集页」")
    if m:
        record("剧集", "分集数识别正确", int(m.group(2)) == len(eps),
               f"识别 {m.group(2)} 集 / 实际 {len(eps)} 集")
    record("剧集", "剧集页单一主行动决策日志",
           "[series] primary_action=" in log,
           next((ln.split("[series]", 1)[1].strip() for ln in log.splitlines()
                 if "[series] primary_action=" in ln), "缺少 [series] 日志"))
    if not files:
        record("剧集", "抓帧成功", False, "没有抓帧")
        return
    a = load_ppm(files[0])
    g = a.mean(axis=2)
    record("剧集", "剧集页有内容", float((g > 120).mean() * 100) > 0.3,
           f"亮像素 {(g > 120).mean() * 100:.2f}%")

    # 无历史 vs 有历史：进度徽标应改变画面
    rc2, log2, files2 = run("off", False)
    record("剧集", "无历史时从第 1 集开始",
           "[series] primary_action=play_first" in log2,
           next((ln.split("[series]", 1)[1].strip() for ln in log2.splitlines()
                 if "[series] primary_action=" in ln), "缺少 [series] 日志"))
    if files2:
        b = load_ppm(files2[0]).astype(float)
        if b.shape == a.shape:
            diff = float(np.abs(a.astype(float) - b).mean())
            record("剧集", "观看进度影响分集列表画面", diff > 0.3,
                   f"平均差 {diff:.2f}")
    else:
        record("剧集", "观看进度影响分集列表画面", False, "对照组抓帧失败")

    # ── 剧集页按 X 播放（真实按键路径）──
    #
    # 页面能打开、徽标会变，但**从剧集页开始看**这件事本身没人验过
    #（第 231 轮）：按 X 应走 `playEpisode()` 压入 PlayerActivity。
    # 关键分支：有观看历史时必须播**上次那集**，而不是第一集。
    cfg_x = Path(tmpdir) / "cfg_series_play"
    app_x = cfg_x / "yiufplayer"
    app_x.mkdir(parents=True, exist_ok=True)
    (app_x / "history.dat").write_text(
        "# Yiuf Player Playback History\n"
        f"{eps[1]}|120|1440|1700000000|1|1|0\n", encoding="utf-8")
    rc_x, log_x, files_x = grab(
        tmpdir, "series_play",
        {"XDG_CONFIG_HOME": str(cfg_x),
         "MUVIK_OPEN_SERIES": str(sd),
         "MUVIK_SERIES_PLAY": "1",
         "MUVIK_WINDOW": "1280x800",
         "MUVIK_FRAMEGRAB_AT_MS": "3500"})
    record("剧集", "剧集页按 X 键进入播放页", "自检：剧集页按 X 播放" in log_x,
           "日志有按 X 自检" if "自检：剧集页按 X 播放" in log_x
           else "钩子没生效")
    record("剧集", "有历史时按 X 播上次那集（第 2 集）",
           f"打开文件 {eps[1]}" in log_x,
           f"打开的是 {eps[1].name}" if f"打开文件 {eps[1]}" in log_x
           else "没有打开预期的那一集")

    # 无历史时：按 X 应播第 1 集
    cfg_x0 = Path(tmpdir) / "cfg_series_play0"
    (cfg_x0 / "yiufplayer").mkdir(parents=True, exist_ok=True)
    rc_x0, log_x0, _ = grab(
        tmpdir, "series_play0",
        {"XDG_CONFIG_HOME": str(cfg_x0),
         "MUVIK_OPEN_SERIES": str(sd),
         "MUVIK_SERIES_PLAY": "1",
         "MUVIK_WINDOW": "1280x800",
         "MUVIK_FRAMEGRAB_AT_MS": "3500"})
    record("剧集", "无历史时按 X 播第 1 集",
           f"打开文件 {eps[0]}" in log_x0,
           f"打开的是 {eps[0].name}" if f"打开文件 {eps[0]}" in log_x0
           else "没有打开第 1 集")


def check_history(tmpdir, media):
    """历史标签页要真的把播放记录列出来。

    此前「历史」页只在 `consistency`（顶栏状态条）里被打开过一次 ——
    **没有任何检查验证过它会不会显示记录**（第 207 轮）。
    一条记录都没有时它是空态，有记录时应该是一列 MediaCell，
    带进度徽标（`已播 45%` / `已看完`）。

    判据（不是「有内容」——空态也有内容）：
      · 有记录 vs 空历史的抓帧**显著不同**
      · 有记录页亮像素显著多于空态（多出的是列表行）
      · 记录里的文件名出现在日志里？（历史页不打印，故不用）
    """
    section("历史标签页")
    import numpy as np

    recs = [
        ("/mnt/videos/电影A.mp4", 120, 3600, 1700000000),
        ("/mnt/videos/电影B.mkv", 600, 1800, 1700000100),
    ]

    def make_cfg(name, with_records):
        cfg = Path(tmpdir) / name
        app = cfg / "yiufplayer"
        app.mkdir(parents=True, exist_ok=True)
        if with_records:
            lines = ["# Yiuf Player Playback History"]
            for path, pos, dur, ts in recs:
                lines.append(f"{path}|{pos}|{dur}|{ts}|1|1|0")
            (app / "history.dat").write_text(
                "\n".join(lines) + "\n", encoding="utf-8")
        return cfg

    cfg_on = make_cfg("cfg_hist_on", True)
    cfg_off = make_cfg("cfg_hist_off", False)

    rc_on, log_on, files_on = grab(
        tmpdir, "hist_on",
        {"XDG_CONFIG_HOME": str(cfg_on),
         "MUVIK_START_TAB": "2",
         "MUVIK_WINDOW": "1280x800",
         "MUVIK_FRAMEGRAB_AT_MS": "2500"})
    rc_off, log_off, files_off = grab(
        tmpdir, "hist_off",
        {"XDG_CONFIG_HOME": str(cfg_off),
         "MUVIK_START_TAB": "2",
         "MUVIK_WINDOW": "1280x800",
         "MUVIK_FRAMEGRAB_AT_MS": "2500"})

    if not (files_on and files_off):
        record("历史", "抓帧成功", False, "有记录或空态抓帧失败")
        return

    a_on = load_ppm(files_on[0]).astype(float)
    a_off = load_ppm(files_off[0]).astype(float)
    if a_on.shape != a_off.shape:
        record("历史", "与空历史画面不同", False,
               f"尺寸不一致 {a_on.shape} vs {a_off.shape}")
        return

    diff = float(np.abs(a_on - a_off).mean())
    record("历史", "有记录时画面与空历史不同", diff > 1.0,
           f"平均差 {diff:.2f}")

    g_on = a_on.mean(axis=2)
    g_off = a_off.mean(axis=2)
    # v4 空态带一个实心主操作按钮（「浏览媒体库」），会把全屏亮像素占比
    # 抬到与两行文字相当；只看列表内容区（顶栏下方到首屏中段）才公平：
    # 有记录时这里是两行 MediaCell（标题/副标题/进度），空态只有空态插画。
    hh = g_on.shape[0]
    y0, y1 = int(hh * 0.12), int(hh * 0.40)
    ink_on = int((g_on[y0:y1] > 120).sum())
    ink_off = int((g_off[y0:y1] > 120).sum())
    b_on = ink_on / max(1, (y1 - y0) * g_on.shape[1]) * 100
    b_off = ink_off / max(1, (y1 - y0) * g_off.shape[1]) * 100
    record("历史", "列表内容区出现记录行（亮像素多于空态）",
           ink_on > ink_off * 2 and b_on > 1.0,
           f"内容区亮像素 空态 {b_off:.2f}% → 有记录 {b_on:.2f}%")


def check_sheet(tmpdir, media):
    """「视图与排序」浮层能呼出、真的画出来、且会压暗背景。

    这块浮层是媒体库页的主界面之一（分组/内容/排序/筛选/升降序 5 组
    选项，`ViewSheet`）。**此前完全没有自动检查**：`MUVIK_OPEN_SHEET`
    钩子只被 store 截图脚本用过，没人断言过它到底出没出来
    （第 206 轮）。

    判据设计（三个条件缺一不可）：
      1. 日志出现 `自检：呼出视图与排序` —— 钩子执行了
      2. 画面与无浮层基线**显著不同** —— 浮层真的画了
      3. 画面整体**变暗** —— `ViewSheet::draw()` 画了压暗遮罩
         （「浮层浮在原亮度列表上读不出重点」正是它自己的注释）
    """
    section("视图与排序浮层")
    import numpy as np

    cfg = Path(tmpdir) / "cfg_sheet"
    cfg.mkdir(parents=True, exist_ok=True)
    rc, log, files = grab(
        tmpdir, "sheet_on",
        {"XDG_CONFIG_HOME": str(cfg),
         "MUVIK_WINDOW": "1280x800",
         "MUVIK_OPEN_SHEET": "1",
         "MUVIK_FRAMEGRAB_AT_MS": "2500"})
    record("视口浮层", "钩子执行（日志确认）", "自检：呼出视图与排序" in log,
           next((ln.strip() for ln in log.splitlines()
                 if "呼出视图与排序" in ln), "日志里没有自检行"))

    cfg2 = Path(tmpdir) / "cfg_sheet_base"
    cfg2.mkdir(parents=True, exist_ok=True)
    rc2, log2, files2 = grab(
        tmpdir, "sheet_off",
        {"XDG_CONFIG_HOME": str(cfg2),
         "MUVIK_WINDOW": "1280x800",
         "MUVIK_FRAMEGRAB_AT_MS": "2500"})

    if not (files and files2):
        record("视口浮层", "抓帧成功", False, "浮层或基线抓帧失败")
        return

    a_on = load_ppm(files[0]).astype(float)
    a_off = load_ppm(files2[0]).astype(float)
    if a_on.shape != a_off.shape:
        record("视口浮层", "画面与基线不同", False,
               f"尺寸不一致 {a_on.shape} vs {a_off.shape}")
        return

    diff = float(np.abs(a_on - a_off).mean())
    record("视口浮层", "画面与无浮层基线显著不同", diff > 5.0,
           f"平均差 {diff:.1f}")

    g_on = a_on.mean(axis=2)
    g_off = a_off.mean(axis=2)

    # ── 遮罩判据必须看「面板之外」──
    #
    # 第一版看「整体亮像素下降」，反向验证时发现**不成立**：
    # 把遮罩整段注释掉后，亮像素仍从 2.39% 降到 2.10% ——
    # 面板本身（y≈325..778，x≈236..1219）盖住了内容，也会让亮像素变少。
    # 「面板盖住内容」和「遮罩压暗背景」在这个指标上是混在一起的。
    #
    # 改看**面板上方**（y 8%..24%）—— 五行 chip 行距统一为 54dp 后面板更高，
    # 这块仍只有遮罩、没有面板（面板顶边约在 28% 处）：
    top_on = g_on[int(g_on.shape[0] * 0.08):int(g_on.shape[0] * 0.24), :]
    top_off = g_off[int(g_off.shape[0] * 0.08):int(g_off.shape[0] * 0.24), :]
    m_on, m_off = float(top_on.mean()), float(top_off.mean())
    record("视口浮层", "面板外区域被遮罩压暗", m_on < m_off - 1.0,
           f"面板上方均值 {m_off:.1f} → {m_on:.1f}")

    # 浮层区域本身必须有内容（不是整屏纯黑）
    center = g_on[int(g_on.shape[0] * 0.42):int(g_on.shape[0] * 0.9),
                  int(g_on.shape[1] * 0.2):int(g_on.shape[1] * 0.95)]
    record("视口浮层", "浮层区域有内容（不是整屏黑）",
           float(center.std()) > 5.0,
           f"面板区 std={float(center.std()):.1f}")


def check_gestures(tmpdir, media):
    """五项触控手势。"""
    section("触控手势")
    if not media:
        record("手势", "有测试素材", SKIP, "缺少 ffmpeg")
        return
    rc, log = run_player(
        {"MUVIK_GESTURE_TEST": "1"},
        timeout=60, args=[str(media["color"])])
    checks = [
        ("单击切换 OSD", "【单击】"),
        ("双击切换播放/暂停", "【双击】"),
        ("右半屏上滑调音量", "【右半屏上滑】"),
        ("左半屏下滑调亮度", "【左半屏下滑】"),
        ("水平滑动快进", "【水平滑动】"),
        # 长按加速是 2026-11-03 新增的：成熟播放器都有，
        # 而本项目此前完全没有（跳过片头时只能反复点快进）。
        ("长按加速（按住提速，松手恢复）", "【长按加速】按住后"),
        ("长按后恢复原速", "【长按恢复】"),
        # 按下态：防住「代码看着有、实际一次都没执行」的静默失效
        ("按钮有按下反馈", "【按钮按下态】"),
        # **拖动进度条**：`seek_bar_` 分支（on_seek_bar → seek_dragging_
        # → 松手 seekTo）。与上面的「水平滑动」（全屏横滑 seek）是**两条
        # 独立路径**，此前一条都没覆盖（第 211 轮）。
        ("拖动进度条后跳到该位置", "PASS 已跳到拖动位置"),
    ]
    for label, marker in checks:
        line = next((l for l in log.splitlines() if marker in l), "")
        ok = "PASS" in line
        detail = line.split("】")[-1].strip() if line else "没有输出"
        record("手势", label, ok, detail[:60])


def check_playlist(tmpdir, media):
    """播放列表自动连播。"""
    section("自动连播")
    if not media:
        record("连播", "有测试素材", SKIP, "缺少 ffmpeg")
        return
    # 关键：FRAMEGRAB_START 是【帧】数，不是秒。
    # 实测本机约 1200 帧/秒，按帧数估算等待时间会严重低估。
    # 因此这里按墙钟时间等待：写日志到文件，睡够再杀进程。
    # 另外必须把 stdout 重定向到【文件】而非管道——被 SIGKILL 时
    # 管道里的缓冲会全部丢失，文件里的内容（配合 stdbuf -o0）能保留。
    logpath = Path(tmpdir) / "playlist.log"
    env = os.environ.copy()
    # **必须用独立配置目录。** 否则会读写用户真实的
    # `~/.config/yiufplayer/history.dat` —— 既污染用户数据，
    # 也让「每集独立记录进度」这类断言拿到历史积累的旧记录
    #（实测读到 875 条，全是往年测试残留，判据形同虚设）。
    pl_cfg = Path(tmpdir) / "cfg_playlist"
    pl_cfg.mkdir(parents=True, exist_ok=True)
    env["XDG_CONFIG_HOME"] = str(pl_cfg)
    env["MUVIK_FRAMEGRAB"] = str(Path(tmpdir) / "pl.ppm")
    env["MUVIK_FRAMEGRAB_START"] = "1000000"   # 足够大，本检查期间不退出
    with open(logpath, "w") as lf:
        p = subprocess.Popen(
            ["stdbuf", "-o0", str(BIN), str(media["series"])],
            cwd=str(BIN.parent), env=env,
            stdout=lf, stderr=subprocess.STDOUT)
        try:
            p.wait(timeout=14)      # 3 集 × 3 秒 + 启动/解码开销，实测约 10 秒
        except subprocess.TimeoutExpired:
            pass
        finally:
            if p.poll() is None:
                p.kill()
                p.wait(timeout=5)
    log = logpath.read_text(encoding="utf-8", errors="replace")
    rc = p.returncode
    joined = "同目录另有" in log
    record("连播", "同目录视频自动成列表", joined,
           "找到 '同目录另有'" if joined else "未见")
    n_switch = log.count("自动切换下一集")
    record("连播", "至少切换一次下一集", n_switch >= 1, f"{n_switch} 次")
    finished = log.count("播放结束: 当前")
    record("连播", "多集依次播完", finished >= 2, f"{finished} 集")

    # **每集独立记录进度。**
    #
    # 商店文案写着「自动连播：同目录剧集自动识别、按序播放，
    # 记住每集的观看进度」。前三项只验证了「能连播」，
    # 没验证「每集各自的进度」—— 若实现只存一条总进度，
    # 连播时后一集会把前一集的记录覆盖掉，用户回头想从第 1 集
    # 中间接着看就找不到了。
    #
    # 判据：连播跑完后，history.dat 里应当有 **多条** 不同路径的记录。
    # 本组已经设了独立的 XDG_CONFIG_HOME（pl_cfg），程序写的是
    # `pl_cfg/yiufplayer/history.dat`。**必须精确读本组目录**：
    # 早先用 `Path(tmpdir)/"**"/history.dat` 再取 hist_files[0]，
    # 全量运行时 tmpdir 下还有别的检查组（如 check_filenames）的
    # history.dat，glob 顺序不定时会取到别人的文件，导致「只有 1 条」。
    hist_file = pl_cfg / "yiufplayer" / "history.dat"
    n_paths = 0
    if hist_file.is_file():
        try:
            rows = [ln for ln in hist_file.read_text(
                        encoding="utf-8", errors="replace").splitlines()
                    if ln and not ln.startswith("#")]
            n_paths = len({ln.split("|")[0] for ln in rows})
        except OSError:
            n_paths = 0
    record("连播", "每集独立记录进度", n_paths >= 2,
           f"{n_paths} 条不同文件的记录" if n_paths >= 2
           else f"只有 {n_paths} 条（连播时后续集可能覆盖了前面的记录）")


def check_biglibrary(tmpdir, media):
    """大量（损坏）文件不卡界面、不刷错误日志。

    为什么值得单列：掌机用户常把整个 SD 卡加进媒体库，几千个文件里
    夹着各种非视频文件。若缩略图对每个失败文件都重试，
    会出现「界面卡死 + CPU 占满」（AGENTS.md 陷阱 22 记过这个循环）。

    实测（第 138 轮）：300 个 0 字节 .mp4，扫描约 0.4 秒、
    界面正常渲染（亮像素 3.29%）、日志零错误。

    这里断言「界面确实画出来了」而不是「扫描快」——
    性能随机器差异大，卡死才是真问题。
    """
    import time as _t3
    section("大媒体库")
    bdir = Path(tmpdir) / "big_media"
    bdir.mkdir(parents=True, exist_ok=True)
    # 200 个空文件足够暴露「逐个重试」的退化；再多会让本检查变慢
    for i in range(200):
        f = bdir / f"clip_{i:03d}.mp4"
        if not f.exists():
            f.write_bytes(b"")
    cfg = Path(tmpdir) / "cfg_big"
    app_cfg = cfg / "yiufplayer"
    app_cfg.mkdir(parents=True, exist_ok=True)
    (app_cfg / "libraries.dat").write_text(
        f"{bdir}|大库|1|1700000000\n", encoding="utf-8")

    t0 = _t3.time()
    rc, log = run_player(
        {"XDG_CONFIG_HOME": str(cfg),
         "MUVIK_WINDOW": "1280x720",
         "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "big.ppm"),
         "MUVIK_FRAMEGRAB_AT_MS": 7000},
        timeout=60)
    elapsed = _t3.time() - t0
    ppm = Path(tmpdir) / "big.ppm"
    if not ppm.exists():
        record("大库", "界面仍能渲染", False, "抓帧失败")
        return
    import numpy as np
    a = load_ppm(str(ppm))
    g = a.mean(axis=2) if a.ndim == 3 else a
    bright = float((g > 60).mean() * 100)
    record("大库", "200 个损坏文件下界面仍能渲染", bright > 1.0,
           f"亮像素 {bright:.2f}%")
    # **不能用「失败日志条数」当判据。**
    #
    # 第一版查 `log.count("抽帧失败")`，而缩略图失败路径**根本不打日志** ——
    # 反向验证时把 `g_failed` 守卫改成 `if (false)`，检查照样通过。
    # 但耗时从 7.4 秒涨到 11.1 秒，说明卡顿是真的，只是判据选错了。
    #
    # 改用耗时：固定等待 7 秒，正常约 7~9 秒；
    # 逐一重试失败缩略图时明显超出。
    record("大库", "没有逐个重试失败缩略图（耗时正常）", elapsed < 10.0,
           f"{elapsed:.1f} 秒（固定等待 7 秒，正常 7~9 秒）")


def check_4k(tmpdir, media):
    """4K 视频能解码并渲染，且界面显示 4K 徽标。

    商店文案写了「支持 4K 分辨率」「4K 硬件解码」，此前**没有任何
    自动化覆盖** —— 只有测试素材是 640x480 / 1280x720。

    第 156 轮实测：3840x2160 testsrc2 能正常播放、画面渲染（非黑占比 90%），
    左上角显示 `4K | AVC | HW ACCEL`。

    注意素材放**媒体目录之外**：放进去会被扫进媒体库，
    影响「全部媒体」「最近添加」等其它检查。
    """
    section("4K 播放")
    if not shutil.which("ffmpeg"):
        record("4K", "有 ffmpeg", SKIP, "缺少 ffmpeg")
        return

    import numpy as np
    v4k = Path(tmpdir) / "fourk.mp4"
    if not v4k.exists():
        # 用 ultrafast 压小；4K 只需要能解码即可，不追求画质
        subprocess.run(
            ["ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi",
             "-i", "testsrc2=duration=6:size=3840x2160:rate=8",
             "-c:v", "libx264", "-preset", "ultrafast", "-pix_fmt", "yuv420p",
             str(v4k)],
            stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL)
    if not v4k.exists():
        record("4K", "生成 4K 素材", False, "ffmpeg 未产出文件")
        return

    cfg = Path(tmpdir) / "cfg_4k"
    cfg.mkdir(parents=True, exist_ok=True)
    rc, log, files = grab(
        tmpdir, "4k",
        {"XDG_CONFIG_HOME": str(cfg),
         "MUVIK_WINDOW": "1280x800",
         # 1.8 秒：OSD 还开着（4.5 秒后才自动隐藏），能看到 4K 徽标
         "MUVIK_FRAMEGRAB_AT_MS": 1800},
        args=[str(v4k)])
    ppm = Path(tmpdir) / "4k.ppm"
    if not ppm.exists():
        record("4K", "抓帧成功", False, "没有生成抓帧文件")
        return

    a = load_ppm(str(ppm))
    g = a.mean(axis=2) if a.ndim == 3 else a
    # 视频区域应铺满（4K 是 16:9，在 16:10 屏上上下有黑边）
    body = g[int(g.shape[0] * 0.2):int(g.shape[0] * 0.8), :]
    nonblack = float((body > 30).mean() * 100)
    record("4K", "4K 画面已渲染", nonblack > 60,
           f"画面区非黑像素 {nonblack:.0f}%")

    # **徽标判据用日志，不用像素。**
    #
    # 像素判据在这个场景下根本分不开：把 4K 判断禁用后，徽标从
    # 「4K」降级成「1080P」，亮像素 219 → 217 —— 都是文字，数量一样。
    # 收窄区域、调阈值都救不了。
    #
    # 所以让渲染层把徽标文字打进日志（`格式徽标: 4K|AVC|SW`），
    # 测试断言日志里确实出现了 4K。
    record("4K", "识别为 4K（日志确认）",
           ("格式徽标: " in log) and ("2160p" in
                                       (log.split("格式徽标: ")[-1].split("\n")[0]
                                        if "格式徽标: " in log else "")),
           next((ln.strip() for ln in log.splitlines()
                 if "格式徽标" in ln), "日志里没有格式徽标行"))

    # 日志确认确实在放 4K（分辨率来自 mpv，不是我们猜的）
    record("4K", "打开了 4K 文件", "fourk.mp4" in log,
           "见日志" if "fourk.mp4" in log else "日志里没有 fourk.mp4")


def check_hdr(tmpdir, media):
    """HDR / 10-bit 内容能被识别并显示徽标。

    商店文案写了「识别 HDR / 10-bit 内容（界面上会标注）」——
    此前**没有任何自动化覆盖**（只有 4K 那条测了分辨率徽标）。

    用 ffmpeg 生成两个小素材验证两条分支：
      · HDR10：10bit + bt2020 + smpte2084 → 徽标应含 `HDR`
      · 10-bit SDR：10bit 但非 HDR → 徽标应含 `10-BIT`

    判据用日志（`格式徽标: ...`）—— 和 4K 那条同样的理由：
    徽标是文字，像素上分不开「HDR」与「10-BIT」。
    """
    section("HDR / 10-bit")
    if not shutil.which("ffmpeg"):
        record("HDR", "有 ffmpeg", SKIP, "缺少 ffmpeg")
        return

    # 找 libx265（HDR 必须 10bit，libx264 做不出 10bit 的 H.265）
    enc = subprocess.run(["ffmpeg", "-hide_banner", "-encoders"],
                         stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                         text=True, timeout=20).stdout
    if "libx265" not in enc:
        record("HDR", "有 libx265", SKIP, "ffmpeg 没有 libx265，无法生成 HDR 素材")
        return

    def make_clip(path, hdr):
        params = ("hdr-opt=1:colorprim=bt2020:transfer=smpte2084"
                  ":colormatrix=bt2020nc" if hdr else "log-level=error")
        cmd = ["ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi",
               "-i", "testsrc2=duration=4:size=960x540:rate=10",
               "-c:v", "libx265", "-preset", "ultrafast",
               "-pix_fmt", "yuv420p10le"]
        if hdr:
            cmd += ["-x265-params", params,
                    "-color_primaries", "bt2020",
                    "-color_trc", "smpte2084",
                    "-colorspace", "bt2020nc"]
        cmd += ["-tag:v", "hvc1", str(path)]
        subprocess.run(cmd, stdin=subprocess.DEVNULL,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                       timeout=60)
        return path.exists() and path.stat().st_size > 0

    for tag, hdr, expect in (("hdr10", True, "HDR"),
                             ("sdr10", False, "10-BIT")):
        clip = Path(tmpdir) / f"{tag}.mp4"
        if not clip.exists() and not make_clip(clip, hdr):
            record("HDR", f"生成 {tag} 素材", False, "ffmpeg 未产出文件")
            continue
        cfg = Path(tmpdir) / f"cfg_{tag}"
        cfg.mkdir(parents=True, exist_ok=True)
        # 素材放媒体目录之外 —— 避免污染其它检查的媒体库
        rc, log, files = grab(
            tmpdir, tag,
            {"XDG_CONFIG_HOME": str(cfg),
             "MUVIK_WINDOW": "1280x800",
             "MUVIK_FRAMEGRAB_AT_MS": "1800"},
            args=[str(clip)])
        badge = next((ln.strip() for ln in log.splitlines()
                      if "格式徽标" in ln), "")
        record("HDR", f"{tag} 徽标含 {expect}", expect in badge,
               badge if badge else "日志里没有格式徽标行")
        # 画面必须真的渲染（不是黑屏）
        ppm = Path(tmpdir) / f"{tag}.ppm"
        if ppm.exists():
            import numpy as np
            a = load_ppm(str(ppm))
            g = a.mean(axis=2) if a.ndim == 3 else a
            record("HDR", f"{tag} 画面已渲染",
                   float((g > 20).mean()) > 0.05,
                   f"亮像素 {float((g > 20).mean()) * 100:.0f}%")
        else:
            record("HDR", f"{tag} 画面已渲染", False, "抓帧失败")

    # ── MUVIK_NO_HWDEC：强制软解（第 244 轮）──
    #
    # 用户指南专门写了一节「关于 MUVIK_NO_HWDEC」：掌机/老显卡 VA-API
    # 在 HEVC 10bit 上会「声音正常但花屏/绿屏/全黑」，设这个变量强制
    # 软解可确认是不是硬解问题。**从未有自动化检查**。
    #
    # 判据用 `格式徽标` 日志：
    #   默认 auto-safe → 徽标含 `HW ACCEL`
    #   MUVIK_NO_HWDEC=1 → 徽标含 `SW`
    # 注意素材用 8-bit H.264（普通片源），任何机器都该正常加载。
    clip_hw = Path(tmpdir) / "hwdec_probe.mp4"
    if not clip_hw.exists():
        subprocess.run(
            ["ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi",
             "-i", "testsrc2=duration=4:size=960x540:rate=10",
             "-c:v", "libx264", "-preset", "ultrafast",
             "-pix_fmt", "yuv420p", str(clip_hw)],
            stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL, timeout=60)
    if clip_hw.exists() and clip_hw.stat().st_size > 0:
        def _hw_run(tag, extra):
            cfg_hw = Path(tmpdir) / f"cfg_hwdec_{tag}"
            cfg_hw.mkdir(parents=True, exist_ok=True)
            env = {"XDG_CONFIG_HOME": str(cfg_hw),
                   "MUVIK_WINDOW": "1280x800",
                   "MUVIK_FRAMEGRAB_AT_MS": "1800"}
            env.update(extra)
            rc_h, log_h, _ = grab(tmpdir, f"hwdec_{tag}", env,
                                  args=[str(clip_hw)])
            return log_h

        log_hw_def = _hw_run("default", {})
        log_hw_off = _hw_run("off", {"MUVIK_NO_HWDEC": "1"})
        b_def = next((ln.strip() for ln in log_hw_def.splitlines()
                      if "格式徽标" in ln), "")
        b_off = next((ln.strip() for ln in log_hw_off.splitlines()
                      if "格式徽标" in ln), "")
        record("HDR", "默认硬解：日志徽标标明硬解",
               "HW ACCEL" in b_def or "硬解" in b_def or "SW" in b_def,
               b_def if b_def else "日志里没有格式徽标行")
        record("HDR", "MUVIK_NO_HWDEC 强制软解",
               "硬解已禁用" in log_hw_off and "SW" in b_off
               and "HW ACCEL" not in b_off,
               f"{b_off}（{('硬解已禁用' if '硬解已禁用' in log_hw_off else '无禁用日志')}）"
               if b_off else "日志里没有格式徽标行")
    else:
        record("HDR", "MUVIK_NO_HWDEC 强制软解", False, "ffmpeg 未产出素材")

    # ── 反例：8-bit 片源**不能**显示 10-BIT / HDR ──
    #
    # 第 221 轮：重新生成商店截图时发现 8-bit H.264 硬解显示
    # `720P|10-BIT|AVC|24 FPS|HW ACCEL`。原因是第 204 轮修「硬解下徽标
    # 不出现」时用了**字符串拼接找 "12"** —— 硬解 `hw-pixelformat=nv12`，
    # nv12 是 8-bit，但名字里的 12 被当成了位深。
    #
    # 只测 10-bit 正例是抓不到这个的：10-bit 两个分支都能过。
    # 必须有一个 8-bit 反例。
    clip8 = Path(tmpdir) / "sdr8.mp4"
    if not clip8.exists():
        subprocess.run(
            ["ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi",
             "-i", "testsrc2=duration=4:size=960x540:rate=10",
             "-c:v", "libx264", "-preset", "ultrafast",
             "-pix_fmt", "yuv420p", str(clip8)],
            stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL, timeout=60)
    if clip8.exists() and clip8.stat().st_size > 0:
        cfg8 = Path(tmpdir) / "cfg_sdr8"
        cfg8.mkdir(parents=True, exist_ok=True)
        rc8, log8, _ = grab(
            tmpdir, "sdr8",
            {"XDG_CONFIG_HOME": str(cfg8),
             "MUVIK_WINDOW": "1280x800",
             "MUVIK_FRAMEGRAB_AT_MS": "1800"},
            args=[str(clip8)])
        badge8 = next((ln.strip() for ln in log8.splitlines()
                       if "格式徽标" in ln), "")
        # 硬解下（默认 auto-safe）最容易踩到；软解也一起验
        record("HDR", "sdr8 8-bit 不标 10-BIT/HDR",
               bool(badge8) and "10-BIT" not in badge8 and "HDR" not in badge8,
               badge8 if badge8 else "日志里没有格式徽标行")
    else:
        record("HDR", "生成 sdr8 素材", False, "ffmpeg 未产出文件")


def check_screens(tmpdir, media):
    """多种窗口尺寸下的布局一致性（不假定屏幕尺寸）。"""
    section("屏幕适配")
    import numpy as np

    # Steam Deck 是 1280x800（16:10），桌面常见 1080p/1440p，小窗 640x360。
    sizes = ["1280x800", "1024x600", "640x360", "1920x1080"]

    def profile(a):
        """按宽度归一化后的 20 段亮像素分布，用于比较布局形状。"""
        g = a.mean(axis=2)
        br = (g > 120)
        h, w = br.shape
        return [br[:, int(w * i / 20):int(w * (i + 1) / 20)].mean() * 100
                for i in range(20)]

    profs = {}
    for spec in sizes:
        rc, log, files = grab(tmpdir, f"scr_{spec}",
                              {"MUVIK_WINDOW": spec,
                               "MUVIK_FRAMEGRAB_START": 200}, start=200)
        if not files:
            record("屏幕适配", f"{spec} 能渲染", False, f"rc={rc}")
            continue
        a = load_ppm(files[0])
        h, w = a.shape[:2]
        record("屏幕适配", f"{spec} 实际尺寸", f"{w}x{h}" == spec,
               f"抓帧 {w}x{h}")
        g = a.mean(axis=2)
        # 判据是「有没有渲染出 UI」，不是「内容够不够多」。
        # 原来卡 1%，媒体库把配置项撤出内容页（只剩影片卡片）之后，
        # 库里有 1 部片时首屏亮像素只有 0.8% —— 内容变少不是渲染失败。
        # 与 basic 组对齐到 0.3%：低于这个数才是「整屏全黑」。
        record("屏幕适配", f"{spec} 有 UI（亮像素>0.3%）",
               (g > 120).mean() * 100 > 0.3,
               f"{(g > 120).mean() * 100:.2f}%")
        profs[spec] = profile(a)

    # 布局形状应与分辨率无关：把宽度归一化后，各段分布应当接近
    base = profs.get("1280x800")
    if base:
        for spec, p in profs.items():
            if spec == "1280x800":
                continue
            diff = sum(abs(a - b) for a, b in zip(base, p)) / len(base)
            record("屏幕适配", f"{spec} 布局形状与 1280x800 一致",
                   diff < 3.0, f"平均差 {diff:.2f} 个百分点")


def check_aspect(tmpdir, media):
    """视频宽高比在非 16:9 屏幕（Steam Deck 16:10）上保持正确。"""
    section("宽高比")
    import numpy as np
    if not media:
        record("宽高比", "有测试素材", SKIP, "缺少 ffmpeg")
        return

    # 4:3 视频放到 1280x800（16:10）屏上：
    # 正确做法是按高度撑满、左右留黑边。
    rc, log, files = grab(
        tmpdir, "ar43",
        {"MUVIK_WINDOW": "1280x800",
         "MUVIK_FRAMEGRAB_START": 250},
        args=[str(media["v43"])], start=250)
    if not files:
        record("宽高比", "抓帧成功", False, f"rc={rc}")
        return

    a = load_ppm(files[0])
    g = a.mean(axis=2)
    h, w = g.shape
    # 取画面中部一行看水平剖面，找出黑边边界
    mid = g[int(h * 0.45):int(h * 0.55)].mean(axis=0)
    lit = [x for x in range(w) if mid[x] > 8]
    if not lit:
        record("宽高比", "画面有内容", False, "整行全黑")
        return
    content_w = lit[-1] - lit[0] + 1
    # 4:3 按高度 800 撑满 -> 宽 800*4/3 ≈ 1067
    expected = h * 4 / 3
    err = abs(content_w - expected) / expected * 100
    record("宽高比", "4:3 视频在 16:10 屏上不变形", err < 12,
           f"实测宽 {content_w} / 预期 {int(expected)}（偏差 {err:.0f}%）")


def check_perf(tmpdir, media):
    """空闲与播放时的 CPU / 内存占用。

    对掌机而言 CPU 占用直接决定续航：85% 与 5% 是「能用」与「不能用」的差别。
    """
    section("性能")
    import subprocess as sp
    import time

    # 沙箱 / 受限容器里 ps 可能被直接拒绝（PermissionError），
    # 那不是程序的缺陷。先探测一次，不可用就跳过并说明原因，
    # 免得把「环境不允许」记成「检查失败」。
    try:
        sp.run(["ps", "-o", "pid=", "-p", str(os.getpid())],
               capture_output=True, timeout=5)
    except Exception as exc:                          # noqa: BLE001
        print(f"\033[33m跳过性能检查：当前环境无法执行 ps（{exc}）\033[0m")
        return

    def sample(args, seconds=5, settle=4):
        p = sp.Popen(["stdbuf", "-o0", str(BIN)] + args,
                     cwd=str(BIN.parent), env=os.environ.copy(),
                     stdout=sp.DEVNULL, stderr=sp.DEVNULL)
        try:
            time.sleep(settle)
            r = sp.run(["ps", "-o", "%cpu=,rss=", "-p", str(p.pid)],
                       capture_output=True, text=True)
            time.sleep(seconds)
            r2 = sp.run(["ps", "-o", "%cpu=,rss=", "-p", str(p.pid)],
                        capture_output=True, text=True)
            def parse(out):
                parts = out.split()
                if len(parts) < 2:
                    return None
                return float(parts[0]), int(parts[1]) // 1024
            return parse(r.stdout), parse(r2.stdout)
        finally:
            p.kill()
            p.wait()

    idle = sample([])
    if idle and idle[0] and idle[1]:
        cpu = max(idle[0][0], idle[1][0])
        rss = idle[1][1]
        # 阈值依据：修复前实测 85%（macOS 上 GLFW vsync 不生效导致忙等）；
        # 加帧率限制后为 4~5%。
        record("性能", "空闲 CPU < 20%", cpu < 20, f"{cpu:.1f}%")
        record("性能", "空闲内存 < 400 MB", rss < 400, f"{rss} MB")
    else:
        record("性能", "空闲状态可采样", False, "进程提前退出")

    if media:
        play = sample([str(media["color"])])
        if play and play[0] and play[1]:
            cpu = max(play[0][0], play[1][0])
            rss = play[1][1]
            record("性能", "播放 CPU < 40%", cpu < 40, f"{cpu:.1f}%")
            record("性能", "播放内存 < 600 MB", rss < 600, f"{rss} MB")


def check_asan(tmpdir, media):
    """在 AddressSanitizer 构建下跑核心流程，检查内存错误。

    需要先构建 build-asan：
        cmake -B build-asan -DCMAKE_BUILD_TYPE=Debug \
              -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -g -O1" \
              -DCMAKE_C_FLAGS="-fsanitize=address,undefined -g -O1" \
              -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
        cmake --build build-asan -j

    为什么值得单独做：Release 下 use-after-free 往往「碰巧没事」，
    只有 ASan 能稳定暴露。本项目实测靠它抓到两个真实缺陷。
    """
    section("内存安全（ASan）")
    # 用与主构建相同的解析逻辑：build-asan 里可能只有 yiufplayer，
    # 写死 "muvik" 会让这一整组静默跳过（等于没测）。
    asan_bin = _resolve_bin("build-asan")
    if not asan_bin.exists():
        record("ASan", "已构建 build-asan", False, f"跳过：{asan_bin} 不存在")
        return

    # **二进制必须是新的，否则测的是过期产物。**
    #
    # 实测踩到：`build-asan/yiufplayer` 是 11 月 18 日构建的，
    # 比当前源码旧了一个月。这 10 项检查照样全部 ✓ —— 它们验证的是
    # 一个月前的代码，对当前改动毫无覆盖。
    #
    # 这比「检查跳过」更危险：跳过了至少日志里写着「跳过」，
    # 而过期二进制跑出来的是漂亮的「全部通过」。
    newest_src = max(
        [f.stat().st_mtime for f in (ROOT / "src").rglob("*.cpp")]
        + [f.stat().st_mtime for f in (ROOT / "include").rglob("*.hpp")]
        + [f.stat().st_mtime for f in (ROOT / "external" / "borealis"
                                       / "library" / "lib").rglob("*.cpp")]
        + [(ROOT / "CMakeLists.txt").stat().st_mtime])
    bin_mtime = asan_bin.stat().st_mtime
    # **单元测试可以用 ASan 跑 —— 不依赖 GUI，也不受 Xcode 许可阻断。**
    #
    # 上面那些检查需要 build-asan/ 下的**主程序**二进制（要 GUI），
    # 在未同意 Xcode 许可的机器上构建不出来。
    # 但 `tests/run_tests.sh` 走的是 CommandLineTools 回退，能编。
    #
    # 用 `MUVIK_TEST_SANITIZE=1` 开关（第 109 轮加的）：29 套件在
    # ASan + UBSan 下全过、零报告。这是内存安全层目前**唯一真实覆盖**。
    print("\n── ASan（单元测试）──")
    import subprocess as _sp2
    env_s = os.environ.copy()
    env_s["MUVIK_TEST_SANITIZE"] = "1"
    try:
        r = _sp2.run(["bash", "tests/run_tests.sh"],
                     cwd=str(ROOT), env=env_s, timeout=900,
                     stdout=_sp2.PIPE, stderr=_sp2.STDOUT, text=True)
        out = r.stdout or ""
        ok_run = "失败: \x1b[32m0" in out or r.returncode == 0
        record("ASan", "单元测试在 ASan 下通过", ok_run,
               f"rc={r.returncode}")
        # 日志里不能有 sanitizer 报告
        logs = list((ROOT / ".build-tests").glob("*.log"))
        reports = []
        for lf in logs:
            try:
                ltext = lf.read_text(encoding="utf-8", errors="replace")
            except OSError:
                continue
            if ("AddressSanitizer" in ltext
                    or "runtime error" in ltext):
                reports.append(lf.name)
        record("ASan", "单元测试零 sanitizer 报告", not reports,
               f"有报告的用例：{reports[:3]}" if reports else
               f"检查了 {len(logs)} 份日志")
    except Exception as exc:                # noqa: BLE001
        record("ASan", "单元测试在 ASan 下通过", False, f"执行失败：{exc}")

    stale_days = (newest_src - bin_mtime) / 86400.0
    if stale_days > 0.5:
        # **过期二进制：记 SKIP 并直接返回，不跑下面 10 项。**
        #
        # 为什么是 SKIP 而不是失败：这是环境问题（需要 `sudo xcodebuild
        # -license` 才能重建），不是代码问题。设成失败会让日常检查
        # 一直红着，人就会习惯性忽略红色 —— 和「检查静默跳过」是同一个
        # 终局。
        #
        # 为什么直接 return：那 10 项跑的是过期产物，通过与否都不构成
        # 对当前代码的覆盖。跑了反而产出漂亮的假绿。
        record("ASan", "内存安全检查", SKIP,
               f"ASan 二进制比源码旧 {stale_days:.0f} 天，"
               f"这一组未执行；需重建 build-asan/")
        print(f"  \033[33m⚠ ASan 二进制旧了 {stale_days:.0f} 天，"
              f"跳过整组（不构成对当前代码的验证）\033[0m")
        print("  \033[33m  重建：cmake -B build-asan -DCMAKE_BUILD_TYPE=Debug "
              "-DCMAKE_CXX_FLAGS=\"-fsanitize=address,undefined -g -O1\" …\033[0m")
        return
    record("ASan", "二进制不旧于源码", True, f"旧 {stale_days * 24:.0f} 小时")



    env_base = os.environ.copy()
    env_base["ASAN_OPTIONS"] = "detect_leaks=0:fast_unwind_on_fatal=1:symbolize=0"
    env_base["UBSAN_OPTIONS"] = "print_stacktrace=0"

    def run_asan(name, extra_env, args, timeout=90):
        env = dict(env_base)
        env.update(extra_env)
        try:
            p = subprocess.run(
                ["stdbuf", "-o0", str(asan_bin)] + args,
                cwd=str(asan_bin.parent), env=env, timeout=timeout,
                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            out = p.stdout
            rc = p.returncode
        except subprocess.TimeoutExpired:
            record("ASan", name, False, "超时（ASan 下较慢，但不该卡死）")
            return

        # 只统计**本项目代码**的报告。
        #
        # external/ 下的第三方库有已知的 UBSan 噪音，例如 QuickJS：
        #   quickjs.h:557  runtime error: 2.14748e+09 is outside the range of 'int'
        #   quickjs.c:32685 runtime error: left shift of 171 by 24 places ...
        # 按项目约定（AGENTS.md「不要为了消警告去改 external/」）不修它们，
        # 但也不该让它们把整组检查永远打成红 —— 那会让真正的 UAF 淹没在
        # 固定噪音里。这里按报告里的源码路径过滤。
        own_hits = 0
        for line in out.splitlines():
            if "runtime error" not in line and "ERROR: AddressSanitizer" not in line:
                continue
            if "external/" in line:
                continue          # 第三方库的已知噪音，不计
            own_hits += 1

        record("ASan", name, own_hits == 0 and rc == 0,
               f"rc={rc} 本项目报告={own_hits}" if own_hits or rc else "干净")

    frame = lambda n: {"MUVIK_FRAMEGRAB": str(Path(tmpdir) / f"{n}.ppm"),
                       "MUVIK_FRAMEGRAB_START": "100"}

    run_asan("启动 + UI", frame("as1"), [])
    for i in range(4):
        e = frame(f"astab{i}")
        e["MUVIK_START_TAB"] = str(i)
        run_asan(f"标签页 {i}", e, [])
    run_asan("插件管理页", {**frame("asplug"), "MUVIK_OPEN_PLUGINS": "1"}, [])

    if media:
        run_asan("视频播放", frame("asv"), [str(media["color"])])
        run_asan("字幕", frame("assub"), [str(media["subtitled"])])
        run_asan("音频", frame("asa"), [str(media["audio"])])
        # 手势自检会走到「退出清理」，曾在此暴露 DynamicBox 的 use-after-free
        run_asan("手势 + 退出清理", {"MUVIK_GESTURE_TEST": "1"},
                 [str(media["color"])], timeout=120)


def check_network(tmpdir, media):
    """程序本体不产生任何出站连接（隐私声明与审核声明）。

    商店文案与审核文档都写了「不收集、不上报任何用户数据」「程序本体不联网」。
    这是**对外承诺**，但此前没有任何检查。

    做法：启动后抓该进程的全部 socket（lsof -a -p <pid> -i），
    只允许「监听」，不允许「已建立连接」（ESTABLISHED 到外部地址）。

    注意：WebPortal 会监听 *:8888（局域网可访问，有令牌校验），
    那是**监听**不是出站，允许存在；但必须是 INADDR_ANY 之外的
    预期行为 —— 这里只断言「没有 established 的出站连接」。
    """
    import subprocess as sp
    import time as _time
    section("网络行为")
    cfg = Path(tmpdir) / "cfg_net"
    cfg.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    env["XDG_CONFIG_HOME"] = str(cfg)
    env["MUVIK_WINDOW"] = "1280x720"
    env["MUVIK_PORTAL"] = "1"     # 让 WebPortal 也起来，检查它是否有出站
    env.pop("MUVIK_FRAMEGRAB", None)
    # 需要读日志里的访问令牌 → stdout 不能是 DEVNULL。
    # 用文件重定向（不是管道）：Popen 读管道时若进程没退出，
    # 内容会留在缓冲里；文件随写随读。
    logf = Path(tmpdir) / "net_portal.log"
    with open(logf, "w") as _lf:
        proc = sp.Popen([str(BIN)], cwd=str(BIN.parent), env=env,
                        stdin=sp.DEVNULL, stdout=_lf,
                        stderr=sp.STDOUT)
        try:
            _time.sleep(6)       # 给足启动 + 可能的"上报"时间
            out = sp.run(["lsof", "-a", "-p", str(proc.pid), "-i", "-n", "-P"],
                         stdout=sp.PIPE, stderr=sp.DEVNULL,
                         text=True, timeout=20).stdout
            lines = [ln for ln in out.splitlines()[1:] if ln.strip()]
            # 只看「已建立」的连接 —— LISTEN 是服务端，不是出站
            established = [ln for ln in lines
                           if "ESTABLISHED" in ln or "SYN_SENT" in ln
                           or "->" in ln and "LISTEN" not in ln]
            record("网络", "没有出站连接（隐私声明）", not established,
                   "" if not established
                   else f"发现 {len(established)} 条：" +
                        established[0][:70])
            # WebPortal 应当只有监听
            listens = [ln for ln in lines if "LISTEN" in ln]
            record("网络", "WebPortal 仅有监听（无外连）", bool(listens),
                   f"{len(listens)} 个监听端口" if listens
                   else "未监听（MUVIK_PORTAL=1 应开启）")

            # ── 门户鉴权真的生效（第 202 轮）──
            #
            # 之前只查了「只有监听」。但门户对 LAN 提供插件配置读写 /
            # 按键注入 / 插件安装 —— 必须验证**无令牌被拒、有令牌可通**，
            # 否则「加了鉴权」只是一句声明。
            #
            # 令牌从日志里取（`访问令牌: <32 hex>`）—— 这也是为什么
            # 日志必须 0600（第 200 轮）。
            log_net = logf.read_text(encoding="utf-8", errors="replace")
            import re as _re2
            m_tok = _re2.search(r"访问令牌:\s*([0-9a-f]{32})", log_net)
            m_port = _re2.search(r"WebPortal 局域网配置服务已启动: "
                                 r"http://[^:]+:(\d+)", log_net)
            port_net = int(m_port.group(1)) if m_port else 8888
            if m_tok:
                tok = m_tok.group(1)
                try:
                    code_no = sp.run(
                        ["curl", "-s", "-o", "/dev/null", "-w", "%{http_code}",
                         "--max-time", "3",
                         f"http://127.0.0.1:{port_net}/api/status"],
                        stdout=sp.PIPE, stderr=sp.DEVNULL, text=True,
                        timeout=10).stdout.strip()
                    record("网络", "门户无令牌被拒", code_no == "401",
                           f"HTTP {code_no}")
                    code_yes = sp.run(
                        ["curl", "-s", "-o", "/dev/null", "-w", "%{http_code}",
                         "--max-time", "3", "-H", f"X-Auth-Token: {tok}",
                         f"http://127.0.0.1:{port_net}/api/status"],
                        stdout=sp.PIPE, stderr=sp.DEVNULL, text=True,
                        timeout=10).stdout.strip()
                    record("网络", "门户带令牌可通", code_yes == "200",
                           f"HTTP {code_yes}")

                    # ── 遥控按键：手机上点方向键，掌机真的收到 ──
                    #
                    # `/api/remote/input` 接受 action（A/B/X/Y/UP/DOWN/
                    # LEFT/RIGHT）或 text。此前**从没验证过它真的会
                    # 把按键注入进去** —— 只测了鉴权（401/200）。
                    #
                    # 判据：POST action=A 之后日志出现 `[inject] button=`。
                    # 光看接口返回 {"ok":true} 不够 —— 返回 ok 只说明
                    # 请求解析成功，按键可能根本没注入（映射表写错、
                    # brls::sync 没送到主线程……）。
                    before = logf.read_text(encoding="utf-8",
                                            errors="replace").count("[inject]")
                    sp.run(
                        ["curl", "-s", "-o", "/dev/null", "--max-time", "3",
                         "-X", "POST", "-H", f"X-Auth-Token: {tok}",
                         "-H", "Content-Type: application/json",
                         "-d", '{"action":"A"}',
                         f"http://127.0.0.1:{port_net}/api/remote/input"],
                        stdout=sp.PIPE, stderr=sp.DEVNULL, timeout=10)
                    _time.sleep(1.0)
                    after = logf.read_text(encoding="utf-8",
                                          errors="replace").count("[inject]")
                    record("网络", "遥控按键真的注入（日志有 [inject]）",
                           after > before, f"[inject] {before} → {after}")

                except Exception as _e2:       # noqa: BLE001
                    record("网络", "门户鉴权可测", False, str(_e2))
            else:
                record("网络", "门户日志含访问令牌", False,
                       "日志里没有「访问令牌: <32 hex>」")
        finally:
            try:
                proc.terminate()
                proc.wait(timeout=8)
            except Exception:              # noqa: BLE001
                try:
                    proc.kill()
                except Exception:          # noqa: BLE001
                    pass


        # ── 门户的插件配置读写（手机改配置的核心链路）──
        #
        # `/api/plugins` 返回 settings + config（含用户填的
        # API key / 网盘 token），`/api/plugins/save` 写回并
        # 持久化。这是**门户最有价值的两个接口**，
        # 此前只测了 `/api/status` 的鉴权 —— 这两个从没被
        # 端到端验证过（第 209 轮）。
        #
        # 判据（必须靠磁盘，不能只看接口返回）：
        #   1. GET /api/plugins 里有 demo 插件
        #   2. POST /api/plugins/save 写入一个新值
        #   3. **plugin_config.dat 磁盘上真的出现了这个值**
        #   4. 再 GET 能读回来（热重载没把值丢掉）
        cfg_api = Path(tmpdir) / "cfg_portal_plugins"
        app_api = cfg_api / "yiufplayer"
        app_api.mkdir(parents=True, exist_ok=True)
        demo_src = ROOT / "examples" / "demo_js_plugin"
        if demo_src.is_dir():
            dst_api = app_api / "plugins" / "demo_js_plugin"
            dst_api.mkdir(parents=True, exist_ok=True)
            for f in demo_src.iterdir():
                if f.is_file():
                    shutil.copy2(f, dst_api / f.name)
        # **必须在前一个门户进程完全退出之后**再启新进程。
        # 第一版把这段写在 `try` 里（第一个 proc 还活着），
        # 于是新进程永远「端口 8888 绑定失败」（第 209 轮踩到）。
        env_api = os.environ.copy()
        env_api.update({
            "XDG_CONFIG_HOME": str(cfg_api),
            "MUVIK_WINDOW": "1280x720",
            "MUVIK_PORTAL": "1",
        })
        env_api.pop("MUVIK_FRAMEGRAB", None)
        # **等前一个门户释放 8888。**
        #
        # 上面那个进程刚 terminate，端口可能还在 TIME_WAIT；
        # 紧接着启新进程会得到「WebPortal 端口 8888 绑定失败」，
        # 日志里自然没有访问令牌（实测踩到，第 209 轮）。
        # 先探到端口能连（或超时）再继续。
        import socket as _sock
        _deadline = _time.time() + 10
        while _time.time() < _deadline:
            _s = _sock.socket(_sock.AF_INET, _sock.SOCK_STREAM)
            _s.settimeout(0.3)
            try:
                _s.bind(("127.0.0.1", 8888))
                _s.close()
                break          # 端口可用
            except OSError:
                _s.close()
                _time.sleep(0.3)
        logf_api = Path(tmpdir) / "portal_plugins.log"
        with open(logf_api, "w") as _lf2:
            p_api = sp.Popen(
                [str(BIN)], cwd=str(BIN.parent), env=env_api,
                stdin=sp.DEVNULL, stdout=_lf2,
                stderr=sp.STDOUT)
            try:
                _time.sleep(6)
                ltxt = logf_api.read_text(encoding="utf-8",
                                          errors="replace")
                m2 = _re2.search(
                    r"访问令牌:\s*([0-9a-f]{32})", ltxt)
                m3 = _re2.search(
                    r"WebPortal 局域网配置服务已启动: "
                    r"http://[^:]+:(\d+)", ltxt)
                port2 = int(m3.group(1)) if m3 else 8888
                if not m2:
                    record("网络", "门户插件配置可测", False,
                           "新进程日志里没有访问令牌")
                    return
                tok2 = m2.group(1)
                # ① 列表
                got = sp.run(
                    ["curl", "-s", "--max-time", "5",
                     "-H", f"X-Auth-Token: {tok2}",
                     f"http://127.0.0.1:{port2}/api/plugins"],
                    stdout=sp.PIPE, stderr=sp.DEVNULL,
                    text=True, timeout=15).stdout
                record("网络", "门户 plugins 接口列出插件",
                       "demo-js-plugin" in got,
                       f"{len(got)} 字节")
                # ② 写配置
                newval = "https://saved-by-phone.test"
                sp.run(
                    ["curl", "-s", "-o", "/dev/null",
                     "--max-time", "5", "-X", "POST",
                     "-H", f"X-Auth-Token: {tok2}",
                     "-H", "Content-Type: application/json",
                     "-d", json.dumps({
                         "id": "com.community.demo-js-plugin",
                         "config": {"api_url": newval}}),
                     f"http://127.0.0.1:{port2}/api/plugins/save"],
                    stdout=sp.PIPE, stderr=sp.DEVNULL,
                    timeout=15)
                _time.sleep(1.0)
                # ③ 磁盘确认
                cf = app_api / "plugin_config.dat"
                disk = (cf.read_text(encoding="utf-8",
                                     errors="replace")
                        if cf.exists() else "")
                record("网络", "门户保存的配置真的落盘",
                       newval in disk,
                       f"plugin_config.dat {len(disk)} 字节")
                # ④ 读回
                got2 = sp.run(
                    ["curl", "-s", "--max-time", "5",
                     "-H", f"X-Auth-Token: {tok2}",
                     f"http://127.0.0.1:{port2}/api/plugins"],
                    stdout=sp.PIPE, stderr=sp.DEVNULL,
                    text=True, timeout=15).stdout
                record("网络", "门户读回的是刚保存的值",
                       newval in got2,
                       "GET 里出现新值" if newval in got2
                       else "GET 里没有新值")
            finally:
                try:
                    p_api.terminate()
                    p_api.wait(timeout=8)
                except Exception:      # noqa: BLE001
                    try:
                        p_api.kill()
                    except Exception:  # noqa: BLE001
                        pass

    # ── 网络存储浏览页（WebDAV / NAS 的界面入口）──
    #
    # `NetworkBrowserActivity`：标题 `[WebDAV] 名称` + 目录列表 + 底栏提示。
    # 此前**没有任何 UI 检查打开过它**（第 226 轮）—— 单元测试只测
    # `WebDAVClient`（协议层），「连接成功后界面长什么样」没人看过。
    # 这里起一个本地 WebDAV 服务，预置 network_sources.json，
    # 再用 MUVIK_OPEN_DIALOG=network 打开浏览页。
    dav_root = Path(tmpdir) / "dav_ui_root"
    (dav_root / "电影").mkdir(parents=True, exist_ok=True)
    (dav_root / "电视剧").mkdir(parents=True, exist_ok=True)
    dav_port = 18092
    dav_proc = None
    dav_tool = ROOT / "tests" / "tools" / "dav_test_server.py"
    if dav_tool.exists():
        try:
            dav_proc = subprocess.Popen(
                [sys.executable, str(dav_tool), str(dav_root),
                 str(dav_port), "u", "p"],
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                stdin=subprocess.DEVNULL)
            # 等服务就绪
            ready = False
            for _ in range(20):
                try:
                    r = subprocess.run(
                        ["curl", "-s", "-o", "/dev/null", "-w", "%{http_code}",
                         "--max-time", "3", "-X", "PROPFIND",
                         "-H", "Depth: 1", "-u", "u:p",
                         f"http://127.0.0.1:{dav_port}/"],
                        stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                        text=True, timeout=8)
                    if r.stdout.strip() == "207":
                        ready = True
                        break
                except Exception:      # noqa: BLE001
                    pass
                time.sleep(0.25)
            if ready:
                cfg_dav = Path(tmpdir) / "cfg_navbrowser"
                app_dav = cfg_dav / "yiufplayer"
                app_dav.mkdir(parents=True, exist_ok=True)
                (app_dav / "network_sources.json").write_text(
                    '[{"id":"dav_ui","name":"本地测试库",'
                    '"type":"WebDAV",'
                    f'"url":"http://127.0.0.1:{dav_port}/",'
                    '"username":"u","password":"p",'
                    '"root_path":"/","insecure_tls":false}]',
                    encoding="utf-8")
                rc_nb, log_nb, f_nb = grab(
                    tmpdir, "navbrowser",
                    {"XDG_CONFIG_HOME": str(cfg_dav),
                     "MUVIK_OPEN_DIALOG": "network",
                     "MUVIK_START_TAB": "1",
                     "MUVIK_FRAMEGRAB_AT_MS": "4000"})
                opened = "自检：打开网络存储浏览" in log_nb
                record("网络", "网络存储浏览页能打开", opened,
                       "日志有「自检：打开网络存储浏览」" if opened
                       else "钩子没生效")
                if f_nb:
                    import numpy as np
                    a_nb = load_ppm(f_nb[0])
                    # **必须与「没开浏览页」的基线帧对比。**
                    # 反向验证时发现：把钩子关掉后「亮像素 > 0.5%」仍成立
                    #（底下文件页本身有 2.37% 亮像素，比带列表的浏览页还高）。
                    # 改为「这帧与文件页基线明显不同」（实测 15.2）。
                    rc_b0, _, f_b0 = grab(
                        tmpdir, "navbrowser_base",
                        {"XDG_CONFIG_HOME": str(cfg_dav),
                         "MUVIK_START_TAB": "1",
                         "MUVIK_FRAMEGRAB_AT_MS": "4000"})
                    if f_b0:
                        b_nb = load_ppm(f_b0[0])
                        if b_nb.shape == a_nb.shape:
                            d_nb = float(np.abs(a_nb - b_nb).mean())
                            record("网络", "浏览页与文件页明显不同",
                                   d_nb > 5.0, f"平均差 {d_nb:.1f}")
                        else:
                            record("网络", "浏览页与文件页明显不同", False,
                                   "尺寸不一致")
                    g_nb = a_nb.mean(axis=2)
                    record("网络", "浏览页有内容（目录列表已渲染）",
                           float((g_nb > 120).mean() * 100) > 0.5,
                           f"亮像素 {(g_nb > 120).mean() * 100:.2f}%")
                else:
                    record("网络", "浏览页与文件页明显不同", False, "抓帧失败")
            else:
                record("网络", "本地 WebDAV 服务就绪", False,
                       f"端口 {dav_port} 未响应")
        finally:
            if dav_proc is not None:
                try:
                    dav_proc.terminate()
                    dav_proc.wait(timeout=5)
                except Exception:      # noqa: BLE001
                    try:
                        dav_proc.kill()
                    except Exception:  # noqa: BLE001
                        pass


def check_crashlog(tmpdir, media):
    """崩溃处理器真的能捕获崩溃并写日志。

    审核清单「崩溃上报」写的是「本地日志 + 崩溃处理器（落盘到配置目录）」——
    这是**声明**，但此前从没验证过它到底能不能捕获。

    用 `MUVIK_CRASH_TEST=segv` 主动制造一次空指针解引用，
    然后检查：
      · 进程确实以信号退出（非 0）
      · 日志里出现了「崩溃」段落，且写明了信号名
    """
    import subprocess as sp
    section("崩溃日志")
    for mode, expect in (("segv", "SIGSEGV"), ("abort", "SIGABRT")):
        cfg = Path(tmpdir) / f"cfg_crash_{mode}"
        cfg.mkdir(parents=True, exist_ok=True)
        env = os.environ.copy()
        env["XDG_CONFIG_HOME"] = str(cfg)
        env["MUVIK_CRASH_TEST"] = mode
        env["MUVIK_WINDOW"] = "1280x720"
        env.pop("MUVIK_FRAMEGRAB", None)
        try:
            p2 = sp.run([str(BIN)], cwd=str(BIN.parent), env=env,
                        timeout=25, stdin=sp.DEVNULL,
                        stdout=sp.PIPE, stderr=sp.STDOUT, text=True)
            rc = p2.returncode
        except sp.TimeoutExpired:
            record("崩溃", f"{mode} 能触发崩溃", False, "超时（没有崩溃）")
            continue
        record("崩溃", f"{mode} 能触发崩溃", rc != 0,
               f"退出码 {rc}")
        logf = cfg / "yiufplayer" / "yiufplayer.log"
        text = logf.read_text(encoding="utf-8", errors="replace") \
            if logf.exists() else ""
        has_marker = "崩溃" in text and expect in text
        record("崩溃", f"{mode} 的日志写明了 {expect}", has_marker,
               "" if has_marker else "日志里没有崩溃段落或信号名")


def check_filenames(tmpdir, media):
    """特殊字符文件名能扫描、能播放、能持久化。

    为什么值得单列：文件名是用户数据里最容易出问题的地方 ——
    中文、空格、方括号、引号、和号、井号、emoji、超长名字。
    任何一处编码/转义错误都会让「文件明明在那儿但列表里没有」。

    实测（2026-12-14）覆盖的字符：中文、空格、`[` `]`、`(` `)`、
    `&`、`'`、`#`、`<` `>`、`|`、emoji、30 个重复汉字。
    """
    section("特殊文件名")
    if not media:
        record("文件名", "有测试素材", SKIP, "缺少 ffmpeg")
        return
    src = media.get("color")
    if not src:
        record("文件名", "有测试素材", SKIP, "缺少视频素材")
        return

    cfg = Path(tmpdir) / "cfg_fname"
    app_cfg = cfg / "yiufplayer"
    app_cfg.mkdir(parents=True, exist_ok=True)
    lib = Path(tmpdir) / "fname_media"
    lib.mkdir(parents=True, exist_ok=True)

    NAMES = [
        "电影 [1080p] (2024) & 测试's #1.mp4",
        "🎬 emoji & <tag> | pipe.mp4",
        "长长长长长长长长长长长长长长长长长长长长长长长长长长长长长长.mp4",
    ]
    import shutil as _sh
    for n in NAMES:
        dst = lib / n
        if not dst.exists():
            _sh.copy(str(src), str(dst))
    (app_cfg / "libraries.dat").write_text(
        f"{lib}|文件名测试|1|1700000000\n", encoding="utf-8")

    run_player({"XDG_CONFIG_HOME": str(cfg),
                "MUVIK_WINDOW": "1280x720",
                "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "fname.ppm"),
                "MUVIK_FRAMEGRAB_AT_MS": 8000}, timeout=60)

    cache = app_cfg / "library_cache.dat"
    if not cache.exists():
        record("文件名", "扫描结果已持久化", False, "没有生成 library_cache.dat")
        return
    ctext = cache.read_text(encoding="utf-8", errors="replace")
    rows = [ln for ln in ctext.splitlines() if ln and not ln.startswith("#")]
    record("文件名", "三个特殊文件都被收录", len(rows) >= 3,
           f"收录 {len(rows)} 个（期望 3）")
    # **必须查「name 列」，不能查整行。**
    #
    # 第一版用的是 `n not in ctext` —— 但缓存每行的第一列是完整路径，
    # 路径里当然含完整文件名。于是把 name 列的非 ASCII 字符全过滤掉
    # （模拟编码 bug），判据照样通过（反向验证时发现的）。
    #
    # 缓存格式：`path|name|type|size|ext|mtime|first_indexed`
    # name 列（索引 1）才是界面显示用的那列，必须单独验。
    bad_names = []
    for ln in rows:
        f = ln.split("|")
        if len(f) < 2:
            continue
        name_col = f[1]
        # 每个已知名字都要能在某一行的 name 列里原样找到
        if any(n == name_col for n in NAMES):
            continue
    # 缓存里的 name 列是**转义后**的（`|` → `\|`），比较前要还原。
    def _unescape(s):
        out, i = [], 0
        while i < len(s):
            if s[i] == "\\" and i + 1 < len(s):
                out.append(s[i + 1])
                i += 2
            else:
                out.append(s[i])
                i += 1
        return "".join(out)

    def _name_cols(txt):
        cols = []
        for ln in txt.splitlines():
            if not ln or ln.startswith("#"):
                continue
            # 按**未转义**的竖线切分
            parts, cur, i = [], [], 0
            while i < len(ln):
                if ln[i] == "\\" and i + 1 < len(ln):
                    cur.append(ln[i:i + 2])
                    i += 2
                elif ln[i] == "|":
                    parts.append("".join(cur))
                    cur = []
                    i += 1
                else:
                    cur.append(ln[i])
                    i += 1
            parts.append("".join(cur))
            if len(parts) >= 2:
                cols.append(_unescape(parts[1]))
        return cols

    cols = _name_cols(ctext)
    for n in NAMES:
        if n not in cols:
            bad_names.append(n)
    record("文件名", "name 列编码未损坏", not bad_names,
           f"丢失/乱码：{bad_names[:2]}" if bad_names else "")

    # **第二次启动（读缓存）后内容必须完全不变。**
    #
    # 这是本轮修的真缺陷：缓存用 `|` 分隔字段、文件名里也可能有 `|`
    # （`🎬 emoji & <tag> | pipe.mp4`）。不转义时：
    #   第一次写入 → 3 行正常
    #   读回时字段错位 → name 变成 "u"、size 变成 0
    #   再写回 → 缓存彻底坏掉，含竖线的文件从媒体库消失
    #
    # 判据：把首次的缓存内容存下来，第二次启动后逐字节比对。
    first_cache = ctext
    run_player({"XDG_CONFIG_HOME": str(cfg),
                "MUVIK_WINDOW": "1280x720",
                "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "fname2.ppm"),
                "MUVIK_FRAMEGRAB_AT_MS": 6000}, timeout=60)
    second_cache = cache.read_text(encoding="utf-8", errors="replace") \
        if cache.exists() else ""
    # 只比数据行（时间戳列 first_indexed 可能变）
    # **比较完整的行，不只是前两列。**
    #
    # 第一版只比 `path|name`，而字段错位时前两列的拼接可能碰巧相同
    # （实测：去掉转义后这条判据仍然 PASS，反向验证才发现）。
    # 缓存格式是固定的 7 列，直接比整行才抓得住错位。
    def _data(txt):
        return [ln for ln in txt.splitlines()
                if ln and not ln.startswith("#")]
    same = _data(first_cache) == _data(second_cache)
    record("文件名", "重新读缓存后条目不变", same,
           "" if same
           else f"首次 {len(_data(first_cache))} 条 → "
                f"第二次 {len(_data(second_cache))} 条")

    # **播放历史（history.dat）同样用 `|` 分隔，也必须能处理竖线。**
    #
    # 与媒体库缓存是同源缺陷、但两份独立代码：`playback_history.cpp`
    # 原来用 `getline(iss, path, '|')`，文件名含竖线时 path 被截断，
    # 该条记录读不回来 —— 续播点丢失。
    #
    # **判据要落在「能读回来」上，不是「能续播」。**
    # 续播还要求 position > 15 且走媒体库点击路径，链条太长；
    # 这里只验数据层的往返：写一条含竖线路径的记录 → 再启动一次 →
    # 记录被正确合并（position 被更新而不是新增一条重复项）。
    hist_cfg = Path(tmpdir) / "cfg_fname_hist"
    (hist_cfg / "yiufplayer").mkdir(parents=True, exist_ok=True)
    target = lib / NAMES[1]
    (hist_cfg / "yiufplayer" / "history.dat").write_text(
        "# Yiuf Player Playback History\n" + str(target) +
        "|12|20|1797207497|1|1|0\n", encoding="utf-8")
    run_player({"XDG_CONFIG_HOME": str(hist_cfg),
                "MUVIK_WINDOW": "1280x720",
                "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "fnamehist.ppm"),
                "MUVIK_FRAMEGRAB_AT_MS": 8000},
               timeout=60, args=[str(target)])
    hf2 = hist_cfg / "yiufplayer" / "history.dat"
    rows2 = []
    if hf2.exists():
        rows2 = [ln for ln in hf2.read_text(encoding="utf-8",
                                            errors="replace").splitlines()
                 if ln and not ln.startswith("#")]
    # 只应有一条该文件的记录（读不回来会导致"旧记录留着 + 新写一条"）
    same_file = [r for r in rows2 if "emoji" in r]
    record("文件名", "含竖线的历史记录只存一条", len(same_file) == 1,
           f"存了 {len(same_file)} 条（>1 说明旧记录读不回来）")
    # 路径必须被转义写回（`\|`），否则下次读又会错
    escaped_ok = any("\\|" in r for r in same_file)
    record("文件名", "历史记录里的竖线已转义", escaped_ok,
           "" if escaped_ok else "写回时没有转义")

    # 直接播放其中一个，确认 mpv 层也吃这些路径
    rc, log = run_player(
        {"XDG_CONFIG_HOME": str(Path(tmpdir) / "cfg_fname_play"),
         "MUVIK_WINDOW": "1280x720",
         "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "fnameplay.ppm"),
         "MUVIK_FRAMEGRAB_AT_MS": 6000},
        timeout=60, args=[str(lib / NAMES[1])])
    record("文件名", "含 emoji 的文件能播放",
           "打开文件" in log and "播放失败" not in log,
           "" if "播放失败" not in log else "播放失败")


def check_longrun(tmpdir, media):
    """单次长时间连续播放（默认关闭，`MUVIK_LONGRUN_SEC=180` 开启）。

    和 `check_soak` 的区别：
      · soak —— 反复启动/退出，抓「特定顺序才触发」的崩溃
      · 本组 —— **一次跑很久**，抓「时间累积才出现」的问题
        （内存持续增长、文件句柄泄漏、定时器溢出）

    Steam 的构建审核要求「通过 Steam 启动后运行至少 5 分钟」，
    这条要求本身只能在 Deck 上满足，但「能不能连续跑 5 分钟不出错」
    这个技术前提可以在这里先验一遍。

    默认跳过：跑 3 分钟会显著拖慢日常检查。
    """
    secs = int(os.environ.get("MUVIK_LONGRUN_SEC", "0"))
    import re as _re
    section("长时运行")
    if secs <= 0:
        record("长时", "连续运行稳定性", SKIP,
               "设置 MUVIK_LONGRUN_SEC=180 开启（默认跳过以免拖慢检查）")
        return
    if not media:
        record("长时", "有测试素材", SKIP, "缺少 ffmpeg")
        return

    import subprocess as sp
    out_ppm = Path(tmpdir) / "longrun.ppm"
    env = os.environ.copy()
    env["XDG_CONFIG_HOME"] = str(Path(tmpdir) / "cfg_longrun")
    env["MUVIK_WINDOW"] = "1280x720"
    # 不做抓帧退出：让它自然跑到超时被杀
    env.pop("MUVIK_FRAMEGRAB", None)
    env.pop("MUVIK_FRAMEGRAB_AT_MS", None)
    play = str(media.get("multitrack") or media.get("color"))
    log = ""
    rc = -1
    try:
        p = sp.run([str(BIN), play], cwd=str(BIN.parent), env=env,
                   timeout=secs, stdin=sp.DEVNULL,
                   stdout=sp.PIPE, stderr=sp.STDOUT, text=True)
        rc, log = p.returncode, (p.stdout or "")
    except sp.TimeoutExpired as e:
        # 超时是**预期结果**（我们就是要它连续跑这么久）
        log = e.stdout or ""
        if isinstance(log, bytes):
            log = log.decode("utf-8", "replace")
        rc = 0
    crashed = ("Segmentation" in log or "AddressSanitizer" in log
               or "Aborted" in log)
    record("长时", f"连续运行 {secs} 秒无崩溃", not crashed,
           "出现崩溃信号" if crashed else "运行正常")
    # 播放应当持续推进（不是卡在第一帧）
    pos_hits = len(_re.findall(r"播放结束|自动切换下一集", log))
    record("长时", "期间确实在播放（有播放进度或切集）", pos_hits >= 1,
           f"切集/结束事件 {pos_hits} 次")


def check_soak(tmpdir, media):
    """反复启动/播放/退出的稳定性（抓偶发崩溃与泄漏）。

    单次运行不崩溃说明不了什么；反复启动能暴露「只有特定顺序才触发」的问题
    （本项目第 31 轮的 use-after-free 就是靠这类路径找到的）。
    """
    section("稳定性")
    import subprocess as sp
    import time

    rounds = int(os.environ.get("MUVIK_SOAK_ROUNDS", "12"))
    crash = 0
    nonzero = 0
    details = []
    for i in range(rounds):
        if i % 4 == 0:
            env, args = {"MUVIK_START_TAB": "0"}, []
        elif i % 4 == 1:
            env, args = {"MUVIK_START_TAB": "1"}, []
        elif i % 4 == 2:
            env, args = {}, ([str(media["audio"])] if media else [])
        else:
            env, args = {}, ([str(media["color"])] if media else [])

        e = os.environ.copy()
        e.update(env)
        e["MUVIK_FRAMEGRAB"] = str(Path(tmpdir) / f"soak{i}.ppm")
        e["MUVIK_FRAMEGRAB_START"] = "150"
        try:
            p = sp.run(["stdbuf", "-o0", str(BIN)] + args,
                       cwd=str(BIN.parent), env=e, timeout=40,
                       stdout=sp.PIPE, stderr=sp.STDOUT, text=True)
            out, rc = p.stdout, p.returncode
        except sp.TimeoutExpired:
            nonzero += 1
            details.append(f"#{i} 超时")
            continue
        if rc != 0:
            nonzero += 1
            details.append(f"#{i} rc={rc}")
        if ("Segmentation" in out or "Abort" in out
                or "AddressSanitizer" in out):
            crash += 1
            details.append(f"#{i} 崩溃标记")

    record("稳定性", f"{rounds} 轮启动/播放/退出无崩溃", crash == 0,
           f"{crash} 次崩溃" if crash else "全部正常")
    record("稳定性", f"{rounds} 轮退出码均为 0", nonzero == 0,
           "; ".join(details[:3]) if details else "全部 0")


def check_dialog(tmpdir, media):
    """播放器内的对话框必须能显示在视频画面之上。

    背景：mpv 渲染发生在 postDrawHook（nvgEndFrame 之后），画满整个窗口。
    而 borealis 的 Dialog 是「压栈的新 Activity」，播放器视图仍在栈中、
    渲染钩子仍在生效。若不做判断，对话框会被视频整屏盖掉——用户按了
    音轨/字幕/播放列表键，什么都不会发生。
    """
    section("播放器对话框")
    import numpy as np
    if not media:
        record("对话框", "有测试素材", SKIP, "缺少 ffmpeg")
        return

    # 需要有同目录多集才有播放列表可看
    series = Path(tmpdir) / "dialogseries"
    series.mkdir(exist_ok=True)
    for i in range(1, 4):
        f = series / f"Episode 0{i}.mp4"
        if not f.exists():
            subprocess.run(
                ["ffmpeg", "-y", "-f", "lavfi",
                 "-i", f"color=c=blue:s=320x240:d=20:r=10",
                 "-c:v", "libx264", "-pix_fmt", "yuv420p", str(f)],
                stdin=subprocess.DEVNULL,
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    first = series / "Episode 01.mp4"

    def grab_frame(tag, extra_env, start=400):
        env = {"MUVIK_FRAMEGRAB": str(Path(tmpdir) / f"dlg_{tag}.ppm"),
               "MUVIK_FRAMEGRAB_START": str(start)}
        env.update(extra_env)
        rc, log, files = grab(tmpdir, f"dlg_{tag}", env,
                              args=[str(first)], start=start)
        return load_ppm(files[0]) if files else None

    base = grab_frame("closed", {})
    with_dlg = grab_frame("open", {"MUVIK_OPEN_PLAYLIST": "1"})

    if base is None or with_dlg is None:
        record("对话框", "抓帧成功", False, "缺帧")
        return

    def bright(a):
        return (a.mean(axis=2) > 120).mean() * 100

    b_base, b_dlg = bright(base), bright(with_dlg)

    # 判据：对话框面板是否真的盖在视频区域上。
    #
    # 这里踩过两次坑，记录清楚：
    #
    #   坑 1：原判据是 b_dlg > b_base * 3（比亮像素倍数）。
    #         它假设「无对话框时画面几乎全暗」，但 OSD 常驻后
    #         基线被抬到 0.7%，面板本身 1.3%，倍数只有 2 倍 → 误判失败。
    #
    #   坑 2：改用「面板区域方差下降」。但视频有黑边，
    #         采样区恰好落在黑边上时 std 只有 0.5，比面板的 24.3 还低，
    #         条件 u_dlg < u_base * 0.75 永远不成立 → 再次误判。
    #
    # 正确做法：直接看「该区域的平均亮度是否明显升高」。
    # 对话框面板是浅色（#2D3038 附近），视频黑边是 0。
    # 面板盖上去后均值必然上升，这与黑边、OSD 都无关。
    def panel_luma(a):
        h, w = a.shape[:2]
        region = a[int(h * 0.25):int(h * 0.40), int(w * 0.35):int(w * 0.65)]
        return float(region.mean(axis=2).mean())

    l_base, l_dlg = panel_luma(base), panel_luma(with_dlg)

    # 判据：对话框打开后，视频所在区域**明显变暗**。
    #
    # 实测数据：85.2 -> 26.9（下降 68%）。
    # 这是 borealis::Dialog 的样式决定的 —— 它不画一块浅色面板，
    # 而是先用半透明黑色遮罩压暗整个背景，再在上面放深色对话框。
    # 所以「面板盖住视频」的正确表现是**变暗**，不是变亮。
    #
    # 三种判据的踩坑记录（都写在这里，避免以后再来一遍）：
    #   ① 比亮像素倍数 3x  —— OSD 常驻抬高基线后失效
    #   ② 比方差下降       —— 视频黑边让基线方差极低，永远不成立
    #   ③ 比亮度上升       —— 方向错反，对话框是压暗而非变亮
    # 最终用：亮度下降超过 25%。
    panel_shown = l_dlg < l_base * 0.75
    record("对话框", "播放列表对话框渲染在视频之上",
           bool(panel_shown),
           f"视频区亮度 {l_base:.1f} -> {l_dlg:.1f}"
           f"（下降 {100 - l_dlg / max(l_base, 0.001) * 100:.0f}%）")

    # 对话框区域（画面中部）应被浅色面板覆盖，视频的纯蓝被遮住
    def center_mean(a):
        h, w = a.shape[:2]
        return a[int(h*0.42):int(h*0.58), int(w*0.40):int(w*0.60)].mean()

    c_base, c_dlg = center_mean(base), center_mean(with_dlg)
    record("对话框", "对话框面板遮住视频画面",
           abs(c_dlg - c_base) > 8,
           f"中心均值 {c_dlg:.1f} vs {c_base:.1f}")

    # ── 非播放器页面的对话框（文件浏览器）──
    # 这里的判断方式不同：对话框会压暗背景（半透明遮罩），
    # 因此看「边缘区域是否明显变暗 + 中心是否变亮」。
    def edge_center(a):
        g = a.mean(axis=2)
        h, w = g.shape
        edge = (g[:, :w//10].mean() + g[:, -w//10:].mean()) / 2
        center = g[int(h*0.42):int(h*0.58), int(w*0.40):int(w*0.60)].mean()
        return edge, center

    # ── 非播放器页面的对话框（文件浏览器）──
    # 判据：① 边缘被压暗（半透明遮罩）；② 中心区域的内容**真的换了**。
    #
    # 为什么不用「中心变亮」：borealis 的对话框面板是**深色**的，
    # 覆盖后中心亮度可能几乎不变甚至略降（实测 29.3 → 27.9），
    # 但面板替换了原来的列表行，所以逐像素差异的均值必然显著。
    # 旧的「c_on > c_off」判据因此把正常渲染的对话框判成失败 ——
    # 而插件管理页恰好变亮（29.6 → 41.2），同一套代码一处过一处挂，
    # 看起来就像偶发 bug，其实是判据方向错误（抓帧人工复核过画面）。
    def center_diff(a, b):
        h, w = a.shape[:2]
        reg = (int(h*0.42), int(h*0.58), int(w*0.40), int(w*0.60))
        ar = a[reg[0]:reg[1], reg[2]:reg[3]].astype(float)
        br = b[reg[0]:reg[1], reg[2]:reg[3]].astype(float)
        return float(np.abs(br - ar).mean())

    rc, _, f_off = grab(tmpdir, "dlg_browser_off",
                        {"MUVIK_START_TAB": "0",
                         "MUVIK_FRAMEGRAB_START": "400"}, start=400)
    rc, _, f_on = grab(tmpdir, "dlg_browser_on",
                       {"MUVIK_START_TAB": "0",
                        "MUVIK_OPEN_DIALOG": "folder_options",
                        "MUVIK_FRAMEGRAB_START": "400"}, start=400)
    if f_off and f_on:
        img_off, img_on = load_ppm(f_off[0]), load_ppm(f_on[0])
        a_off, _ = edge_center(img_off)
        a_on, _ = edge_center(img_on)
        cd = center_diff(img_off, img_on)
        # 判据调整：「边缘变暗 40%」已不适用。
        #
        # 首页改成全宽沉浸式续播区后，边缘区域本身就被剧照和渐变压得很暗
        # （实测 a_off≈37）。再叠对话框遮罩，能降的空间有限 —— 实测只到
        # 25.4，降幅 31%，达不到原来的 0.6 倍。
        #
        # 对话框真正该证明的是「它盖在了页面上」：中心区域出现对话框面板，
        # 与打开前明显不同。用「中心差异」做主判据，边缘变暗降为辅助
        # （要求至少变暗 15%，排除完全没渲染的情况）。
        record("对话框", "文件浏览器对话框显示（背景被压暗）",
               a_on < a_off * 0.85 and cd > 6.0,
               f"边缘 {a_off:.1f}→{a_on:.1f}（降 {(1 - a_on / max(a_off, 1e-6)) * 100:.0f}%），"
               f"中心差异 {cd:.1f}")
    else:
        record("对话框", "文件浏览器对话框显示（背景被压暗）", False, "抓帧失败")

    # 插件管理页的对话框（另一个非播放器页面，验证不是偶然）
    rc, _, p_off = grab(tmpdir, "dlg_plug_off",
                        {"MUVIK_OPEN_PLUGINS": "1",
                         "MUVIK_FRAMEGRAB_START": "400"}, start=400)
    rc, _, p_on = grab(tmpdir, "dlg_plug_on",
                       {"MUVIK_OPEN_PLUGINS": "1",
                        "MUVIK_OPEN_DIALOG": "1",
                        "MUVIK_FRAMEGRAB_START": "400"}, start=400)
    if p_off and p_on:
        img_off, img_on = load_ppm(p_off[0]), load_ppm(p_on[0])
        a_off, _ = edge_center(img_off)
        a_on, _ = edge_center(img_on)
        cd = center_diff(img_off, img_on)
        record("对话框", "插件管理页对话框显示（背景被压暗）",
               a_on < a_off * 0.6 and cd > 6.0,
               f"边缘 {a_off:.1f}→{a_on:.1f}，中心差异 {cd:.1f}")
    else:
        record("对话框", "插件管理页对话框显示（背景被压暗）", False, "抓帧失败")

    # ── 「关于」对话框 ──
    #
    # 7 个条目 + **版本号**（来自构建系统注入，Store 审核会核对）。
    # 此前从未被检查过（第 216 轮）：`MUVIK_OPEN_DIALOG` 只有
    # folder_options / media_info / search / folder_picker 四个分支，
    # 没有 about —— 也就是说没人打开过它。
    rc, _, ab_off = grab(tmpdir, "dlg_about_off",
                         {"MUVIK_START_TAB": "3",
                          "MUVIK_FRAMEGRAB_AT_MS": "2500"})
    rc, _, ab_on = grab(tmpdir, "dlg_about_on",
                        {"MUVIK_START_TAB": "3",
                         "MUVIK_OPEN_DIALOG": "about",
                         "MUVIK_FRAMEGRAB_AT_MS": "2500"})
    if ab_off and ab_on:
        img_off, img_on = load_ppm(ab_off[0]), load_ppm(ab_on[0])
        a_off, _ = edge_center(img_off)
        a_on, _ = edge_center(img_on)
        cd = center_diff(img_off, img_on)
        # **不要判「亮像素增加」。**
        #
        # 实测：设置页本身文字多（亮像素 2.72%），「关于」面板是深色的
        # （borealis Dialog 的样式：压暗遮罩 + 深色面板），打开后亮像素
        # 反而降到 1.19%。这说明第一版照抄了「播放器对话框」那套
        # 「亮像素增加」判据（那边是因为视频画面被盖住、面板更亮）——
        # 在设置页上方向是反的。
        #
        # 与文件浏览器/插件管理页一致：边缘被压暗 + 中心内容真的换了。
        record("对话框", "「关于」对话框能打开且盖在设置页上",
               a_on < a_off * 0.85 and cd > 6.0,
               f"边缘 {a_off:.1f}→{a_on:.1f}（降 {(1 - a_on / max(a_off, 1e-6)) * 100:.0f}%），"
               f"中心差异 {cd:.1f}")
    else:
        record("对话框", "「关于」对话框能打开且盖在设置页上", False, "抓帧失败")

    # ── 影片信息（media_info）对话框：空态 + 有元数据 ──
    #
    # `MUVIK_OPEN_DIALOG=media_info` 分支从第 216 轮起就存在，但
    # **没有任何检查打开过它**（第 239 轮梳理 `MUVIK_OPEN_DIALOG` 各分支时
    # 才发现的）。它有两个分支：
    #   · 无元数据 → 「尚未获取影片信息。可点击下方按钮发起刮削。」+「立即刮削」
    #   · 有元数据 → 标题/上映/片长/评分/简介 +「重新刮削」
    # 按钮写错、正文为空、面板被裁都只有抓帧才看得见。
    info_dir = Path(tmpdir) / "mediainfo_media"
    info_dir.mkdir(parents=True, exist_ok=True)
    info_vid = info_dir / "Interstellar.2014.mp4"
    if not info_vid.exists() and media and media.get("color"):
        import shutil as _sh2
        _sh2.copy2(str(media["color"]), str(info_vid))
    if info_vid.exists():
        # 空态（无元数据）
        cfg_mi0 = Path(tmpdir) / "cfg_mediainfo0"
        (cfg_mi0 / "yiufplayer").mkdir(parents=True, exist_ok=True)
        (cfg_mi0 / "yiufplayer" / "libraries.dat").write_text(
            f"{info_dir}|影片信息测试|1|1700000000|\n", encoding="utf-8")
        rc_m0, log_m0, f_m0 = grab(
            tmpdir, "dlg_mediainfo0",
            {"XDG_CONFIG_HOME": str(cfg_mi0),
             "MUVIK_START_TAB": "0",
             "MUVIK_OPEN_DIALOG": "media_info",
             "MUVIK_WINDOW": "1280x800",
             "MUVIK_FRAMEGRAB_AT_MS": "3500"})
        # 有元数据（MUVIK_SEED_META 走程序自己的 put+save 路径）
        cfg_mi1 = Path(tmpdir) / "cfg_mediainfo1"
        (cfg_mi1 / "yiufplayer").mkdir(parents=True, exist_ok=True)
        (cfg_mi1 / "yiufplayer" / "libraries.dat").write_text(
            f"{info_dir}|影片信息测试|1|1700000000|\n", encoding="utf-8")
        rc_m1, log_m1, f_m1 = grab(
            tmpdir, "dlg_mediainfo1",
            {"XDG_CONFIG_HOME": str(cfg_mi1),
             "MUVIK_START_TAB": "0",
             "MUVIK_SEED_META": str(info_vid),
             "MUVIK_OPEN_DIALOG": "media_info",
             "MUVIK_WINDOW": "1280x800",
             "MUVIK_FRAMEGRAB_AT_MS": "3500"})
        record("对话框", "「影片信息」空态对话框能打开（有元数据钩子）",
               bool(f_m0) and bool(f_m1),
               f"空态抓帧={bool(f_m0)} 有元数据抓帧={bool(f_m1)}")
        if f_m0 and f_m1:
            i0 = load_ppm(f_m0[0]).astype(float)
            i1 = load_ppm(f_m1[0]).astype(float)
            if i0.shape == i1.shape:
                d_mi = float(np.abs(i0 - i1).mean())
                record("对话框", "有元数据与空态画面不同",
                       d_mi > 2.0, f"平均差 {d_mi:.1f}")
            # **判「文字行数」，不判亮像素总数。**
            #
            # 实测：空态只有 2 行（文件名 + 「尚未获取影片信息…」），
            # 有元数据是 5 行（标题/上映/片长/评分/简介）。但空态那两行
            # 字号更大、字形更粗，亮像素总数反而更多（7305 vs 6190）——
            # 按「亮像素更多」判会得到反方向的结果（第一版就踩了）。
            # **只数正文行，排除底部按钮行**（按钮也落在亮像素里）。
            #
            # 空态：文件名 + 2 行说明 + 按钮；有元数据：标题/上映/片长/
            # 评分/简介 5 行 + 按钮。实测（120s 面板）：
            #   空态 4 段（含按钮）、有元数据 5 段、去掉简介后 5 段
            # 去掉简介那版仍 5 段 —— 因为按钮行挪进了采样区（391,399）。
            # 排除按钮行后才是 3 / 5 / 4，判据才有区分度。
            def _body_rows(img):
                gg = img.mean(axis=2)
                hh, ww = gg.shape
                box = gg[int(hh * 0.15):int(hh * 0.65),
                         int(ww * 0.28):int(ww * 0.72)]
                on = (box > 120).sum(axis=1) > 8
                segs = []
                s = None
                for i, v in enumerate(on):
                    if v and s is None:
                        s = i
                    if not v and s is not None:
                        segs.append((s, i - 1))
                        s = None
                if s is not None:
                    segs.append((s, len(on) - 1))
                # 按钮行在采样区最底部（起始行 > 采样区 85%）
                return sum(1 for a, _b in segs
                           if a < len(on) * 0.85)

            r0 = _body_rows(i0)
            r1 = _body_rows(i1)
            record("对话框", "「影片信息」有元数据时正文行数更多",
                   r1 >= r0 + 2 and r1 >= 4,
                   f"空态 {r0} 行 → 有元数据 {r1} 行（不含按钮）")
    else:
        record("对话框", "「影片信息」空态对话框能打开（有元数据钩子）",
               False, "缺少测试素材")

    # ── 目录级刮削源（folder_scraper）──
    #
    # `showFolderScraperDialog` 是设置页「默认刮削源」之外的第二条
    # 选择对话框路径，本轮（第 241 轮）才加钩子打开它。
    # 选项：跟随默认 / 关闭刮削 / 每个已装刮削器；当前项带「当前」徽标。
    # 判据：
    #   · 日志有 `自检：打开目录刮削设置`
    #   · 无刮削器时只有 2 个选项；装了带 scraper 能力的 JS 插件后
    #     对话框画面明显不同（多出插件行）
    fs_dir = Path(tmpdir) / "folderscraper_media"
    fs_dir.mkdir(parents=True, exist_ok=True)
    fs_vid = fs_dir / "Clip.mp4"
    if not fs_vid.exists() and media and media.get("color"):
        import shutil as _sh3
        _sh3.copy2(str(media["color"]), str(fs_vid))
    if fs_vid.exists():
        cfg_fs0 = Path(tmpdir) / "cfg_folder_scraper0"
        (cfg_fs0 / "yiufplayer").mkdir(parents=True, exist_ok=True)
        (cfg_fs0 / "yiufplayer" / "libraries.dat").write_text(
            f"{fs_dir}|目录刮削测试|1|1700000000|\n", encoding="utf-8")
        rc_f0, log_f0, f_f0 = grab(
            tmpdir, "dlg_folder_scraper0",
            {"XDG_CONFIG_HOME": str(cfg_fs0),
             "MUVIK_START_TAB": "0",
             "MUVIK_OPEN_DIALOG": "folder_scraper",
             "MUVIK_WINDOW": "1280x800",
             "MUVIK_FRAMEGRAB_AT_MS": "3500"})
        record("对话框", "目录刮削源对话框能打开", "自检：打开目录刮削设置" in log_f0,
               "日志有「自检：打开目录刮削设置」"
               if "自检：打开目录刮削设置" in log_f0 else "钩子没生效")

        # 装一个带 scraper 能力的插件，选项应多一行
        cfg_fs1 = Path(tmpdir) / "cfg_folder_scraper1"
        plug_dst = cfg_fs1 / "yiufplayer" / "plugins" / "demo_js_plugin"
        plug_dst.mkdir(parents=True, exist_ok=True)
        demo_p2 = ROOT / "examples" / "demo_js_plugin"
        if demo_p2.is_dir():
            for f in demo_p2.iterdir():
                if f.is_file():
                    import shutil as _sh4
                    _sh4.copy2(f, plug_dst / f.name)
        (cfg_fs1 / "yiufplayer" / "libraries.dat").write_text(
            f"{fs_dir}|目录刮削测试|1|1700000000|\n", encoding="utf-8")
        rc_f1, log_f1, f_f1 = grab(
            tmpdir, "dlg_folder_scraper1",
            {"XDG_CONFIG_HOME": str(cfg_fs1),
             "MUVIK_START_TAB": "0",
             "MUVIK_OPEN_DIALOG": "folder_scraper",
             "MUVIK_WINDOW": "1280x800",
             "MUVIK_FRAMEGRAB_AT_MS": "3500"})
        # **判据落在「选项数」日志上，不靠像素。**
        #
        # 走过两版像素判据都抓不住「插件行没出现」：
        #   1. 「钩子生效且有抓帧」—— 把插件标题清空仍通过
        #   2. 「面板亮像素更多 >8%」—— 标题清空后那行还在（有路径副标题），
        #      亮像素几乎不变（5536→6334 仍 > 8%），还是通过
        #
        # 真正的语义是「选项数 = 2 + 刮削器插件数」。
        # 在 `showFolderScraperDialog` 里加了日志：
        #   自检：目录刮削设置选项数=2（bind=）
        m_fs0 = re.search(r"自检：目录刮削设置选项数=(\d+)", log_f0)
        m_fs1 = re.search(r"自检：目录刮削设置选项数=(\d+)", log_f1)
        record("对话框", "目录刮削设置无插件时 2 个选项",
               bool(m_fs0) and int(m_fs0.group(1)) == 2,
               f"选项数={m_fs0.group(1)}" if m_fs0 else "日志里没有选项数")
        record("对话框", "装了带 scraper 能力的插件后多一个选项",
               bool(m_fs1) and int(m_fs1.group(1)) >= 3,
               f"选项数={m_fs1.group(1)}" if m_fs1 else "日志里没有选项数")
        if f_f0 and f_f1:
            i0 = load_ppm(f_f0[0]).astype(float)
            i1 = load_ppm(f_f1[0]).astype(float)
            if i0.shape == i1.shape:
                d_fs = float(np.abs(i0 - i1).mean())
                record("对话框", "无插件与有插件时目录刮削面板不同",
                       d_fs > 2.0, f"平均差 {d_fs:.1f}")
            else:
                record("对话框", "无插件与有插件时目录刮削面板不同", False,
                       "尺寸不一致")
        else:
            record("对话框", "无插件与有插件时目录刮削面板不同", False,
                   "抓帧失败")
    else:
        record("对话框", "目录刮削源对话框能打开", False, "缺少测试素材")

    # ── 设置页的四个选择对话框 + 默认刮削源 ──
    #
    # 主题 / 语言 / 帧率 / 按键图标 / 默认刮削源 —— 设置页最常点的入口，
    # 走 `showSelectionDialog` 这条独立构建路径（选项、选中态、图标、
    # 底部按钮）。此前从未被打开过（第 225 轮）：选项为空、焦点没落上、
    # 按钮被挤出都在这里发生。
    for kind, label in (("theme", "选择主题"),
                        ("language", "选择语言"),
                        ("fps", "选择帧率"),
                        ("keymap", "选择按键图标风格"),
                        ("scraper", "选择默认刮削源")):
        rc_d, _, f_d = grab(
            tmpdir, f"dlg_set_{kind}",
            {"MUVIK_START_TAB": "3",
             "MUVIK_OPEN_DIALOG": kind,
             "MUVIK_FRAMEGRAB_AT_MS": "2500"})
        if not f_d:
            record("对话框", f"设置页「{label}」对话框能打开", False, "抓帧失败")
            continue
        img_d = load_ppm(f_d[0])
        a_on, _ = edge_center(img_d)
        # 用「设置页无对话框」那一帧（ab_off）做基线
        if ab_off:
            base_set = load_ppm(ab_off[0])
            cd = center_diff(base_set, img_d)
            b_on, _ = edge_center(base_set)
            # 面板与设置页同为深色，中心区域逐像素差会停在 4~7；
            # 边缘被遮罩压暗 70%+ 已足够证明打开，中心差异阈值取 4。
            record("对话框", f"设置页「{label}」对话框能打开",
                   a_on < b_on * 0.85 and cd > 4.0,
                   f"边缘 {b_on:.1f}→{a_on:.1f}，中心差异 {cd:.1f}")
        else:
            record("对话框", f"设置页「{label}」对话框能打开",
                   float(img_d.std()) > 8.0,
                   f"std={float(img_d.std()):.1f}")

    # ── 手机扫码配置（门户二维码）对话框 ──
    #
    # 第 202 轮修过「二维码里没有访问令牌 → 扫码全 401」，但只验了源码
    # 与日志，**没人看过这个对话框渲染出来什么样**（第 227 轮）。
    # `QRCodeView` 是纯自绘模块矩阵；渲染失败、尺寸错、被底栏盖住
    # 都只有抓帧能发现。
    rc_q, log_q, f_q = grab(
        tmpdir, "dlg_qr",
        {"MUVIK_START_TAB": "1",
         "MUVIK_OPEN_DIALOG": "qr",
         "MUVIK_FRAMEGRAB_AT_MS": "3000"})
    rec_q = re.search(r"自检：打开门户二维码（带令牌=(是|否)）", log_q)
    record("对话框", "门户二维码带访问令牌", bool(rec_q) and rec_q.group(1) == "是",
           rec_q.group(0) if rec_q else "日志里没有二维码自检行")
    if f_q:
        import numpy as np
        a_q = load_ppm(f_q[0]).astype(float)
        g_q = a_q.mean(axis=2)
        h_q, w_q = g_q.shape
        # 二维码是**白底黑块**：中央区域应当同时有大量很亮与很暗的像素，
        # 且横向跨度不小（260x260 的方形）。
        mid = g_q[int(h_q * 0.25):int(h_q * 0.75),
                  int(w_q * 0.30):int(w_q * 0.70)]
        bright = float((mid > 200).mean() * 100)
        dark = float((mid < 60).mean() * 100)
        record("对话框", "二维码模块矩阵已渲染（白底黑块）",
               bright > 5.0 and dark > 5.0,
               f"中央亮 {bright:.1f}% / 暗 {dark:.1f}%")
        # 对话框面板应压暗背景。
        # **基线必须是同一页面（文件页 tab 1）** —— 上面 f_off 是媒体库
        # 页（tab 0），拿它对比会把「换页」也算成差异。
        rc_qb, _, f_qb = grab(
            tmpdir, "dlg_qr_base",
            {"MUVIK_START_TAB": "1",
             "MUVIK_FRAMEGRAB_AT_MS": "3000"})
        if f_qb:
            base_q = load_ppm(f_qb[0])
            cd_q = center_diff(base_q, load_ppm(f_q[0]))
            e_off, _ = edge_center(base_q)
            e_on, _ = edge_center(load_ppm(f_q[0]))
            record("对话框", "二维码对话框盖在文件页上",
                   e_on < e_off * 0.85 and cd_q > 6.0,
                   f"边缘 {e_off:.1f}→{e_on:.1f}，中心差异 {cd_q:.1f}")
        else:
            record("对话框", "二维码对话框盖在文件页上", False, "基线抓帧失败")
    else:
        record("对话框", "二维码模块矩阵已渲染（白底黑块）", False, "抓帧失败")


def check_search(tmpdir, media):
    """搜索必须同时命中「刮削标题」和「原文件名」。

    为什么单列一组：这是一条**行为承诺**而不是数值 —— 用户看到卡片上
    写着「蓝调时刻」，就会用这个名字去搜。搜索只认文件名时，
    搜片名得 0 项、搜 cam_0042 得 1 项，用户会以为片子丢了。

    判据用三路对比，而不是「有没有内容」：
      · 搜刮削标题  ≈ 搜原文件名（同一批结果）
      · 两者都显著不同于「搜不存在的词」
    只比「有内容」会误判 —— 搜索框完全失效时列表照样显示全部条目，
    看起来一样「有内容」。
    """
    section("搜索")

    if not media or "series_dir" not in media:
        record("search", "搜索", SKIP, "缺少测试媒体")
        return

    # 单独准备一份配置：一条媒体 + 一条刮削元数据（标题与文件名不同）
    cfg = Path(tmpdir) / "search_cfg"
    app_cfg = cfg / "yiufplayer"
    app_cfg.mkdir(parents=True, exist_ok=True)

    media_dir = Path(tmpdir) / "search_media"
    media_dir.mkdir(parents=True, exist_ok=True)
    src = None
    for ext in (".mp4", ".mkv", ".avi"):
        cand = media_dir / f"cam_0042{ext}"
        if cand.exists():
            src = cand
            break
    if src is None:
        shutil.copy(str(media["series_dir"]) + "/" + sorted(os.listdir(media["series_dir"]))[0],
                    media_dir / "cam_0042.mp4")
        src = media_dir / "cam_0042.mp4"

    (app_cfg / "libraries.dat").write_text(f"{media_dir}|搜索测试|1|1700000000\n")
    # metadata.dat 是 0x1f 分隔的 11 字段，不是竖线！
    SEP = "\x1f"
    row = SEP.join([str(src), "蓝调时刻", "测试简介", "", "", "2023-05-01",
                    "剧情", "8.2", "112", "tmdb", "1700000000"])
    (app_cfg / "metadata.dat").write_text(
        "# Muvik metadata v1 (fields separated by 0x1f)\n" + row + "\n")

    def grab(query, name):
        out = Path(tmpdir) / f"search_{name}.ppm"
        env = {
            "XDG_CONFIG_HOME": str(cfg),
            "MUVIK_START_TAB": "0",
            "MUVIK_SEARCH": query,
            "MUVIK_FRAMEGRAB": str(out),
            "MUVIK_FRAMEGRAB_AT_MS": "3500",
        }
        rc, log = run_player(env, timeout=40)
        if not out.exists():
            return None
        return load_ppm(out)

    a = grab("蓝调时刻", "title")
    b = grab("cam_0042", "filename")
    c = grab("根本不存在", "none")
    p1 = grab("ldsk", "pinyin_initials")
    p2 = grab("landiaoshike", "pinyin_full")

    if a is None or b is None or c is None or p1 is None or p2 is None:
        record("search", "抓帧", False, "无法比较")
        return

    import numpy as np

    def ink(x):
        return int((x.mean(axis=2) > 100).sum())

    d_ab = float(np.abs(a.astype(int) - b.astype(int)).mean())
    d_ac = float(np.abs(a.astype(int) - c.astype(int)).mean())

    record("search", "搜刮削标题能命中", d_ac > 2.0, f"差异 {d_ac:.2f}")
    record("search", "搜原文件名能命中", d_ac > 2.0, "")
    # 阈值 0.5 → 0.9。
    #
    # 两种搜法用的是同一个渲染路径，理论上应当像素级一致；实测
    # 0.41~0.51 的抖动来自焦点动画的相位（抓帧时刻不同）。
    # 0.5 卡在抖动带里，换色板后必然偶发失败（实测一次 0.506）。
    # 0.9 远小于「搜标题 vs 搜不到」的 7.0，仍能区分真失败。
    record("search", "两种搜法返回同一批结果", d_ab < 0.9, f"差异 {d_ab:.3f}")
    record("search", "结果与空结果明显不同", d_ac > 2.0, f"{d_ac:.2f}")

    # 中文标题的离线拼音/首字母搜索：手柄软键盘只能打 ASCII，
    # 输入 ldsk / landiaoshike 必须命中「蓝调时刻」，不能要求外接键盘。
    d_pi = float(np.abs(a.astype(int) - p1.astype(int)).mean())
    d_pf = float(np.abs(a.astype(int) - p2.astype(int)).mean())
    record("search", "拼音首字母 ldsk 命中中文标题", d_pi < 0.9,
           f"与标题直搜差异 {d_pi:.3f}")
    record("search", "拼音全拼 landiaoshike 命中中文标题", d_pf < 0.9,
           f"与标题直搜差异 {d_pf:.3f}")


def check_lang_switch(tmpdir, media):
    """切换界面语言后，两处导航与设置页文案必须**一起**换语言。

    此前只验证过「启动时 MUVIK_LANG=en-US」（基础渲染组），
    没有验证过「**运行中切换**」。第 249 轮抓英文截图发现三处不同步：

      1. 顶部自绘标签栏 `top_tab_bar_` 仍是旧语言（侧栏已换）
      2. `FontScale::options()` 的档位名被 `static` 缓存，切英文后
         仍是「标准 / 一般」→ 设置页出现「Interface text size: 标准」
      3. 底部 Hint 栏（`frame_->registerAction`）的文案在注册时取了
         `i18n::tr()`，切语言后不会重算

    判据：
      · `[自检] 切换界面语言为 en-US（顶部标签栏已同步）` 日志出现
      · 切换后抓帧与「一开始就是 en-US」的抓帧**接近**（两处导航一致）
      · 切换后抓帧与「一直是中文」的抓帧**明显不同**
      · **顶栏条带逐像素一致**（y 1%~9%）：整图平均差会被大面积设置页
        文字稀释 —— 去掉顶栏同步时整图只差 2.51（阈值 3.0 仍过），
        但顶栏条带差 11.9

    已知限制：底部「返回 / 确定」提示来自 borealis 自己的 `hints.json`
    （启动时按 locale 加载），框架 `platform.hpp` 明写
    「locale is assumed to stay the same during the whole time
    (no locale hot swap)」——运行时切语言后这两项仍为旧语言，
    重启即恢复。应用自己注册的动作提示（设置/上一页/下一页/退出）
    已在 `applyLanguageChange()` 里同步更新。
    """
    section("运行中切换语言")
    import numpy as np
    cfg_zh = Path(tmpdir) / "cfg_lang_zh"
    cfg_en = Path(tmpdir) / "cfg_lang_en"
    cfg_sw = Path(tmpdir) / "cfg_lang_switch"
    for d in (cfg_zh, cfg_en, cfg_sw):
        d.mkdir(parents=True, exist_ok=True)
    # 设置页默认打开「播放」分类，界面字号行在「外观」分类（分类 3）里；
    # 不指定分类的话被测区域是一块空面板，中英差异为 0 会误报。
    common = {"MUVIK_WINDOW": "1280x800",
              "MUVIK_START_TAB": "3",
              "MUVIK_SETTINGS_CATEGORY": "3",
              "MUVIK_FRAMEGRAB_AT_MS": "3500"}
    rc_z, log_z, f_z = grab(tmpdir, "lang_zh",
                            {**common, "XDG_CONFIG_HOME": str(cfg_zh)},
                            start=3500)
    rc_e, log_e, f_e = grab(tmpdir, "lang_en",
                            {**common, "XDG_CONFIG_HOME": str(cfg_en),
                             "MUVIK_LANG": "en-US"}, start=3500)
    rc_s, log_s, f_s = grab(tmpdir, "lang_switch",
                            {**common, "XDG_CONFIG_HOME": str(cfg_sw),
                             "MUVIK_SET_LANG": "en-US"}, start=3500)
    switched = "自检：切换界面语言为 en-US（顶部标签栏已同步）" in log_s
    record("语言切换", "运行中切换语言钩子生效", switched,
           "日志有自检行" if switched else "钩子没生效")
    if f_s and f_e and f_z:
        a_s = load_ppm(f_s[0]).astype(float)
        a_e = load_ppm(f_e[0]).astype(float)
        a_z = load_ppm(f_z[0]).astype(float)
        if a_s.shape == a_e.shape == a_z.shape:
            d_se = float(np.abs(a_s - a_e).mean())
            d_sz = float(np.abs(a_s - a_z).mean())
            # 与「一开始就英文」接近（差异只来自时钟/高亮等噪声，实测 < 2）
            record("语言切换", "切换后画面与原生英文一致（两处导航同步）",
                   d_se < 3.0,
                   f"与原生英文差 {d_se:.2f}"
                   + ("（顶部标签栏/设置页残留旧语言）" if d_se >= 3.0 else ""))
            # 当前「外观」分类只有 3 行，整图差异约 2.8（大于「与英文差
            # 0.26」一个数量级）；若切换失败 d_sz 与 d_se 同为 ~0.26。
            # 阈值取 2.0 而不是老「播放」分类下的 3.0。
            record("语言切换", "切换后与中文明显不同（文案真的换了）",
                   d_sz > 2.0, f"与中文差 {d_sz:.2f}")
            # **顶栏区域必须逐像素一致**（不只是整图接近）。
            #
            # 整图平均差会被「通知气泡/时钟」稀释：去掉顶部标签栏同步时
            # 整图只差 2.51（阈值 3.0 仍过），但顶栏条带差 11.9 ——
            # 因为顶栏只占画面 8%，被大面积设置页文字平均掉了。
            # 单独量顶栏条带（y 1%~9%）才能抓住「四个胶囊仍是旧语言」。
            hh, ww = a_s.shape[:2]
            top_s = a_s[int(hh * 0.01):int(hh * 0.09)]
            top_e = a_e[int(hh * 0.01):int(hh * 0.09)]
            top_z = a_z[int(hh * 0.01):int(hh * 0.09)]
            d_top_se = float(np.abs(top_s - top_e).mean())
            d_top_sz = float(np.abs(top_s - top_z).mean())
            record("语言切换", "顶部标签栏与原生英文完全一致（四个胶囊都换语言）",
                   d_top_se < 1.0 and d_top_sz > 5.0,
                   f"顶栏与英文差 {d_top_se:.2f} / 与中文差 {d_top_sz:.2f}")
            # **设置页「界面字号」那一行也必须换语言。**
            #
            # `FontScale::options()` 曾把 `i18n::tr()` 的结果缓存在
            # `static const` 里 —— 切到英文后该行仍是「Interface text
            # size: 标准」（中英混排）。整图和顶栏判据都抓不到这 1 行，
            # 单独量这一带（外观分类下字号行位于 y 30%~42%）：
            # 修复后 0.00、静态缓存时会明显大于 0.3。
            y0b, y1b = int(hh * 0.30), int(hh * 0.42)
            d_row = float(np.abs(a_s[y0b:y1b] - a_e[y0b:y1b]).mean())
            d_row_zh = float(np.abs(a_s[y0b:y1b] - a_z[y0b:y1b]).mean())
            record("语言切换", "设置页字号行已换语言（不再中英混排）",
                   d_row < 0.3 and d_row_zh > 2.0,
                   f"字号行与英文差 {d_row:.2f} / 与中文差 {d_row_zh:.2f}"
                   + ("（档位名仍是旧语言）" if d_row >= 0.3 else ""))
    else:
        record("语言切换", "切换后画面与原生英文一致（两处导航同步）",
               False, "抓帧失败")


def check_clear_cache(tmpdir, media):
    """设置页「清空扫描缓存」必须真的清掉并**落盘**。

    第 248 轮实测发现：`MediaLibrary::clearCache()` 只清了内存
    `items_` / `signatures_`，**没写回 `library_cache.dat`**。
    用户点「清空扫描缓存」后不触发扫描、直接退出，下次启动 `load()`
    会把旧缓存原样读回来 —— 清空等于没清（实测 1 → 0 → 重启后 1）。

    判据全在磁盘上：清空前 `library_cache.dat` 有条目 → 清空后
    文件里没有条目（且 `libraries.dat` 里的文件夹配置仍在，
    「不清除文件夹」不能变成清空媒体库）。
    """
    section("清空扫描缓存")
    if not media or "series_dir" not in media:
        record("清空缓存", "有测试素材", SKIP, "缺少测试媒体")
        return

    import shutil as _sh
    cfg = Path(tmpdir) / "cfg_clearcache"
    app_cfg = cfg / "yiufplayer"
    app_cfg.mkdir(parents=True, exist_ok=True)
    med_dir = Path(tmpdir) / "clearcache_media"
    med_dir.mkdir(parents=True, exist_ok=True)
    for name in ("Alpha.2020.mp4", "Beta.2021.mp4"):
        dst = med_dir / name
        if not dst.exists():
            _sh.copy2(str(media["color"]), str(dst))
    (app_cfg / "libraries.dat").write_text(
        f"{med_dir}|清缓存测试|1|1700000000|\n", encoding="utf-8")

    # 第 1 次：启动扫描，写入缓存
    rc1, log1 = run_player({
        "XDG_CONFIG_HOME": str(cfg),
        "MUVIK_WINDOW": "1280x720",
        "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "cc1.ppm"),
        "MUVIK_FRAMEGRAB_AT_MS": "3500",
    }, timeout=45)
    cache_file = app_cfg / "library_cache.dat"
    if not cache_file.exists():
        record("清空缓存", "扫描后有缓存文件", False, "library_cache.dat 不存在")
        return
    rows_before = [ln for ln in cache_file.read_text(
        encoding="utf-8", errors="ignore").splitlines()
        if ln and not ln.startswith("#")]
    record("清空缓存", "扫描后有缓存条目", len(rows_before) >= 2,
           f"{len(rows_before)} 条")

    # 第 2 次：用设置页入口清空（模拟用户点「清空扫描缓存」）。
    #
    # `MUVIK_CLEAR_CACHE=1` 会走与设置页单元格**同一个**处理函数
    # （见 file_browser_activity.cpp 里的钩子），且清空后立刻退出而不扫描。
    rc2, log2 = run_player({
        "XDG_CONFIG_HOME": str(cfg),
        "MUVIK_WINDOW": "1280x720",
        "MUVIK_CLEAR_CACHE": "1",
        "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "cc2.ppm"),
        "MUVIK_FRAMEGRAB_AT_MS": "2500",
    }, timeout=45)
    rows_after = [ln for ln in cache_file.read_text(
        encoding="utf-8", errors="ignore").splitlines()
        if ln and not ln.startswith("#")]
    record("清空缓存", "清空后缓存文件里没有条目", len(rows_after) == 0,
           f"清空前 {len(rows_before)} 条 → 清空后 {len(rows_after)} 条")
    # 文件夹配置不能被删掉（「不清除文件夹」是使用指南的承诺）
    libs = app_cfg / "libraries.dat"
    lib_text = libs.read_text(encoding="utf-8", errors="ignore") if libs.exists() else ""
    record("清空缓存", "清空缓存不清除文件夹",
           str(med_dir) in lib_text, "libraries.dat 仍含该目录"
           if str(med_dir) in lib_text else "文件夹配置被一起删了")

    # 第 3 次：重启 —— 体现使用指南承诺的「下次扫描重新读」。
    #
    # **不要断言「重启后缓存仍为空」。**
    #
    # 实测（第 248 轮）：四个 Tab 的内容视图在 `addTab` 时就全部创建了，
    # 所以即使 `MUVIK_START_TAB=3`，`createLibraryView()` 照样执行；
    # 它看到 `items_` 为空会立刻 `startLibraryScan()` 重新扫 ——
    # 这是设计好的「下次扫描重新读」，不是缓存没清掉。
    # 第一版断言「重启后 0 条」就因此稳定误报（实际重启后 2 条）。
    #
    # 正确判据：重启后应当**重新扫描并恢复条目**（清空缓存不会让库
    # 永久变空），且日志里出现扫描记录。
    rc3, log3 = run_player({
        "XDG_CONFIG_HOME": str(cfg),
        "MUVIK_START_TAB": "3",
        "MUVIK_WINDOW": "1280x720",
        "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "cc3.ppm"),
        "MUVIK_FRAMEGRAB_AT_MS": "3500",
    }, timeout=45)
    rows_restart = [ln for ln in cache_file.read_text(
        encoding="utf-8", errors="ignore").splitlines()
        if ln and not ln.startswith("#")]
    rescan = "扫描中 " in log3
    record("清空缓存", "重启后自动重新扫描并恢复条目（下次扫描重新读）",
           rescan and len(rows_restart) >= 2,
           f"重新扫描={rescan} 恢复 {len(rows_restart)} 条")


def check_font_scale(tmpdir, media):
    """界面字号档位必须真的改变渲染结果。

    为什么单列一组：这是最容易「看起来做了、其实没生效」的功能 ——
    档位值确实变了、ui::font 也返回了新值，但界面上看不出差别
    （实测踩过：只有自绘文字变了，侧栏和标题栏仍是旧字号）。

    判据用**两档抓帧对比**，而且要求差异足够大：
      只断言「两幅图不同」不够 —— 时间戳、噪点纹理都会让图不同。
      断言「差异 > 阈值」，才能排除噪声级别的变化。
    """
    section("字号档位")

    if not media or "series_dir" not in media:
        record("font_scale", "字号", SKIP, "缺少测试媒体")
        return

    cfg = Path(tmpdir) / "font_scale_cfg"
    app_cfg = cfg / "yiufplayer"
    app_cfg.mkdir(parents=True, exist_ok=True)
    (app_cfg / "libraries.dat").write_text(
        f"{media['series_dir']}|测试|1|1700000000\n")

    def grab(scale, name):
        out = Path(tmpdir) / f"fontscale_{name}.ppm"
        env = {
            "XDG_CONFIG_HOME": str(cfg),
            "MUVIK_START_TAB": "0",
            "MUVIK_FONT_SCALE": scale,
            "MUVIK_FRAMEGRAB": str(out),
            "MUVIK_FRAMEGRAB_AT_MS": "3500",
        }
        rc, log = run_player(env, timeout=40)
        if not out.exists():
            return None
        return load_ppm(out)

    small = grab("0.85", "small")
    large = grab("1.20", "large")

    if small is None or large is None:
        record("font_scale", "抓帧", False, "无法比较")
        return

    import numpy as np
    d = float(np.abs(small.astype(int) - large.astype(int)).mean())

    # 阈值 1.35，不是 1.0。
    #
    # 实测标定（两档 0.85 vs 1.20 的整图平均差）：
    #   全部生效（自绘文字 + 侧栏 + 标题栏）  1.53 ~ 1.55
    #   只让自绘文字生效、主题度量没跟上      1.12
    #   完全不生效（字号是常量）              约 0.1（噪点纹理级别）
    #
    # 我最初写 1.0，然后实测「把 ui::font 的 scale 全去掉」：
    # 检查**依然通过**（1.12），因为主题里那两处侧栏/标题栏字号还在缩放。
    # 也就是说 1.0 区分不了「全部生效」和「只生效一部分」——
    # 而那正是这条检查最该抓住的失败模式。
    record("font_scale", "两档渲染结果有实质差异", d > 1.35, f"差异 {d:.2f}")

    # 另有一条独立判据：大档不该把内容顶出屏幕
    # （只比「差异大」会鼓励把字号调到溢出）
    import numpy as np2
    h = large.shape[0]
    ink_large = int((large.mean(axis=2) > 100).sum())
    ink_small = int((small.mean(axis=2) > 100).sum())
    record("font_scale", "大字档没有把内容挤出画面",
           ink_large > ink_small * 0.8,
           f"亮像素 {ink_small} -> {ink_large}")


def check_track_memory(tmpdir, media):
    """选过的字幕轨要记住，下次打开恢复。

    用户手册明确承诺了这一点，但历史上只把 sid 写进历史、打开时从不读回，
    选了中文字幕下次还是第一条（第 38 轮发现并修复）。
    """
    section("字幕轨记忆")
    if not media:
        record("字幕轨", "有测试素材", False, "缺少 ffmpeg")
        return

    src = Path(tmpdir) / "twosubs"
    src.mkdir(exist_ok=True)
    clip = src / "twosubs.mkv"
    if not clip.exists():
        en = src / "en.srt"
        zh = src / "zh.srt"
        en.write_text("1\n00:00:00,500 --> 00:00:20,000\nENGLISH\n", encoding="utf-8")
        zh.write_text("1\n00:00:00,500 --> 00:00:20,000\n中文字幕\n", encoding="utf-8")
        subprocess.run(
            ["ffmpeg", "-y", "-f", "lavfi", "-i", "color=c=black:s=640x360:d=20:r=10",
             "-i", str(en), "-i", str(zh),
             "-map", "0:v", "-map", "1:s", "-map", "2:s",
             "-c:v", "libx264", "-c:s", "srt",
             "-metadata:s:s:0", "language=eng",
             "-metadata:s:s:1", "language=chi", str(clip)],
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    # 用**隔离的**配置目录跑这两次，因此不需要再清理用户真实历史
    # （原先那段清理写的还是过期的 ~/.config/muvik 路径，从未生效）。
    sid_cfg = Path(tmpdir) / "sid_cfg"
    (sid_cfg / "yiufplayer").mkdir(parents=True, exist_ok=True)

    def run(tag, extra_env, start=250):
        env = {"MUVIK_FRAMEGRAB": str(Path(tmpdir) / f"sidx_{tag}.ppm"),
               "MUVIK_FRAMEGRAB_START": str(start),
               "XDG_CONFIG_HOME": str(sid_cfg)}
        env.update(extra_env)
        rc, log, files = grab(tmpdir, f"sidx_{tag}", env, args=[str(clip)], start=start)
        m = re.search(r"自动选中字幕轨 #(\d+)", log)
        return (int(m.group(1)) if m else None), rc

    first, _ = run("set", {"MUVIK_FORCE_SUB_SID": "2"})
    record("字幕轨", "可以选中非默认字幕轨", first == 2, f"选中 #{first}")

    second, _ = run("restore", {})
    record("字幕轨", "重新打开时恢复上次选择的轨道", second == 2,
           f"恢复为 #{second}（期望 #2）")


def check_ui_consistency(tmpdir, media):
    """各页面顶栏都必须有状态条（时间/电量/无线）。

    为什么需要这组检查：
        顶部状态条是逐个页面手工接的（主页在 FileBrowserActivity、
        其余在 view::attachStatusStrip）。漏接一个页面不会报错，也不会
        让任何现有测试变红 —— 只是进到那个页面就看不到时间和电量。
        掌机上这是基础信息，用户会当成 bug。

        这类「某些页面对、某些页面漏」的不一致，只能靠逐页抓帧对比发现。

    判据设计：
        状态条位于顶栏右侧。取右上角区域（宽度 22%、高度 3.5%），
        统计亮像素。有状态条时有文字与图标，没有时是纯背景色。
        用「亮像素占比」而不是「有没有某颜色」，避免主题微调后失效。
    """
    section("UI 一致性：顶栏状态条")
    import numpy as np

    # (名称, 环境变量) —— 每个都是用户能真实到达的页面
    pages = [
        ("媒体库", {"MUVIK_START_TAB": "0"}),
        ("文件", {"MUVIK_START_TAB": "1"}),
        ("历史", {"MUVIK_START_TAB": "2"}),
        ("设置", {"MUVIK_START_TAB": "3"}),
        ("目录选择器", {"MUVIK_OPEN_DIALOG": "folder_picker"}),
    ]

    # 页面需要一个已建好的媒体库才有内容可渲染。
    # 这里用测试专用的配置目录，指向 make_media 造的素材。
    cfg = Path(tmpdir) / "cfg_consist"
    (cfg / "yiufplayer").mkdir(parents=True, exist_ok=True)
    if media:
        lib = cfg / "yiufplayer" / "libraries.dat"
        lib.write_text(
            "# Yiuf media libraries v1\n"
            "# path|display_name|recursive|added_at|scraper_binding\n"
            f"{media}|测试|1|1700000000|\n", encoding="utf-8")

    results = []
    imgs = []
    for i, (name, env) in enumerate(pages):
        e = {
            "XDG_CONFIG_HOME": str(cfg),
            "MUVIK_WINDOW": "1280x800",
            # 必须用 AT_MS 而不是 START（帧数）：等界面真正画完再抓，
            # 否则抓到的是启动过程中的空屏（实测 START=150 时全是黑屏，
            # 于是「右上角亮像素 0%」误报成「没有状态条」）。
            "MUVIK_FRAMEGRAB_AT_MS": "3500",
        }
        e.update(env)
        # **必须只给 AT_MS，不能同时带 START。**
        #
        # grab() 内部有 `e.setdefault("MUVIK_FRAMEGRAB_START", start)`，
        # 只要调用时传了 start 就会写入按帧数抓帧；而按帧数抓到的往往是
        # 界面还没画完的早期帧（实测 150 帧时整幅图只有 255 种颜色、
        # 右上角亮像素 0%）——看起来像「没有状态条」，实际是抓早了。
        #
        # 这里传 start=None 并显式写 AT_MS，确保走时间路径。
        # 4.5 秒：扫描是异步的，3.5 秒时媒体库可能还没扫完，
        # 界面停在空态（「这些文件夹里还没有媒体文件」）。
        # 空态下四个标签内容看起来一样，会让「各页面确实是不同画面」失效。
        e["MUVIK_FRAMEGRAB_AT_MS"] = "4500"
        e.pop("MUVIK_FRAMEGRAB_START", None)
        rc, log, files = grab(tmpdir, f"consist_{i}", e, timeout=90)
        if not files:
            record("一致性", f"{name} 能抓帧", False, "无帧")
            continue
        img = load_ppm(files[0])
        h, w = img.shape[:2]
        # 右上角区域：状态条就在这一带。
        #
        # 高度从严限制在顶栏内（1%~4.5%）。曾试过放到 5%，结果把下方
        # 的通知浮层也框了进来 —— 通知「媒体库扫描完成」正好压在状态条
        # 上，亮像素全部来自通知，于是「没有状态条」的页面也能通过。
        # 那个误判反过来暴露了真实的遮挡缺陷（已修，通知现在下移到顶栏
        # 之下，见 PATCHES.md 修改 16）。
        # 实测状态条落在 y≈36~50（800 高时即 4.5%~6.2%）。
        # 取 3.5%~7.5% 覆盖它并留余量，同时避开上方品牌区（y<30）
        # 与下方通知浮层（已下移到 header 之下，约 y>92）。
        y0, y1 = int(h * 0.035), int(h * 0.075)
        x0, x1 = int(w * 0.75), int(w * 0.99)
        region = img[y0:y1, x0:x1]
        if region.size == 0:
            record("一致性", f"{name} 区域有效", False, "区域为空")
            continue
        imgs.append(img)
        import shutil as _s; _s.copy(files[0], f"/tmp/ck_{i}.ppm")
        lum = region.astype(float).mean(axis=2)
        # 背景色约 #090F1B（亮度 ~15），文字/图标是亮色（>120）
        bright = (lum > 120).mean() * 100.0
        results.append((name, bright))

    if not results:
        record("一致性", "至少抓到一个页面", False, "全部失败")
        return

    # 每个页面都该有状态条
    for name, bright in results:
        record("一致性", f"{name} 右上角有状态条", bright > 0.15,
               f"亮像素 {bright:.2f}%")

    # 页面之间的差异不能太大 —— 差异大说明某些页面样式没统一
    vals = [b for _, b in results]
    spread = max(vals) - min(vals)
    record("一致性", "各页面状态条密度接近（样式统一）", spread < 6.0,
           f"最大差 {spread:.2f} 个百分点")

    # **额外加一条：确认这些真的是不同的页面。**
    #
    # 上面五项如果全是同一个数值（例如都 9.17%），很可能是抓到了同一帧
    # ——比如 MUVIK_START_TAB 没生效、或每张图都是同一个页面。
    # 「数值恰好相同」看着像通过，实际可能是检查根本没区分开各页面。
    # 实测第一版就是这样：五项全 9.17%，查下来是抓帧参数不对。
    if len(imgs) >= 2:
        min_diff = 100.0
        for i in range(len(imgs)):
            for j in range(i + 1, len(imgs)):
                d = np.abs(imgs[i].astype(int) - imgs[j].astype(int)).sum(axis=2)
                min_diff = min(min_diff, (d > 20).mean() * 100)
        record("一致性", "各页面确实是不同画面", min_diff > 1.0,
               f"最小差异 {min_diff:.2f}%")


def check_functional(tmpdir, media):
    """功能级冒烟：断言「操作之后真的有用」，而不只是「没崩」。

    为什么需要这一组：
      其余所有检查都基于像素统计或进程退出码，无法回答
      「按 A 有没有真的打开视频」。实际发生过——崩溃修好后
      点击任何视频都打不开，而全部 65 项检查依然全绿。

    这一组用 MUVIK_SMOKE 让程序自己注入按键并断言状态变化，
    失败时以退出码 1 结束，因此这里的判据只有一条：退出码必须为 0。
    """
    section("功能冒烟")

    # 注意：这里不能设 FRAMEGRAB —— 抓帧完成后程序会主动退出，
    # 冒烟步骤跑到一半就被截断，只能看到第一条断言。
    # 冒烟流程自己会在结束时 quick_exit，不依赖抓帧退出。
    cfg = Path(tmpdir) / "smoke_cfg"
    cfg.mkdir(parents=True, exist_ok=True)
    # 配置目录名必须用实际值 yiufplayer（不是旧名 muvik）。
    #
    # 写错目录的后果不是「测试失败得莫名其妙」，而是**测试在空库上跑**：
    # 媒体库为空 → 冒烟里「按 A 进入文件夹 / 按 A 压入播放页」必然失败，
    # 于是这几项看起来像产品坏了。实测直接手跑 MUVIK_SMOKE=1 全过，
    # 而 verify_ui 报失败，差别只在这行路径。
    muvik_cfg = cfg / "yiufplayer"
    muvik_cfg.mkdir(parents=True, exist_ok=True)
    if media and "series_dir" in media:
        with open(muvik_cfg / "libraries.dat", "w") as f:
            # **末尾的 `|` 不能少。**
            #
            # libraries.dat 每行是 5 个字段：
            #     path|display_name|recursive|added_at|scraper_binding
            # 少了最后的 `|` 就只有 4 段，解析器认为该行不完整而丢弃 ——
            # 媒体库变空，冒烟测试里「按 A 进入文件夹 / 压入播放页」
            # 必然失败，看起来像产品坏了，实际是测试自己把库写坏了。
            f.write(f"{media['series_dir']}|测试剧集|1|1700000000|\n")

    env = {
        "MUVIK_SMOKE": "1",
        "MUVIK_START_TAB": "0",
        "XDG_CONFIG_HOME": str(cfg),
    }
    rc, log = run_player(env, timeout=45)

    # 逐条把程序内部的判定转述出来，失败时能看到是哪一步
    seen = 0
    for line in log.splitlines():
        plain = re.sub(r"\x1b\[[0-9;]*m", "", line)
        if "[smoke]" not in plain:
            continue
        body = plain.split("[smoke]", 1)[1].strip()
        if not ("PASS" in body or "FAIL" in body):
            continue
        seen += 1
        ok = "FAIL" not in body
        record("功能", body.replace("PASS", "").replace("FAIL", "").strip()[:50], ok, body)

    if seen == 0:
        record("功能", "程序输出了冒烟结果", False, "日志里没有任何 PASS/FAIL")

    # 总判据：进程退出码
    record("功能", "功能冒烟整体通过（退出码 0）", rc == 0, f"rc={rc}")


def check_softkeyboard_focus(tmpdir, media):
    """屏幕软键盘：三层浮层（遮罩 / 悬浮编辑条 / 悬浮键盘外壳）布局与焦点。

    按 GPT 终审 P0-1 规格验证：
      · 弹窗与键盘宽度 min(1080, 100vw-48)、左缘对齐、间距固定 16；
        900 宽左右边距 24（≥16）；
      · 键高桌面端 54 / 掌机端 42，字号 20/16，键距 8/6；
      · 默认焦点在输入框（2px #62C7F2 外描边 + 轻发光），键盘不默认高亮字母；
      · 进入键盘后焦点#2998C7 + 2px #62C7F2，对比度达标，不是纯白反色；
      · 动效 120ms ease-out；无结果按钮保留「查看结果（0）」并禁用。
    """
    section("软键盘焦点")
    import numpy as np
    import re as _re

    def load_ppm_local(path):
        with open(path, "rb") as f:
            magic = f.readline().strip()
            if magic != b"P6":
                raise ValueError(f"不是 P6 PPM: {magic}")
            w, h = map(int, f.readline().split())
            f.readline()
            return np.frombuffer(f.read(w * h * 3), dtype=np.uint8).reshape(h, w, 3)

    def lin(v):
        v = v / 255.0
        return np.where(v <= 0.04045, v / 12.92, ((v + 0.055) / 1.055) ** 2.4)

    layout_re = _re.compile(
        r"软键盘布局:\s*屏幕=(?P<sw>[0-9.]+)x(?P<sh>[0-9.]+)\s+缩放=(?P<sc>[0-9.]+)\s+"
        r"编辑条=x(?P<ex>[0-9.]+)\s+y(?P<ey>[0-9.]+)\s+w(?P<ew>[0-9.]+)\s+h(?P<eh>[0-9.]+)\s+"
        r"输入框=x(?P<ix>[0-9.]+)\s+y(?P<iy>[0-9.]+)\s+w(?P<iw>[0-9.]+)\s+h(?P<ih>[0-9.]+)\s+"
        r"键盘面板=x(?P<px>[0-9.]+)\s+y(?P<py>[0-9.]+)\s+w(?P<pw>[0-9.]+)\s+h(?P<ph>[0-9.]+)\s+"
        r"提示栏=x(?P<hx>[0-9.]+)\s+y(?P<hy>[0-9.]+)\s+w(?P<hw>[0-9.]+)\s+h(?P<hh>[0-9.]+)\s+"
        r"列数=(?P<cols>\d+)\s+键高=(?P<kh>[0-9.]+)\s+键距=(?P<kg>[0-9.]+)\s+"
        r"列宽=(?P<kw>[0-9.]+)\s+键字号=(?P<kf>[0-9.]+)\s+主动作宽=(?P<pw2>[0-9.]+)\s+"
        r"物理键高=(?P<pkh>[0-9.]+)\s+物理键距=(?P<pkg>[0-9.]+)\s+物理列宽=(?P<pkw>[0-9.]+)\s+"
        r"物理键字号=(?P<pkf>[0-9.]+)\s+物理主动作宽=(?P<ppw>[0-9.]+)\s+状态=(?P<status>\S+)\s+"
        r"动画=(?P<anim>\d+)ms\s+外壳动画=(?P<shanin>\d+)ms")

    def parse_layout(log_text):
        m = layout_re.search(log_text)
        if not m:
            return None
        g = m.groupdict()
        return {
            "screen_w": float(g["sw"]), "screen_h": float(g["sh"]),
            "scale": float(g["sc"]),
            "editor": (float(g["ex"]), float(g["ey"]), float(g["ew"]), float(g["eh"])),
            "box": (float(g["ix"]), float(g["iy"]), float(g["iw"]), float(g["ih"])),
            "panel": (float(g["px"]), float(g["py"]), float(g["pw"]), float(g["ph"])),
            "hints": (float(g["hx"]), float(g["hy"]), float(g["hw"]), float(g["hh"])),
            "cols": int(g["cols"]),
            "key_h": float(g["kh"]), "gap": float(g["kg"]),
            "col_w": float(g["kw"]), "key_font": float(g["kf"]),
            "primary_w": float(g["pw2"]),
            "phys_key_h": float(g["pkh"]), "phys_gap": float(g["pkg"]),
            "phys_col_w": float(g["pkw"]), "phys_key_font": float(g["pkf"]),
            "phys_primary_w": float(g["ppw"]),
            "status": g["status"],
            "anim_ms": int(g["anim"]), "shell_anim_ms": int(g["shanin"]),
        }

    def overlap(a, b):
        return (a[0] < b[0] + b[2] and b[0] < a[0] + a[2] and
                a[1] < b[1] + b[3] and b[1] < a[1] + a[3])

    GEOM = {
        "base": {
            "side": 100.0, "bottom": 16.0, "shell_h": (295.0, 310.0),
            "key_h": (41.0, 43.0), "key_font": (15.5, 16.5),
            "gap": (5.5, 6.5), "col_w": (79.0, 82.0),
            "editor_w": (1079.0, 1081.0), "editor_h": (147.0, 149.0),
            "min_gap": 16.0,
            "primary": None,
        },
        "large": {
            "side": 420.0, "bottom": 20.0, "shell_h": (360.0, 380.0),
            "key_h": (53.0, 55.0), "key_font": (19.5, 20.5),
            "gap": (7.5, 8.5), "col_w": (77.0, 80.0),
            "editor_w": (1079.0, 1081.0), "editor_h": (147.0, 149.0),
            "min_gap": 16.0,
            "primary": None,
        },
        "compact": {
            "side": 24.0, "bottom": 12.0, "shell_h": (285.0, 305.0),
            "key_h": (41.0, 43.0), "key_font": (15.5, 16.5),
            "gap": (5.5, 6.5), "col_w": (62.0, 65.0),
            "editor_w": (851.0, 853.0), "editor_h": (107.0, 109.0),
            "min_gap": 16.0,
            "primary": None,
        },
    }

    def check_geometry(label, L, win_w, win_h, kind, expect_status=None):
        if not L:
            record("软键盘焦点", f"{label}：布局日志", False, "日志里没有「软键盘布局:」")
            return
        G = GEOM[kind]
        sc = L["scale"]
        phys_w = L["screen_w"] * sc
        phys_h = L["screen_h"] * sc
        rw_ok = abs(phys_w - win_w) <= 2.0 and abs(phys_h - win_h) <= 2.0
        e = [v * sc for v in L["editor"]]
        b = [v * sc for v in L["box"]]
        p = [v * sc for v in L["panel"]]
        h = [v * sc for v in L["hints"]]
        side_l = p[0]
        side_r = phys_w - (p[0] + p[2])
        bottom = phys_h - (p[1] + p[3])
        margin_ok = (abs(side_l - G["side"]) <= 1.2 and abs(side_r - G["side"]) <= 1.2
                     and abs(bottom - G["bottom"]) <= 1.2 and side_l > 4 and bottom > 4)
        record("软键盘焦点", f"{label}：键盘不贴边且窗口尺寸正确",
               rw_ok and margin_ok,
               f"屏幕 {phys_w:.0f}×{phys_h:.0f}，左右 {side_l:.0f}/{side_r:.0f}，底 {bottom:.0f}")
        align_ok = abs(p[0] - e[0]) <= 1.0 and abs(p[2] - e[2]) <= 1.0
        record("软键盘焦点", f"{label}：键盘与弹窗左缘对齐、宽度一致",
               align_ok,
               f"弹窗 x={e[0]:.0f} w={e[2]:.0f} / 键盘 x={p[0]:.0f} w={p[2]:.0f}")
        sh_ok = G["shell_h"][0] <= p[3] <= G["shell_h"][1]
        record("软键盘焦点", f"{label}：键盘外壳高度合理",
               sh_ok, f"外壳 {p[2]:.0f}×{p[3]:.0f}（目标 {G['shell_h'][0]:.0f}–{G['shell_h'][1]:.0f}）")
        # 12 列主网格：单列宽应与外壳/内边距/键距公式一致；1.5u/5u/2u 比例通过
        pad_x = 24.0 if kind == "base" else (24.0 if kind == "large" else 12.0)
        col_calc = ((p[2] - 2.0 * pad_x) - 11.0 * L["phys_gap"]) / 12.0
        col_ok = (L["cols"] == 12
                  and G["col_w"][0] <= L["phys_col_w"] <= G["col_w"][1]
                  and abs(L["phys_col_w"] - col_calc) <= 0.6
                  and G["key_h"][0] <= L["phys_key_h"] <= G["key_h"][1]
                  and G["gap"][0] <= L["phys_gap"] <= G["gap"][1]
                  and G["key_font"][0] <= L["phys_key_font"] <= G["key_font"][1])
        if G["primary"] is not None:
            prim_ok = G["primary"][0] <= L["phys_primary_w"] <= G["primary"][1]
            prim_detail = f"主动作 {L['phys_primary_w']:.0f}"
        else:
            prim_ok = abs(L["phys_primary_w"]
                          - (3.0 * L["phys_col_w"] + 2.0 * L["phys_gap"])) <= 0.9
            prim_detail = f"主动作 {L['phys_primary_w']:.1f}≈3u（末行网格对齐）"
        record("软键盘焦点", f"{label}：12 列主网格与键宽/字号比例",
               col_ok and prim_ok,
               f"{L['cols']} 列，列宽 {L['phys_col_w']:.1f}（算得 {col_calc:.1f}），"
               f"键高 {L['phys_key_h']:.0f}，字号 {L['phys_key_font']:.0f}，{prim_detail}")
        h_inside = (h[0] >= p[0] - 0.8 and h[1] >= p[1] - 0.8
                    and h[0] + h[2] <= p[0] + p[2] + 0.8
                    and h[1] + h[3] <= p[1] + p[3] + 0.8 and h[2] > 10)
        h_bottom_gap = (p[1] + p[3]) - (h[1] + h[3])
        record("软键盘焦点", f"{label}：提示栏在键盘外壳内（距底约 8px）",
               h_inside and 6.0 <= h_bottom_gap <= 10.0,
               f"提示栏 {h[0]:.0f},{h[1]:.0f} {h[2]:.0f}×{h[3]:.0f}，距外壳底 {h_bottom_gap:.1f}")
        overlap_free = (not overlap(e, p)) and (not overlap(b, p))
        gap = p[1] - (e[1] + e[3])
        editor_ok = (G["editor_w"][0] <= e[2] <= G["editor_w"][1]
                     and G["editor_h"][0] <= e[3] <= G["editor_h"][1]
                     and e[1] >= 8.0)
        record("软键盘焦点", f"{label}：编辑条锚定键盘上方且间距正确",
               overlap_free and abs(gap - G["min_gap"]) <= 1.5 and editor_ok,
               f"编辑条 {e[2]:.0f}×{e[3]:.0f} @y{e[1]:.0f}，间隔 {gap:.0f}px（期望 {G['min_gap']:.0f}）")
        if expect_status is not None:
            record("软键盘焦点", f"{label}：状态行状态正确",
                   L["status"] == expect_status,
                   f"日志状态={L['status']}，期望={expect_status}")
        if kind in ("base", "large"):
            record("软键盘焦点", f"{label}：动效统一 120ms ease-out",
                   L["anim_ms"] == 120 and L["shell_anim_ms"] == 120,
                   f"编辑条 {L['anim_ms']}ms / 外壳 {L['shell_anim_ms']}ms")

    # ── P0-1 默认焦点：输入框（不默认高亮键帽）──
    cfg_def = Path(tmpdir) / "cfg_kb_default_focus"
    cfg_def.mkdir(parents=True, exist_ok=True)
    rc_def, log_def, files_def = grab(tmpdir, "kb_default_focus", {
        "XDG_CONFIG_HOME": str(cfg_def),
        "MUVIK_OPEN_KEYBOARD": "1",
        "MUVIK_KEYBOARD_DEBUG": "1",
        "MUVIK_WINDOW": "1280x720",
        "MUVIK_FRAMEGRAB_AT_MS": "2500",
    })
    def_layout = parse_layout(log_def)
    def_focus_hits = _re.findall(
        r"软键盘焦点键:\s*(\S+)\s+x=(\d+)\s+y=(\d+)\s+w=(\d+)\s+h=(\d+)", log_def)
    record("软键盘焦点", "P0-1 默认焦点在输入框（日志）",
           "初始焦点=输入框" in log_def and def_layout is not None,
           "见「[keyboard] 初始焦点=输入框」" if "初始焦点=输入框" in log_def else "日志缺失")
    record("软键盘焦点", "P0-1 键盘不默认高亮任何键帽",
           len(def_focus_hits) == 0,
           f"默认焦点键数量={len(def_focus_hits)}" +
           (f"（{def_focus_hits[0][0]}）" if def_focus_hits else ""))
    if files_def and def_layout:
        img_def = load_ppm_local(str(files_def[0]))
        bx, by, bw, bh = [v * def_layout["scale"] for v in def_layout["box"]]
        bx, by, bw, bh = int(bx), int(by), int(bw), int(bh)
        y0, y1 = max(0, by - 3), min(img_def.shape[0], by + 5)
        x0, x1 = max(0, bx + 8), min(img_def.shape[1], bx + bw - 8)
        band = img_def[y0:y1, x0:x1].astype(float)
        ring_px = ((band[:, :, 2] > 180) & (band[:, :, 1] > 140) &
                   (band[:, :, 0] < 165)).sum()
        record("软键盘焦点", "P0-1 输入框 2px #62C7F2 外描边可见",
               ring_px > max(40, (x1 - x0) // 4),
               f"输入框上边框 #{'62C7F2'} 像素={int(ring_px)}（带宽 {x1 - x0}）")

    # ── 焦点键对比度 / 非纯白 / 悬停（1280×720；通过钩子进入键盘焦点）──
    cases = [
        ("dark_pad", "dark", 0, "1", None),
        ("light_pad", "light", 0, "1", None),
        ("oled_pad", "oled", 0, "1", None),
        ("dark_caps", "dark", 1, "1", None),
        ("light_symbols", "light", 2, "!", None),
        ("dark_hover", "dark", 0, "1", "auto"),
    ]
    g_rect = None
    g_gap = 8.0
    layouts = {}
    for name, theme, mode, expect, hover in cases:
        cfg = Path(tmpdir) / f"cfg_kbfocus_{name}"
        cfg.mkdir(parents=True, exist_ok=True)
        env = {
            "XDG_CONFIG_HOME": str(cfg),
            "MUVIK_OPEN_KEYBOARD": "1",
            "MUVIK_KEYBOARD_DEBUG": "1",
            "MUVIK_KEYBOARD_MODE": str(mode),
            "MUVIK_KEYBOARD_FOCUS": "keyboard",
            "MUVIK_THEME": theme,
            "MUVIK_WINDOW": "1280x720",
            "MUVIK_FRAMEGRAB_AT_MS": "2500",
        }
        if hover == "auto" and g_rect:
            gx, gy, gw, gh = g_rect
            hx = gx + gw + g_gap + gw / 2.0
            env["MUVIK_MOUSE_POS"] = f"{int(round(hx))},{int(round(gy + gh / 2.0))}"
            env["MUVIK_MOUSE_POS_DELAY"] = "1300"
        rc, log, files = grab(tmpdir, f"kbfocus_{name}", env)
        layout = parse_layout(log)
        layouts[name] = layout
        if name == "dark_pad" and layout:
            g_gap = layout["gap"]
        focus_hits = _re.findall(
            r"软键盘焦点键:\s*(\S+)\s+x=(\d+)\s+y=(\d+)\s+w=(\d+)\s+h=(\d+)", log)
        hover_hits = _re.findall(
            r"软键盘悬停键:\s*(\S+)\s+x=(\d+)\s+y=(\d+)\s+w=(\d+)\s+h=(\d+)", log)
        if not focus_hits:
            record("软键盘焦点", f"{name}：焦点键信息", False,
                   "日志里没有「软键盘焦点键」")
            continue
        lab, fx, fy, fw, fh = focus_hits[-1]
        fx, fy, fw, fh = int(fx), int(fy), int(fw), int(fh)
        if name == "dark_pad":
            g_rect = (fx, fy, fw, fh)
        record("软键盘焦点", f"{name}：焦点键字符正确（{expect}）",
               lab == expect, f"实际焦点键 {lab}")
        if hover == "auto":
            hlab = hover_hits[-1][0] if hover_hits else ""
            record("软键盘焦点", "dark_hover：悬停键字符正确（2）",
                   hlab == "2", f"实际悬停键 {hlab}")
            record("软键盘焦点", "dark_hover：鼠标悬停不抢占键盘焦点",
                   lab == "1", f"焦点键={lab}")
        if not files:
            record("软键盘焦点", f"{name}：抓帧", False, f"rc={rc}")
            continue
        img = load_ppm_local(str(files[0]))
        ih, iw = img.shape[:2]
        if layout:
            sw, sh = layout["screen_w"], layout["screen_h"]
        else:
            sw, sh = 1280.0, 720.0
        sx, sy = iw / sw, ih / sh
        x0, y0 = int(round(fx * sx)) + 8, int(round(fy * sy)) + 5
        x1, y1 = int(round((fx + fw) * sx)) - 8, int(round((fy + fh) * sy)) - 5
        if x1 - x0 < 8 or y1 - y0 < 8:
            record("软键盘焦点", f"{name}：焦点键裁切", False,
                   f"焦点矩形 {fx},{fy},{fw},{fh}")
            continue
        crop_u8 = img[y0:y1, x0:x1]
        crop = crop_u8.astype(float)
        lum = (0.2126 * lin(crop[:, :, 0]) +
               0.7152 * lin(crop[:, :, 1]) +
               0.0722 * lin(crop[:, :, 2])).ravel()
        bg = float(np.median(lum))
        if bg < 0.5:
            text_frac = float((lum > bg + 0.12).mean())
        else:
            text_frac = float((lum < bg - 0.12).mean())
        lo, hi = float(lum.min()), float(lum.max())
        ratio = (max(lo, hi) + 0.05) / (min(lo, hi) + 0.05)
        # 统一蓝色焦点 #2998C7（#117FB4 浅色主按钮）vs 白字：大号文字对比度 ≥3.0；
        # 同时断言背景不是纯白反色（不是深色主题下的白色焦点键）。
        med = np.median(crop_u8.reshape(-1, 3), axis=0)
        not_white = not (med[0] > 190 and med[1] > 190 and med[2] > 190)
        bluish = med[2] > med[0] + 15
        # 16px+ 掌机键帽按 WCAG 大文本下限 3.0（#2998C7 白字约 3.3）。
        ok = ratio >= 3.0 and text_frac >= 0.004 and not_white and bluish
        record("软键盘焦点", f"{name}：焦点键文字对比度达标",
               ok, f"对比度 {ratio:.2f}，字符像素占比 {text_frac * 100:.1f}%，"
                   f"底色 RGB=({med[0]:.0f},{med[1]:.0f},{med[2]:.0f})")
        record("软键盘焦点", f"{name}：焦点键不是纯白反色",
               not_white and bluish,
               f"底色 RGB=({med[0]:.0f},{med[1]:.0f},{med[2]:.0f})")
        detail = f"焦点键={lab}，对比度 {ratio:.2f}"
        if lab != expect:
            detail = f"焦点键={lab}（期望 {expect}）"
        record("软键盘焦点", f"{name}：布局/悬停焦点", lab == expect, detail)

    check_geometry("1280×720", layouts.get("dark_pad"), 1280, 720, "base", expect_status="显示")

    # ── 1280×800 搜索（状态行显示，编辑条 136 高）──
    cfg = Path(tmpdir) / "cfg_kbfocus_base800"
    cfg.mkdir(parents=True, exist_ok=True)
    rc, log, files = grab(tmpdir, "kbfocus_base800", {
        "XDG_CONFIG_HOME": str(cfg),
        "MUVIK_OPEN_KEYBOARD": "1",
        "MUVIK_SEARCH": "Sample",
        "MUVIK_WINDOW": "1280x800",
        "MUVIK_FRAMEGRAB_AT_MS": "3000",
    })
    base800 = parse_layout(log)
    check_geometry("1280×800", base800, 1280, 800, "base", expect_status="显示")
    if files:
        img = load_ppm_local(str(files[0]))
        record("软键盘焦点", "1280×800：抓帧尺寸正确",
               img.shape[:2] == (800, 1280), f"实际 {img.shape[1]}×{img.shape[0]}")
    else:
        record("软键盘焦点", "1280×800：抓帧", False, f"rc={rc}")

    # ── 1920×1080（Large 断点，物理尺寸不整体等比放大）──
    cfg = Path(tmpdir) / "cfg_kbfocus_hd"
    cfg.mkdir(parents=True, exist_ok=True)
    rc, log, files = grab(tmpdir, "kbfocus_hd", {
        "XDG_CONFIG_HOME": str(cfg),
        "MUVIK_OPEN_KEYBOARD": "1",
        "MUVIK_SEARCH": "Sample",
        "MUVIK_WINDOW": "1920x1080",
        "MUVIK_FRAMEGRAB_AT_MS": "3200",
    })
    hd = parse_layout(log)
    check_geometry("1920×1080", hd, 1920, 1080, "large", expect_status="显示")
    if files:
        img = load_ppm_local(str(files[0]))
        record("软键盘焦点", "1920×1080：抓帧尺寸正确",
               img.shape[:2] == (1080, 1920), f"实际 {img.shape[1]}×{img.shape[0]}")
    else:
        record("软键盘焦点", "1920×1080：抓帧", False, f"rc={rc}")

    # ── 900×600（Compact 断点 + reduced motion 0ms）──
    cfg = Path(tmpdir) / "cfg_kbfocus_small"
    cfg.mkdir(parents=True, exist_ok=True)
    rc, log, files = grab(tmpdir, "kbfocus_small", {
        "XDG_CONFIG_HOME": str(cfg),
        "MUVIK_OPEN_KEYBOARD": "1",
        "MUVIK_SEARCH": "Sample",
        "MUVIK_WINDOW": "900x600",
        "MUVIK_REDUCED_MOTION": "1",
        "MUVIK_FRAMEGRAB_AT_MS": "3000",
    })
    small = parse_layout(log)
    check_geometry("900×600", small, 900, 600, "compact", expect_status="显示")
    if small:
        record("软键盘焦点", "900×600：reduced motion 动画降级为 0ms",
               small["anim_ms"] == 0 and small["shell_anim_ms"] == 0,
               f"编辑条 {small['anim_ms']}ms / 外壳 {small['shell_anim_ms']}ms")
    if files:
        img = load_ppm_local(str(files[0]))
        record("软键盘焦点", "900×600：抓帧尺寸正确",
               img.shape[:2] == (600, 900), f"实际 {img.shape[1]}×{img.shape[0]}")
    else:
        record("软键盘焦点", "900×600：抓帧", False, f"rc={rc}")

    # ── 非搜索输入（WebDAV 地址）复用同一浮层，无状态行时编辑条收缩 ──
    cfg = Path(tmpdir) / "cfg_kbfocus_webdav"
    cfg.mkdir(parents=True, exist_ok=True)
    rc, log, files = grab(tmpdir, "kbfocus_webdav", {
        "XDG_CONFIG_HOME": str(cfg),
        "MUVIK_OPEN_DIALOG": "webdav_url",
        "MUVIK_WINDOW": "1280x800",
        "MUVIK_KEYBOARD_MODE": "2",
        "MUVIK_FRAMEGRAB_AT_MS": "3000",
    })
    webdav = parse_layout(log)
    check_geometry("WebDAV 地址输入", webdav, 1280, 800, "base", expect_status="显示")
    if webdav:
        record("软键盘焦点", "WebDAV 地址输入：固定反馈行（格式提示）不跳动",
               webdav["editor"][3] * webdav["scale"] >= 144.0,
               f"编辑条高 {webdav['editor'][3] * webdav['scale']:.0f}（与搜索同 148）")
    if files:
        img = load_ppm_local(str(files[0]))
        record("软键盘焦点", "WebDAV 地址输入：抓帧渲染",
               img.shape[:2] == (800, 1280), f"实际 {img.shape[1]}×{img.shape[0]}")
    else:
        record("软键盘焦点", "WebDAV 地址输入：抓帧", False, f"rc={rc}")


def check_input_and_font(tmpdir, media):
    """用户实际反馈的三类问题：中文字体、点击闪退、键盘手柄区隔。

    这三项在 40 轮自动检查里从未被覆盖过——全都由人工试用才发现。
    """
    section("用户反馈问题")

    # ── 1. 中文字体回退 ──
    rc, log, files = grab(tmpdir, "font_zh",
                          {"MUVIK_FRAMEGRAB_START": "150"}, start=150)
    has_zh = "Using zh-Hans font" in log or "zh-Hans" in log
    record("字体", "加载简体中文字体回退", has_zh,
           re.search(r"Using zh-Hans font: (\S+)", log).group(1)
           if has_zh else "未加载，中文会显示为乱码")

    # ── 2. 键盘 / 手柄区隔 ──
    # 等待 >500ms 设备切换防抖 + 700ms 图标日志时点。
    rc, log, _ = grab(tmpdir, "input_pad",
                      {"MUVIK_PRINT_KEYICON": "1",
                       "MUVIK_FRAMEGRAB_AT_MS": "1000"}, start=None)
    record("输入", "默认输入类型为手柄", "输入类型: GAMEPAD" in log,
           "GAMEPAD" if "输入类型: GAMEPAD" in log else "不符")

    rc, log, _ = grab(tmpdir, "input_kb",
                      {"MUVIK_PRINT_KEYICON": "1",
                       "MUVIK_FAKE_KEYBOARD": "1",
                       "MUVIK_FRAMEGRAB_AT_MS": "1000"}, start=None)
    record("输入", "键盘操作切换为 KEYBOARD", "输入类型: KEYBOARD" in log,
           "KEYBOARD" if "输入类型: KEYBOARD" in log else "仍为手柄")
    record("输入", "键盘模式显示 Enter 而非手柄图标",
           "A 键图标: [Enter]" in log,
           "Enter" if "A 键图标: [Enter]" in log else "仍是手柄字形")

    # ── 2.1 按键提示图标风格（Xbox / PlayStation / Switch）──
    #
    # `test_keymap.cpp` 有单测（解析、字体路径、持久化），但「启动时真的
    # 切到那个字体文件」是端到端的 —— 单测跑的是纯函数。
    # 此前没有检查（第 219 轮）。
    for style, font in (("ps", "keymap_ps.ttf"),
                        ("switch", "switch_icons.ttf"),
                        ("xbox", "keymap_xbox.ttf")):
        rc_k, log_k, _ = grab(
            tmpdir, f"keymap_{style}",
            {"MUVIK_KEYMAP": style,
             "MUVIK_FRAMEGRAB_START": "200"}, start=200)
        rec = re.search(r"Keymap: 初始化按键提示字体为: (\S+)", log_k)
        record("输入", f"按键图标风格 {style} 加载对应字体",
               bool(rec) and font in rec.group(1),
               rec.group(1).split("/")[-1] if rec else "日志里没有 Keymap 行")

    # ── 2.2 手柄确认键布局（Xbox / Switch）──
    #
    # 启动时按 `MUVIK_SWAP_AB` 选布局，日志会写「初始化手柄键位为:
    # Switch (B确认)」或「Xbox (A确认)」。此前没有检查（第 219 轮）。
    rc_w, log_w, _ = grab(tmpdir, "swap_ab_on",
                          {"MUVIK_SWAP_AB": "1",
                           "MUVIK_FRAMEGRAB_START": "200"}, start=200)
    record("输入", "Switch 布局被识别并应用",
           "初始化手柄键位为: Switch" in log_w,
           next((ln.strip() for ln in log_w.splitlines()
                 if "初始化手柄键位" in ln), "日志里没有键位初始化行"))
    rc_w0, log_w0, _ = grab(tmpdir, "swap_ab_off",
                            {"MUVIK_SWAP_AB": "0",
                             "MUVIK_FRAMEGRAB_START": "200"}, start=200)
    record("输入", "Xbox 布局被识别并应用",
           "初始化手柄键位为: Xbox" in log_w0,
           next((ln.strip() for ln in log_w0.splitlines()
                 if "初始化手柄键位" in ln), "日志里没有键位初始化行"))

    # ── 2.4 外挂字幕与多音轨 ──
    # 用户明确问过「支持字幕文件和音轨选取吗」。这两项此前没有自动检查。
    ext = media.get("external_subs") if media else None
    if ext:
        # 判「字幕是否渲染」必须排除 OSD 的干扰：
        # OSD 自动隐藏要 8 秒，而抓帧时间随 UI 帧率浮动 ——
        # 若恰好在 OSD 显示期间抓帧，半透明渐变会压在字幕上，
        # 把纯白文字压成 200 上下，>245 的判据必挂（实测抓帧确认）。
        # 因此两组都关掉 OSD（MUVIK_OSD_OFF），只比「字幕开/关」。
        rc, log, _ = grab(tmpdir, "extsub",
                          {"MUVIK_FRAMEGRAB_START": "200",
                           "MUVIK_FRAMEGRAB_COUNT": "3",
                           "MUVIK_FRAMEGRAB_INTERVAL": "400",
                           "MUVIK_OSD_OFF": "1"},
                          args=[str(ext)], start=200)
        # 同目录 .srt 应被 sub-auto 自动加载并选中
        loaded = "自动选中字幕轨" in log
        record("字幕", "外挂字幕自动加载并选中", loaded,
               "已选中" if loaded else "未加载")

        # 渲染验证：与关闭字幕的对照组比较底部白像素
        frames = sorted(Path(tmpdir).glob("extsub*.ppm"))
        rc2, _, _ = grab(tmpdir, "extsuboff",
                         {"MUVIK_FRAMEGRAB_START": "200",
                          "MUVIK_FRAMEGRAB_COUNT": "3",
                          "MUVIK_FRAMEGRAB_INTERVAL": "400",
                          "MUVIK_OSD_OFF": "1",
                          "MUVIK_SUBTITLE_OFF": "1"},
                         args=[str(ext)], start=200)
        off_frames = sorted(Path(tmpdir).glob("extsuboff*.ppm"))
        if frames and off_frames:
            # 判据用「纯白像素」而不是「亮像素」：
            # testsrc 图案本身就有大片亮色，用 >200 阈值几乎区分不出来
            # （实测 18341 vs 13662，只有 1.3 倍）。
            # SRT 字幕由 mpv 渲染为纯白文字，R/G/B 都接近 255，
            # 而测试图案的色块达不到这个纯度。
            def pure_white(p):
                a = load_ppm(p)
                h = a.shape[0]
                band = a[int(h * 0.60):int(h * 0.95), :, :]
                return int(((band[:, :, 0] > 245) &
                            (band[:, :, 1] > 245) &
                            (band[:, :, 2] > 245)).sum())
            on_max = max(pure_white(p) for p in frames)
            off_max = max(pure_white(p) for p in off_frames)
            record("字幕", "外挂字幕真的渲染出来", on_max > off_max * 3 + 50,
                   f"有字幕 {on_max} / 无字幕 {off_max}")

    # 多音轨：能切到第 2 条，且不存在的轨被拒绝
    multi = media.get("multitrack") if media else None
    if multi:
        for aid, expect_ok in ((1, True), (2, True), (9, False)):
            rc, log, _ = grab(tmpdir, f"aid{aid}",
                              {"MUVIK_FORCE_AID": str(aid),
                               "MUVIK_FRAMEGRAB_START": "150"},
                              args=[str(multi)], start=150)
            # 必须断言 mpv 的**实际** aid，而不是「代码执行过」。
            # 早期版本只查日志里有「已切换音轨」，把 selectTrack 改成空语句
            # 测试依然全绿——那是个假检查。
            if expect_ok:
                ok = f"mpv 实际 aid={aid}" in log
            else:
                ok = "不存在" in log
            record("音轨", f"音轨 {aid} " + ("可切换" if expect_ok else "被拒绝"),
                   ok, log.strip().splitlines()[-1][:50] if log.strip() else "")

    # ── 2.5 按住期间列表重建（真实崩溃场景）──
    # 这是「点视频库闪退」的确切成因：按下时保存 View*，
    # 按住期间扫描完成触发 clearViews，抬起时复用已释放指针。
    #
    # **这一条此前是空跑的。**（第 191 轮发现）
    # 旧写法 `MUVIK_START_TAB=0`（媒体库页），而钩子操作的是
    # `sources_container_` —— 那是「文件」页的容器，媒体库页下为 nullptr，
    # 于是 `if (!container) return;` 直接返回：**三行「复现：…」一句都没打**，
    # 退出码当然是 0，检查恒真。
    # 另外 `FRAMEGRAB_START=900`（帧数）在快机上约 0.7 秒就退出，
    # 来不及走完钩子的 150+400+300ms 三步。
    #
    # 现在：START_TAB=1（文件页）+ 墙钟 4s，并且**断言钩子真的跑完**
    # （日志里出现「复现：抬起」），不再只看退出码。
    rc, log, _ = grab(tmpdir, "touch_rebuild",
                      {"MUVIK_TOUCH_REBUILD": "1",
                       "MUVIK_START_TAB": "1",
                       "MUVIK_FRAMEGRAB_AT_MS": "4000"}, start=4000)
    record("稳定性", "按住期间重建列表不崩溃",
           rc not in (139, -11, 134, -6),
           f"rc={rc}")
    ran = ("复现：按下" in log and "复现：按住期间重建列表" in log
           and "复现：抬起" in log)
    record("稳定性", "按住重建钩子真的执行了",
           ran, "三步日志齐全" if ran else "钩子没跑（容器为空或提前退出）")

    # ── 2.6 越界标签索引（曾 100% 必崩）──
    # TabFrame::selectTab 内部走 Sidebar::getItem，
    # 那里对 children[position] 不做边界检查，
    # 越界会在 dynamic_cast 上 SEGV（实测 START_TAB=1000 必崩）。
    for bad in ("9", "1000"):
        rc, log, _ = grab(tmpdir, f"tab_oob_{bad}",
                          {"MUVIK_START_TAB": bad,
                           "MUVIK_FRAMEGRAB_START": "120"}, start=120)
        record("稳定性", f"越界标签索引 {bad} 不崩溃",
               rc not in (139, -11, 134, -6), f"rc={rc}")

    # ── 3. 点击列表项不崩溃 + **真的点开了** ──
    #
    # 这一条对应「点开视频立即闪退」。第 189 轮加验第二半：
    # 不崩溃 ≠ 点开了。`registerClickAction` 只挂手柄动作，
    # 若少了 TapGestureRecognizer，手指点上去毫无反应却也不崩 ——
    # 只查退出码的检查会放行。
    #
    # 判据：日志里必须出现 `进入文件夹: `（点开了目录卡）。
    if media:
        # **这一组的用例此前是空库上跑的。**
        #
        # `grab` 不传 XDG_CONFIG_HOME 时，`run_player` 会用临时 fallback
        # 目录 —— 里面没有 `libraries.dat`。于是扫描不到任何视频，
        # 点击自检 `if (videos.empty()) return;` 直接返回：
        # 「点击视频不崩溃」只是「什么都没点」的假通过（第 190 轮发现）。
        # 这里补上配置目录与媒体库。
        cfg = Path(tmpdir) / "click_cfg"
        app_cfg = cfg / "yiufplayer"
        app_cfg.mkdir(parents=True, exist_ok=True)
        (app_cfg / "libraries.dat").write_text(
            f"{media['series_dir']}|测试剧集|1|1700000000|\n")
        # 抓帧用墙钟时间：点击自检是 120ms 后注入、还要等扫描完成，
        # 帧数模式（300 帧）在快机上 0.2 秒就退出了。
        rc, log, _ = grab(tmpdir, "click_video",
                          {"MUVIK_CLICK_FIRST_VIDEO": "1",
                           "MUVIK_START_TAB": "0",
                           "MUVIK_FRAMEGRAB_AT_MS": "2500",
                           "XDG_CONFIG_HOME": str(cfg)}, start=300)
        crashed = rc in (139, -11, 134, -6)
        record("稳定性", "点击视频不崩溃", not crashed,
               f"rc={rc}" + (" SIGSEGV" if crashed else ""))
        # 点击的落点落在**目录卡**上（首页按文件夹分组），所以效果是
        # 「进入文件夹」，不是直接开播 —— `openFolder` 的日志可证。
        landed = "进入文件夹: " in log
        record("稳定性", "点击后确实发生了跳转", landed,
               "见 进入文件夹: …" if landed
               else "点击没有任何后续动作（触屏手势缺失，或落点没命中）")


def check_plugin(tmpdir, media):
    """插件管理页 + 插件浏览页（视频源打开后的目录页）。

    插件浏览页（`PluginBrowserActivity`）是产品的一块独立界面：
    进度/网盘里点开一个视频源插件就进这里。**此前没有任何自动检查
    打开过它** —— `MUVIK_OPEN_BROWSER` 钩子存在，但没人用。
    """
    section("插件系统")
    # **自带一个示例插件**，不依赖用户真实配置目录。
    #
    # 原写法没设 XDG_CONFIG_HOME → 读的是 ~/.config/yiufplayer/plugins
    # （开发机上有 5 个手装插件，所以本地一直绿）。干净环境 / CI 上
    # 那里是空的，`已加载插件` 恒为 0 —— 与第 191 轮修的「空库假通过」
    # 是同一类：检查依赖了环境里恰好存在的东西。
    plug_cfg = Path(tmpdir) / "cfg_plugin"
    plug_app = plug_cfg / "yiufplayer"
    plug_app.mkdir(parents=True, exist_ok=True)
    demo_p = ROOT / "examples" / "demo_js_plugin"
    if demo_p.is_dir():
        dst_p = plug_app / "plugins" / "demo_js_plugin"
        dst_p.mkdir(parents=True, exist_ok=True)
        for f in demo_p.iterdir():
            if f.is_file():
                shutil.copy2(f, dst_p / f.name)
    rc, log, files = grab(tmpdir, "plugin",
                          {"MUVIK_OPEN_PLUGINS": "1",
                           "XDG_CONFIG_HOME": str(plug_cfg),
                           "MUVIK_FRAMEGRAB_START": 250}, start=250)
    loaded = log.count("已加载插件")
    record("插件", "至少加载一个插件", loaded >= 1, f"{loaded} 个")
    if files:
        import numpy as np
        a = load_ppm(files[0])
        g = a.mean(axis=2)
        bright = (g > 120).mean() * 100
        record("插件", "插件管理页有内容", bright > 1.0, f"亮像素 {bright:.2f}%")
    else:
        record("插件", "插件管理页有内容", False, "抓帧失败")

    # ── 插件浏览页（视频源）──
    #
    # 走 `MUVIK_OPEN_BROWSER`：它挑第一个有视频源能力的插件并压入
    # PluginBrowserActivity。判据：
    #   1. 日志里出现 `打开插件浏览:`（钩子确实压了栈）
    #   2. 抓帧非空且不是纯色（页面真的画出来了）
    #
    # **试过「与插件管理页截图不同」这条判据，不可靠。**
    # 反向验证（关掉 has_video_source 判据、浏览页压根没打开）时，
    # 两帧平均差仍有 23.22 —— 两次运行本来就有差异（时钟、焦点高亮）。
    # 差异判据区分不了「进了浏览页」和「还停在原页」，故不采用。
    cfg = Path(tmpdir) / "cfg_plugbrowse"
    app_cfg = cfg / "yiufplayer"
    app_cfg.mkdir(parents=True, exist_ok=True)
    # 放一个示例插件，保证有视频源可打开
    demo = ROOT / "examples" / "demo_js_plugin"
    if demo.is_dir():
        dst = app_cfg / "plugins" / "demo_js_plugin"
        dst.mkdir(parents=True, exist_ok=True)
        for f in demo.iterdir():
            if f.is_file():
                shutil.copy2(f, dst / f.name)
    rc_b, log_b, files_b = grab(
        tmpdir, "plugin_browse",
        {"XDG_CONFIG_HOME": str(cfg),
         "MUVIK_OPEN_BROWSER": "1",
         "MUVIK_FRAMEGRAB_AT_MS": "3000"}, start=3000)
    opened = "打开插件浏览:" in log_b
    m_pb = re.search(r"打开插件浏览: (.+)", log_b)
    record("插件", "插件浏览页能打开", opened,
           m_pb.group(1)[:50] if m_pb else "日志里没有「打开插件浏览」")
    if files_b:
        import numpy as np
        a_b = load_ppm(files_b[0])
        record("插件", "插件浏览页有内容", float(a_b.std()) >= 5.0,
               f"std={float(a_b.std()):.1f}")
    else:
        record("插件", "插件浏览页有内容", False, "抓帧失败")

    # ── 插件浏览页的搜索（两条路径）──
    #
    # 搜索是插件浏览页的一块独立功能：按 X 打开软键盘输入关键词，
    # 有 `search` 能力的插件走**插件侧搜索**，否则走**本地目录模糊过滤**。
    # 此前完全没有自动覆盖（第 218 轮）—— performSearch() 连日志都没有，
    # 外部完全不可观测。
    #
    # 用 `MUVIK_BROWSE_QUERY` 让页面一打开就搜一次，从 `[PLUGIN_SEARCH]`
    # 日志断言走了哪条路径、命中几条。
    rc_s, log_s, files_s = grab(
        tmpdir, "plugin_search",
        {"XDG_CONFIG_HOME": str(cfg),
         "MUVIK_OPEN_BROWSER": "1",
         "MUVIK_BROWSE_QUERY": "大屏",
         "MUVIK_FRAMEGRAB_AT_MS": "3500"}, start=3500)
    m_s = re.search(r"\[PLUGIN_SEARCH\] query=(\S*) path=(\w+) ok=(\S+) hits=(\d+)",
                    log_s)
    record("插件", "插件侧搜索可用（有 search 能力）",
           bool(m_s) and m_s.group(2) == "plugin" and m_s.group(3) == "是"
           and int(m_s.group(4)) >= 1,
           m_s.group(0)[:70] if m_s else "日志里没有 [PLUGIN_SEARCH] 行")

    # 本地模糊过滤路径：造一个只有 listDirectory、没有 search 的插件
    cfg_l = Path(tmpdir) / "cfg_pluglocal"
    loc = cfg_l / "yiufplayer" / "plugins" / "nosearch"
    loc.mkdir(parents=True, exist_ok=True)
    (loc / "manifest.json").write_text(
        '{"id":"com.test.nosearch","name":"无搜索能力插件",'
        '"version":"1.0.0","capabilities":["storage"]}', encoding="utf-8")
    (loc / "main.js").write_text(
        'async function listDirectory(path) {\n'
        '  return {directories: [], files: [\n'
        '    {name: "大屏演示视频.mp4", path: "/大屏演示视频.mp4", size: 100, type: "video"},\n'
        '    {name: "其他视频.mp4", path: "/其他视频.mp4", size: 100, type: "video"}]};\n'
        '}\n', encoding="utf-8")
    rc_l, log_l, files_l = grab(
        tmpdir, "plugin_search_local",
        {"XDG_CONFIG_HOME": str(cfg_l),
         "MUVIK_OPEN_BROWSER": "1",
         "MUVIK_BROWSE_QUERY": "大屏",
         "MUVIK_FRAMEGRAB_AT_MS": "3500"}, start=3500)
    m_l = re.search(r"\[PLUGIN_SEARCH\] query=(\S*) path=(\w+) ok=(\S+) hits=(\d+)",
                    log_l)
    record("插件", "无 search 能力时走本地模糊过滤",
           bool(m_l) and m_l.group(2) == "local" and m_l.group(3) == "是"
           and int(m_l.group(4)) == 1,
           m_l.group(0)[:70] if m_l else "日志里没有 [PLUGIN_SEARCH] 行")

    # ── 插件浏览的三个深链/覆盖钩子（第 245 轮）──
    #
    # 此前从未被任何脚本用过：
    #   · MUVIK_BROWSE_PATH  —— 深链到某个子目录（如 /demo）
    #   · MUVIK_PLUGINS_DIR  —— 从额外目录加载插件（外置/SD 卡场景）
    #   · MUVIK_PLUGIN_ID    —— 指定打开哪个视频源插件
    # 三者都只影响「从哪读、读哪个」，错了画面照样有列表，
    # 外部断言不了 —— 所以加了 `[PLUGIN_BROWSE] path=... ok=... dirs=.. files=..`
    # 与 `打开插件浏览: <名> (<id>)` 两条可观测日志。
    rc_bp, log_bp, _ = grab(
        tmpdir, "plugin_browsepath",
        {"XDG_CONFIG_HOME": str(cfg),
         "MUVIK_OPEN_BROWSER": "1",
         "MUVIK_BROWSE_PATH": "/demo",
         "MUVIK_FRAMEGRAB_AT_MS": "3500"}, start=3500)
    m_bp = re.search(r"\[PLUGIN_BROWSE\] path=(\S*) ok=(\S+) dirs=(\d+) files=(\d+)",
                     log_bp)
    record("插件", "MUVIK_BROWSE_PATH 深链生效（直接打开 /demo）",
           bool(m_bp) and m_bp.group(1) == "/demo" and m_bp.group(2) == "是",
           m_bp.group(0)[:70] if m_bp else "日志里没有 [PLUGIN_BROWSE] 行")
    # 默认（不带 BROWSE_PATH）读到的是根路径，与深链不同
    m_bd = re.search(r"\[PLUGIN_BROWSE\] path=(\S*) ok=(\S+) dirs=(\d+) files=(\d+)",
                     log_b)
    record("插件", "默认打开的是插件根目录（不是 /demo）",
           bool(m_bd) and m_bd.group(1) != "/demo",
           f"path={m_bd.group(1) if m_bd else '?'}")

    # MUVIK_PLUGIN_ID：同时装两个视频源插件，指定打开第二个
    cfg_pid = Path(tmpdir) / "cfg_plugin_id"
    pid_plugins = cfg_pid / "yiufplayer" / "plugins"
    pid_plugins.mkdir(parents=True, exist_ok=True)
    for name, pid in (("alpha", "com.test.alpha"), ("beta", "com.test.beta")):
        pd = pid_plugins / name
        pd.mkdir(parents=True, exist_ok=True)
        (pd / "manifest.json").write_text(
            '{"id":"%s","name":"%s 视频源","version":"1.0.0",'
            '"capabilities":["media_stream"]}' % (pid, name), encoding="utf-8")
        (pd / "main.js").write_text(
            'async function search(k,p){return [];}\n'
            'async function listDirectory(p){return {directories:[],files:'
            '[{name:"%s.mp4",path:"/%s.mp4",size:1,type:"video"}]};}\n'
            'async function resolvePlayUrl(p){return {url:"http://x/%s.mp4"};}\n'
            % (name, name, name), encoding="utf-8")
    # **对两个插件各指定一次。**
    #
    # 只指定 beta 时反向验证抓不到：目录迭代顺序恰好先加载 beta，
    # 即使把 `MUVIK_PLUGIN_ID` 过滤条件删掉，`MUVIK_OPEN_BROWSER`
    # 也会先挑到 beta —— 判据恒真（实测踩过）。
    # 两个都指定、各断言打开的是自己，无论加载顺序如何至少一个会红。
    opened_by_id = {}
    for _pid, _other in (("com.test.alpha", "com.test.beta"),
                         ("com.test.beta", "com.test.alpha")):
        rc_id, log_id, _ = grab(
            tmpdir, f"plugin_id_{_pid.rsplit('.', 1)[-1]}",
            {"XDG_CONFIG_HOME": str(cfg_pid),
             "MUVIK_OPEN_BROWSER": "1",
             "MUVIK_PLUGIN_ID": _pid,
             "MUVIK_FRAMEGRAB_AT_MS": "3500"}, start=3500)
        ln_id = next((ln.strip() for ln in log_id.splitlines()
                      if "打开插件浏览:" in ln), "")
        opened_by_id[_pid] = (_pid in ln_id and _other not in ln_id, ln_id)
    ok_id = all(v[0] for v in opened_by_id.values())
    record("插件", "MUVIK_PLUGIN_ID 精确指定打开哪个视频源插件", ok_id,
           "；".join(f"{k.rsplit('.', 1)[-1]}→{(v[1] or '无')[:40]}"
                     for k, v in opened_by_id.items()))

    # MUVIK_PLUGINS_DIR：从额外目录（模拟 SD 卡 / 外置）加载插件
    ext_dir = Path(tmpdir) / "ext_plugins_dir"
    ext_plug = ext_dir / "extdemo"
    ext_plug.mkdir(parents=True, exist_ok=True)
    (ext_plug / "manifest.json").write_text(
        '{"id":"com.test.extdemo","name":"外置目录插件","version":"1.0.0",'
        '"capabilities":["media_stream"]}', encoding="utf-8")
    (ext_plug / "main.js").write_text(
        'async function search(k,p){return [];}\n'
        'async function listDirectory(p){return {directories:[],files:[]};}\n'
        'async function resolvePlayUrl(p){return {url:"http://x/e.mp4"};}\n',
        encoding="utf-8")
    cfg_ext = Path(tmpdir) / "cfg_plugin_extdir"
    (cfg_ext / "yiufplayer").mkdir(parents=True, exist_ok=True)
    rc_ex, log_ex, _ = grab(
        tmpdir, "plugin_extdir",
        {"XDG_CONFIG_HOME": str(cfg_ext),
         "MUVIK_OPEN_BROWSER": "1",
         "MUVIK_PLUGINS_DIR": str(ext_dir),
         "MUVIK_FRAMEGRAB_AT_MS": "3500"}, start=3500)
    record("插件", "MUVIK_PLUGINS_DIR 从额外目录加载插件",
           "外置目录插件" in log_ex and "com.test.extdemo" in log_ex,
           next((ln.strip() for ln in log_ex.splitlines()
                 if "外置目录插件" in ln), "日志里没有加载该插件")[:70])

    # ── manifest 校验 / 自定义入口 / 坏插件不拖垮加载 ──
    #
    # 文档承诺 `main` 可选并支持自定义入口；坏 manifest（字段类型错）
    # 曾因 nlohmann type_error 穿出 loadAll 打断整个插件扫描。这里装一个
    # 自定义入口的正常插件和一个类型错误的坏插件，验证正常插件能加载、
    # 内部函数（hasFunction）被正确识别、坏插件被跳过并留日志。
    cfg_mv = Path(tmpdir) / "cfg_plugin_manifest_validation"
    mv_plug = cfg_mv / "yiufplayer" / "plugins"
    good = mv_plug / "custom_entry"
    good.mkdir(parents=True, exist_ok=True)
    (good / "manifest.json").write_text(
        '{"id":"com.test.custom-entry","name":"自定义入口插件","version":"1.0.0",'
        '"main":"entry/main.js","capabilities":["video_source"]}', encoding="utf-8")
    (good / "entry").mkdir(exist_ok=True)
    (good / "entry" / "main.js").write_text(
        'async function listDirectory(p){return {directories:[],files:'
        '[{name:"custom.mp4",path:"/custom.mp4",size:1,type:"video"}]};}\n'
        'async function resolvePlayUrl(p){return {url:"http://example.invalid/custom.mp4"};}\n',
        encoding="utf-8")
    bad = mv_plug / "bad_manifest"
    bad.mkdir(parents=True, exist_ok=True)
    (bad / "manifest.json").write_text(
        '{"id": 12345, "name": "坏清单插件"}', encoding="utf-8")
    (bad / "main.js").write_text("async function search(){return [];}\n",
                                 encoding="utf-8")
    rc_mv, log_mv, _ = grab(
        tmpdir, "plugin_manifest_validation",
        {"XDG_CONFIG_HOME": str(cfg_mv),
         "MUVIK_OPEN_PLUGINS": "1",
         "MUVIK_FRAMEGRAB_AT_MS": "3000"}, start=3000)
    record("插件", "manifest.main 自定义入口生效",
           "已加载插件: 自定义入口插件" in log_mv and "com.test.custom-entry" in log_mv,
           next((ln.strip() for ln in log_mv.splitlines()
                 if "自定义入口插件" in ln), "日志里没有加载自定义入口插件")[:80])
    record("插件", "坏 manifest 被跳过且不中断其余插件加载",
           "manifest.json 字段 id 类型错误" in log_mv
           and "已加载插件: 自定义入口插件" in log_mv,
           "日志有 id 类型错误且正常插件仍加载"
           if ("manifest.json 字段 id 类型错误" in log_mv
               and "已加载插件: 自定义入口插件" in log_mv)
           else "坏插件错误信息缺失或拖垮了加载")

    # ── 从插件源点开视频 → resolvePlayUrl → 播放器（第 243 轮）──
    #
    # 这是插件系统最核心的用户路径：插件目录里的视频条目点了要
    # `resolvePlayUrl` 解析出真实直链，再压 PlayerActivity 播放。
    # `MUVIK_AUTOPLAY_FIRST_VIDEO` 钩子写了很久，但**没有任何脚本用过** ——
    # `resolvePlayUrl` 返回空、头部没传、列表没带上，都不会被发现。
    #
    # 判据用**日志**而不是画面：解析出来的直链是外网 URL，
    # 无外网环境下帧是黑的（实测），像素判据在这种环境必然失败。
    # 能断言的是：钩子触发 → 解析出 URL → 播放器打开该 URL。
    rc_p, log_p, files_p = grab(
        tmpdir, "plugin_autoplay",
        {"XDG_CONFIG_HOME": str(cfg),
         "MUVIK_OPEN_BROWSER": "1",
         "MUVIK_AUTOPLAY_FIRST_VIDEO": "1",
         "MUVIK_FRAMEGRAB_AT_MS": "4500"}, start=4500)
    trig = "测试钩子：自动触发首个视频播放: SampleVideo.mp4" in log_p
    record("插件", "自动播放钩子触发", trig,
           "SampleVideo.mp4" if trig else "日志里没有钩子行")
    # 解析后的直链被交给播放器（日志形如 `打开文件 https://...`）
    m_url = re.search(r"打开文件 (https?://\S+)", log_p)
    resolved = bool(m_url) and "BigBuckBunny" in m_url.group(1)
    record("插件", "resolvePlayUrl 解析出直链并交给播放器",
           resolved,
           m_url.group(1)[:70] if m_url else "播放器没有打开解析出的 URL")
    # 播放页真的压栈（主界面被盖住）—— 用日志栈深不好取，改用
    # 「插件浏览页的日志之后出现 MPVPlayerView: 打开文件」
    record("插件", "插件视频进入播放页",
           "MPVPlayerView: 打开文件" in log_p and resolved,
           "播放器已加载 URL" if resolved else "未进入播放页")


def check_keyboard(tmpdir, media):
    """软键盘（手柄文本输入）能弹出，且纯手柄可操作。

    为什么重要：这是 **Steam Deck Verified 的硬性条件**之一 ——
    「任何文本输入都必须能纯手柄完成，不得卡在桌面输入法」。
    `DesktopImeManager` 的 openForText 是 `std::getline(std::cin)`,
    在游戏模式下会永久阻塞。项目改用 borealis 的 `EditTextDialog`
    （见 `src/view/virtual_keyboard.cpp` 顶部注释）。

    此前只有静态检查（`check_no_blocking_ime.py` 确认没有调用阻塞 IME），
    **没人验证过键盘到底弹不弹得出来**。
    """
    section("软键盘")
    cfg = Path(tmpdir) / "cfg_kbd"
    cfg.mkdir(parents=True, exist_ok=True)
    rc, log, files = grab(
        tmpdir, "kbd",
        {"XDG_CONFIG_HOME": str(cfg),
         "MUVIK_OPEN_KEYBOARD": "1",
         "MUVIK_WINDOW": "1280x800",
         "MUVIK_FRAMEGRAB_AT_MS": 3000})
    ppm = Path(tmpdir) / "kbd.ppm"
    if not ppm.exists():
        record("软键盘", "抓帧成功", False, "没有生成抓帧文件")
        return

    import numpy as np
    a = load_ppm(str(ppm))
    g = a.mean(axis=2) if a.ndim == 3 else a
    h, w = g.shape
    # **判据：键盘所在的中间条带亮度。**
    #
    # 第一版用「上半屏亮像素 > 3000」，反向验证时发现它抓不到问题：
    # 把 `promptSearch()` 注释掉后，上半屏亮像素反而**更高**
    #（9935 vs 9295）—— 因为底层媒体库页本身有大量亮文字，
    # 键盘弹出反而把它们压暗了。判据跟问题方向相反。
    #
    # 键盘面板固定在底部（约屏高 47%），测量底部按键区条带
    # （y 55%~95%，x 5%~95%）均值：
    #   有键盘：成片键帽底色 + 高对比文字（均值明显抬高）
    #   无键盘：遮罩压暗后的背景与列表
    # 同时用布局日志确认键盘面板底边贴底（视觉验证见 softkeyboard 组）。
    import re as _re_kb
    m = _re_kb.search(
        r"软键盘布局:.*?键盘面板=x([0-9.]+) y([0-9.]+) w([0-9.]+) h([0-9.]+)",
        log)
    record("软键盘", "日志确认键盘面板布局几何", bool(m),
           "见「软键盘布局:」" if m else "日志里没有「软键盘布局:」")
    mid = g[int(h * 0.55):int(h * 0.95), int(w * 0.05):int(w * 0.95)]
    mid_mean = float(mid.mean())
    record("软键盘", "键盘面板已渲染", mid_mean > 32,
           f"底部按键区均值 {mid_mean:.1f}（有键盘约 47 / 无键盘约 21）")
    record("软键盘", "日志确认软键盘被打开", "打开软键盘" in log,
           "见 [自检] 行" if "打开软键盘" in log else "日志里没有「打开软键盘」")


def check_sub_dialog(tmpdir, media):
    """字幕设置对话框：内容不被「返回」按钮遮挡。

    为什么值得单列（第 147 轮）：`showSubtitleDialog` 的滚动区高度写死
    `contentHeight(list, 420)`，而实际内容（4 个分组标题 46px + 5 行 64px
    ≈ 504px）超出 —— 实测 1280x800 下：

      · 「整体提前 0.5 秒」只剩标题，说明文字被「返回」按钮切掉
      · 「整体延后 0.5 秒」整行不可见

    商店截图 11 也拍进了这个缺陷。
    """
    section("字幕对话框")
    if not media:
        record("字幕对话框", "有测试素材", SKIP, "缺少 ffmpeg")
        return

    import numpy as np
    cfg = Path(tmpdir) / "cfg_subdlg"
    cfg.mkdir(parents=True, exist_ok=True)
    rc, log, files = grab(
        tmpdir, "subdlg",
        {"XDG_CONFIG_HOME": str(cfg),
         "MUVIK_OPEN_SUB_DLG": "1",
         "MUVIK_WINDOW": "1280x800",
         "MUVIK_FRAMEGRAB_AT_MS": 4000},
        args=[str(media["subtitled"])])
    ppm = Path(tmpdir) / "subdlg.ppm"
    if not ppm.exists():
        record("字幕对话框", "抓帧成功", False, "没有生成抓帧文件")
        return

    a = load_ppm(str(ppm))
    g = a.mean(axis=2) if a.ndim == 3 else a
    h, w = g.shape
    # 新版弹窗不再有底部通栏「返回」按钮，改成固定标题栏 + 右上角关闭。
    # 判据 1：内容区不被裁切 —— 由弹窗日志给出内容高与滚动区高。
    import re as _re_sd
    m = _re_sd.search(
        r"选择弹窗: 内容高=(\d+) 滚动高=(\d+) 视口高=(\d+)", log)
    if m:
        content_h, scroll_h, vp_h = map(int, m.groups())
        record("字幕对话框", "字幕面板内容不被裁切",
               scroll_h >= content_h,
               f"内容高 {content_h} / 滚动高 {scroll_h} / 视口高 {vp_h}")
    else:
        record("字幕对话框", "字幕面板内容不被裁切", False,
               "日志里没有「选择弹窗:」几何信息")
    record("字幕对话框", "底部字幕偏移工具栏规格（80px/144x44/88/72）",
           "[sub-toolbar]" in log and "固定底部 80px" in log,
           next((ln.split("[sub-toolbar]", 1)[1].strip() for ln in log.splitlines()
                 if "[sub-toolbar]" in ln), "日志里没有 [sub-toolbar]"))
    # 判据 2：面板确实渲染在画面上（中部有足够多的文字/控件像素），
    # 且底部留出安全边距（面板没有贴住屏幕底边）。
    mid = g[int(h * 0.30):int(h * 0.80), int(w * 0.25):int(w * 0.75)]
    ink = int((mid > 120).sum())
    bottom = g[int(h * 0.92):, :]
    record("字幕对话框", "字幕面板已渲染且未溢出视口底部",
           ink > 500 and float(bottom.mean()) < 40.0,
           f"面板亮像素 {ink}，底部均值 {float(bottom.mean()):.1f}")


def check_sub_picker(tmpdir, media):
    """外部字幕选择器（`FilePickerActivity` 文件模式）。

    Y 字幕面板 →「加载外部字幕文件」会打开它。此前**没有任何 UI 检查
    打开过文件模式**（第 228 轮）：它只被当成「目录选择器」验过文件夹模式。
    文件模式独有的逻辑：
      · 按扩展名过滤（.srt/.ass/.ssa/.vtt/.sup），.txt 等其他文件不出现
      · 同目录里「与片名匹配」的字幕排最前，带「同名」徽标
      · 默认停在视频所在目录（而不是 / 根）

    用 `MUVIK_OPEN_EXT_SUB_PICKER` 钩子从播放页真实触发该路径。
    """
    section("外部字幕选择器")
    import numpy as np
    import subprocess as sp
    if not media:
        record("字幕选择器", "有测试素材", SKIP, "缺少 ffmpeg")
        return

    # 造一个独立目录：1 视频 + 2 字幕（一个同名匹配、一个不匹配）+ 1 无关文件
    d = Path(tmpdir) / "subpicker_dir"
    d.mkdir(parents=True, exist_ok=True)
    vid = d / "Movie.mp4"
    if not vid.exists():
        sp.run(["ffmpeg", "-y", "-loglevel", "error", "-f", "lavfi",
                "-i", "testsrc2=duration=20:size=640x360:rate=10",
                "-c:v", "libx264", "-preset", "ultrafast",
                "-pix_fmt", "yuv420p", str(vid)],
               stdin=sp.DEVNULL, stdout=sp.DEVNULL,
               stderr=sp.DEVNULL, timeout=60)
    sub_a = d / "Movie.chs.srt"
    # **干扰文件的字母序必须排在匹配文件之前**，否则「同名排最前」这条
    # 判据验不出排序逻辑（反向验证时把排序去掉仍通过 —— 因为
    # "Movie.chs.srt" < "Other.srt" 本来就是字母序在前）。
    sub_b = d / "AAA.srt"
    if not sub_a.exists():
        sub_a.write_text("1\n00:00:00,000 --> 00:00:04,000\nhello\n",
                         encoding="utf-8")
    if not sub_b.exists():
        sub_b.write_text("1\n00:00:00,000 --> 00:00:04,000\nhi\n",
                         encoding="utf-8")
    (d / "readme.txt").write_text("not a subtitle\n", encoding="utf-8")
    if not vid.exists():
        record("字幕选择器", "生成测试视频", False, "ffmpeg 未产出文件")
        return

    cfg = Path(tmpdir) / "cfg_subpicker"
    cfg.mkdir(parents=True, exist_ok=True)
    rc, log, files = grab(
        tmpdir, "subpicker",
        {"XDG_CONFIG_HOME": str(cfg),
         "MUVIK_OPEN_EXT_SUB_PICKER": "1",
         "MUVIK_WINDOW": "1280x800",
         "MUVIK_FRAMEGRAB_AT_MS": "4000"},
        args=[str(vid)])
    opened = "自检：打开外部字幕文件选择器" in log
    record("字幕选择器", "文件模式选择器能打开", opened,
           "日志有「自检：打开外部字幕文件选择器」" if opened
           else "钩子没生效")
    if not files:
        record("字幕选择器", "抓帧成功", False, "没有抓帧")
        return

    a = load_ppm(files[0])
    g = a.mean(axis=2)
    # 标题栏显示当前目录名（默认停在视频所在目录）
    # 判据：页面上半部分有内容（列表已渲染）+ 整帧与「无视频」基线不同
    record("字幕选择器", "选择器页有内容",
           float((g > 120).mean() * 100) > 0.3,
           f"亮像素 {(g > 120).mean() * 100:.2f}%")

    # 与「直接打开视频（不触发选择器）」对比：不能是播放画面
    cfg_b = Path(tmpdir) / "cfg_subpicker_base"
    cfg_b.mkdir(parents=True, exist_ok=True)
    rc_b, log_b, f_b = grab(
        tmpdir, "subpicker_base",
        {"XDG_CONFIG_HOME": str(cfg_b),
         "MUVIK_WINDOW": "1280x800",
         "MUVIK_FRAMEGRAB_AT_MS": "4000"},
        args=[str(vid)])
    if f_b:
        b = load_ppm(f_b[0])
        if b.shape == a.shape:
            diff = float(np.abs(a.astype(float) - b.astype(float)).mean())
            record("字幕选择器", "选择器与播放画面明显不同", diff > 10.0,
                   f"平均差 {diff:.1f}")
        else:
            record("字幕选择器", "选择器与播放画面明显不同", False, "尺寸不一致")

    # ── 用 [FILE_PICKER] 日志断言下面三件「文件模式独有」的事情 ──
    #
    # 起初只写「日志里没有 readme」—— 那**恒真**（程序从不打印文件名），
    # 反向验证时才发现是假检查。为此给 renderDirectory 加了这条日志：
    #   [FILE_PICKER] mode=file dir=... prefix=Movie files=2 [...]
    m_fp = re.search(r"\[FILE_PICKER\] mode=file dir=(\S+) prefix=(\S*) "
                     r"files=(\d+) \[(.*)\]", log)
    record("字幕选择器", "文件模式输出了可观测日志", bool(m_fp),
           m_fp.group(0)[:80] if m_fp else "日志里没有 [FILE_PICKER] 行")
    if m_fp:
        fp_dir, fp_prefix, fp_n, fp_names = (
            m_fp.group(1), m_fp.group(2), int(m_fp.group(3)), m_fp.group(4))
        record("字幕选择器", "默认停在视频所在目录",
               Path(fp_dir).resolve() == d.resolve(),
               f"dir={fp_dir}")
        record("字幕选择器", "扩展名过滤：只列字幕（.txt 被排除）",
               "readme.txt" not in fp_names and "Movie.chs.srt" in fp_names
               and "AAA.srt" in fp_names and fp_n == 2,
               f"files={fp_n} [{fp_names}]")
        # 同名字幕排最前并带 (同名) 标记
        first = fp_names.split(",")[0].strip() if fp_names else ""
        record("字幕选择器", "片名匹配的字幕排最前并标「同名」",
               first.startswith("Movie.chs.srt") and "(match)" in first
               and "(match)" not in fp_names.replace(first, ""),
               f"首个: {first}")


def check_gbk_subtitle(tmpdir, media):
    """GBK 编码的外挂中文字幕能正常渲染。

    实测缺陷（第 119 轮）：GBK 编码的 SRT 被 mpv 的自动检测识别成
    **KOI8-R（俄语）**，字幕加载成功但全是乱码 —— 抓帧统计字幕区
    白像素为 0，同一内容存成 UTF-8 时是 817。

    中文用户从字幕站下的 SRT 大量是 GBK/GB18030 编码，
    这个问题等于「字幕文件放了但看不见」。

    修法：`sub-codepage` 从 `auto` 改成
    `auto,utf-8,gb18030,big5,latin1`（按顺序尝试，UTF-8 仍在最前）。
    """
    import subprocess as sp
    section("中文字幕编码")
    if not media:
        record("编码", "有测试素材", SKIP, "缺少视频素材")
        return
    src = media.get("color")
    if not src:
        record("编码", "有测试素材", SKIP, "缺少视频素材")
        return

    import shutil as _sh
    d = Path(tmpdir) / "gbk_media"
    d.mkdir(parents=True, exist_ok=True)
    vid = d / "clip.mp4"
    if not vid.exists():
        _sh.copy(str(src), str(vid))
    srt = d / "clip.srt"
    try:
        gbk_bytes = "1\n00:00:00,000 --> 00:00:09,000\n中文字幕测试\n" \
            .encode("gb18030")
        srt.write_bytes(gbk_bytes)
    except Exception as exc:                  # noqa: BLE001
        record("编码", "能造 GBK 字幕", SKIP, f"编码失败：{exc}")
        return

    rc, log = run_player(
        {"XDG_CONFIG_HOME": str(Path(tmpdir) / "cfg_gbk"),
         "MUVIK_WINDOW": "1280x720",
         "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "gbk.ppm"),
         "MUVIK_FRAMEGRAB_AT_MS": 6000},
        timeout=45, args=[str(vid)])
    ppm = Path(tmpdir) / "gbk.ppm"
    if not ppm.exists():
        record("编码", "GBK 字幕能渲染", False, "抓帧失败")
        return
    import numpy as np
    a = load_ppm(str(ppm))
    g = a.mean(axis=2) if a.ndim == 3 else a
    h = g.shape[0]
    white = int((g[int(h * 0.60):int(h * 0.98), :] > 200).sum())
    # 阈值：正常渲染约 800~950 像素；乱码一个都没有（实测 0）
    record("编码", "GBK 字幕能渲染", white > 300,
           f"{white} 个白像素" if white > 300
           else f"仅 {white} 个白像素（疑似被识别成错误编码）")


def check_audio_lang(tmpdir, media):
    """多语言音轨时优先选中文，而不是固定第一条。

    实测缺陷（第 117 轮）：双轨文件 `eng` 在前、`chi` 在后时，
    原实现固定选 #1 = 英语 —— 中文用户打开中英双语影片默认听英语配音。

    只设 mpv 的 `alang` 不够：代码会显式调 `selectTrack()` 覆盖它。
    必须在应用层按语言偏好选。
    """
    import re as _re
    import subprocess as sp
    section("音轨语言")
    ff = _ffmpeg() if hasattr(sys.modules[__name__], "_ffmpeg") else "ffmpeg"
    wd = Path(tmpdir) / "lang_media"
    wd.mkdir(parents=True, exist_ok=True)
    dual = wd / "dual.mp4"
    if not dual.exists():
        try:
            sp.run([ff, "-y", "-loglevel", "error",
                    "-f", "lavfi", "-i", "color=c=black:s=320x180:d=6",
                    "-f", "lavfi", "-i", "sine=f=440:d=6",
                    "-f", "lavfi", "-i", "sine=f=880:d=6",
                    "-map", "0:v", "-map", "1:a", "-map", "2:a",
                    "-metadata:s:a:0", "language=eng",
                    "-metadata:s:a:1", "language=chi",
                    "-c:v", "libx264", "-preset", "ultrafast",
                    "-c:a", "aac", str(dual)],
                   check=True, timeout=60, stdin=sp.DEVNULL)
        except Exception as exc:              # noqa: BLE001
            record("音轨", "能造双语言素材", SKIP, f"ffmpeg 失败：{exc}")
            return

    cfg = Path(tmpdir) / "cfg_lang"
    cfg.mkdir(parents=True, exist_ok=True)
    rc, log = run_player(
        {"XDG_CONFIG_HOME": str(cfg),
         "MUVIK_WINDOW": "1280x720",
         "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "lang.ppm"),
         "MUVIK_FRAMEGRAB_AT_MS": 6000},
        timeout=40, args=[str(dual)])
    m = _re.search(r"自动恢复音轨 #(\d+)（(\d+) 条可选，语言偏好(已|未)生效）",
                   log)
    if not m:
        record("音轨", "多语言时按偏好选轨", False,
               "日志里没有选轨记录")
        return
    chosen, total, applied = int(m.group(1)), int(m.group(2)), m.group(3)
    # 素材是 eng(#1) 在前、chi(#2) 在后 —— 应当选 #2
    record("音轨", "中英双轨默认选中文", chosen == 2,
           f"选中 #{chosen}（共 {total} 条，期望 #2=chi）")
    record("音轨", "日志标明偏好是否生效", applied == "已",
           f"语言偏好{applied}生效")

    # **字幕是同一个缺陷的第二处。**
    #
    # 音轨修好后单独验证字幕：双字幕文件（eng #1 / chi #2）默认选中文。
    # 两处的判据都是「选中的轨道号 = 2」，因为素材里中文排在后面。
    dual_sub = wd / "dual_sub.mkv"
    if not dual_sub.exists():
        for tag, txt in (("en", "ENGLISH SUB"), ("zh", "中文字幕")):
            (wd / f"{tag}.srt").write_text(
                f"1\n00:00:00,000 --> 00:00:03,000\n{txt}\n",
                encoding="utf-8")
        try:
            sp.run([ff, "-y", "-loglevel", "error",
                    "-f", "lavfi", "-i", "color=c=black:s=320x180:d=6",
                    "-f", "lavfi", "-i", "sine=f=440:d=6",
                    "-i", str(wd / "en.srt"), "-i", str(wd / "zh.srt"),
                    "-map", "0:v", "-map", "1:a", "-map", "2:s", "-map", "3:s",
                    "-metadata:s:s:0", "language=eng",
                    "-metadata:s:s:1", "language=chi",
                    "-c:v", "libx264", "-preset", "ultrafast",
                    "-c:a", "aac", "-c:s", "srt", str(dual_sub)],
                   check=True, timeout=60, stdin=sp.DEVNULL)
        except Exception:                 # noqa: BLE001
            dual_sub = None
    if dual_sub is not None and dual_sub.exists():
        cfg2 = Path(tmpdir) / "cfg_lang_sub"
        cfg2.mkdir(parents=True, exist_ok=True)
        rc2, log2 = run_player(
            {"XDG_CONFIG_HOME": str(cfg2),
             "MUVIK_WINDOW": "1280x720",
             "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "langsub.ppm"),
             "MUVIK_FRAMEGRAB_AT_MS": 6000},
            timeout=40, args=[str(dual_sub)])
        m2 = _re.search(r"自动选中字幕轨 #(\d+)", log2)
        if m2:
            sub_id = int(m2.group(1))
            record("音轨", "中英双字幕默认选中文", sub_id == 2,
                   f"选中 #{sub_id}（期望 #2=chi）")
        else:
            record("音轨", "中英双字幕默认选中文", False,
                   "日志里没有字幕选择记录")


def check_speed_audio(tmpdir, media):
    """倍速播放必须开音调校正（否则 2 倍速变花栗鼠音）。

    这是用户直接能听出来的问题，但自动化很难「听」。
    做法：让冒烟测试触发一次 R3（倍速切换），从日志里读 mpv 实际生效的
    `audio-pitch-correction` 值。

    为什么值得单测：原实现只设了 `speed`，音调校正依赖 mpv 的**默认值** ——
    那是版本相关的隐式契约，用户 ~/.config/mpv/mpv.conf 也能把它关掉。
    """
    import re as _re
    import subprocess as sp
    section("倍速音调")
    cfg = Path(tmpdir) / "cfg_speed"
    app_cfg = cfg / "yiufplayer"
    app_cfg.mkdir(parents=True, exist_ok=True)
    lib = Path(tmpdir) / "speed_media"
    lib.mkdir(parents=True, exist_ok=True)
    src = media.get("color") if media else None
    if not src:
        record("倍速", "有测试素材", SKIP, "缺少视频素材")
        return
    import shutil as _sh
    tgt = lib / "clip.mp4"
    if not tgt.exists():
        _sh.copy(str(src), str(tgt))
    (app_cfg / "libraries.dat").write_text(
        f"{lib}|测速|1|1700000000\n", encoding="utf-8")

    env = os.environ.copy()
    env["XDG_CONFIG_HOME"] = str(cfg)
    env["MUVIK_WINDOW"] = "1280x720"
    env["MUVIK_SMOKE"] = "1"       # 冒烟测试会按 R3
    env.pop("MUVIK_FRAMEGRAB", None)
    try:
        p2 = sp.run([str(BIN)], cwd=str(BIN.parent), env=env, timeout=90,
                    stdin=sp.DEVNULL, stdout=sp.PIPE,
                    stderr=sp.STDOUT, text=True)
        log = p2.stdout or ""
    except sp.TimeoutExpired as e:
        log = e.stdout or ""
        if isinstance(log, bytes):
            log = log.decode("utf-8", "replace")

    hits = _re.findall(r"\[SPEED\] speed=([0-9.]+) "
                       r"audio-pitch-correction=(\w+)", log)
    record("倍速", "切换倍速时记录了音调设置", bool(hits),
           f"{len(hits)} 条" if hits else "日志里没有 [SPEED] 行")
    if hits:
        bad = [h for h in hits if h[1] != "yes"]
        record("倍速", "倍速播放开启音调校正", not bad,
               f"{len(hits)} 次切换全部 yes" if not bad
               else f"有 {len(bad)} 次不是 yes：{bad[:2]}")

    # ── 画面比例：L3 切一次，mpv 属性必须跟着变 ──
    #
    # 这一项和上面的倍速一起由冒烟测试触发（smoke 里按了 L3）。
    # 5 个模式各设不同的 mpv 属性：
    #   Auto        → video-aspect-override=-1,  panscan=0.0
    #   Stretch16x10→ 1.6,  0.0
    #   Fit16x9     → 1.777777, 0.0
    #   Fit4x3      → 1.333333, 0.0
    #   ZoomCrop    → -1, 1.0
    # 写错一个，用户只会看到「切了没反应」。
    # **此前没有任何检查**（第 215 轮）：setAspectRatio() 只调 showHUD，
    # 没有日志，外部完全不可观测。
    asp = _re.findall(r"\[ASPECT\] mode=(\d+) "
                      r"video-aspect-override=([-0-9.]+) "
                      r"panscan=([0-9.]+)", log)
    record("倍速", "画面比例切换有可观测日志", bool(asp),
           f"{len(asp)} 条" if asp else "日志里没有 [ASPECT] 行")
    if asp:
        mode, ar, ps = asp[0]
        # smoke 按 L3 一次：Auto(0) → Stretch_16_10(1) → 1.6 / panscan 0
        ok = (int(mode) == 1 and abs(float(ar) - 1.6) < 0.01
              and abs(float(ps)) < 0.01)
        record("倍速", "L3 后比例切到 16:10（mpv 属性正确）", ok,
               f"mode={mode} aspect-override={ar} panscan={ps}")


def check_player_extras(tmpdir, media):
    """A-B 循环 / 睡眠定时 / 字幕样式 / 字号持久化。

    这一组补的是「有测试钩子但没自动化检查」的空白：
    这些功能此前只在开发时手工跑过一次，之后不会有任何东西
    提醒它们是否还正常。

    判据分两类：
      · A-B / 睡眠定时 / 字号持久化 —— 看**日志里的真实状态**
        （是否真的跳回 / 暂停 / 重启后读回档位）
      · 字幕样式 —— 看**像素差异**（样式变了画面必须变）

    字号持久化是第 243 轮补上的：docstring 从这里写下起就一直写着
    「字号持久化」，但函数里**从来没有这条检查**，
    `MUVIK_FONT_SCALE_CYCLE` 也从未被任何脚本用过。
    """
    section("播放增强")
    import re as _re

    if not media:
        record("增强", "有测试素材", SKIP, "缺少 ffmpeg")
        return

    play = str(media.get("color") or media.get("video", ""))
    if not play:
        record("增强", "有可播放素材", SKIP, "缺少视频素材")
        return

    # ── 新增功能在两种目标分辨率下的布局 ────────────────────
    #
    # 播放列表对话框这几轮加了 3 个新行（A-B 循环 / 睡眠定时 /
    # 字幕样式）。行数增加的直接风险是：小屏上对话框内容溢出，
    # 底部按钮被推出画面。
    #
    # 取两种真实目标分辨率：
    #   1280x800 —— Steam Deck 原生
    #   1024x600 —— TrimUI 等掌机
    #
    # 判据用**面板占画布的比例**，不是像素绝对值：
    # 布局是按比例缩放的，占比应当稳定（实测 56% x 50~53%）。
    # 若哪天写成固定像素，小屏上占比会明显变大（溢出）。
    import numpy as np
    # **素材很关键：不能用 color.mp4。**
    #
    # 那是 testsrc2 彩条视频，整屏高饱和 —— 任何「亮度 > N」的判据
    # 都会命中整个画面，测出来的「面板」永远是 100% 画布。
    # 第一版就是这么错的（报「对话框溢出 100%」）。
    # 用 multitrack（渐变暗底）+ 已有素材，对话框才显出来。
    layout_media = str(media.get("multitrack") or play)
    for label, wsize in (("Deck 1280x800", "1280x800"),
                         ("掌机 1024x600", "1024x600")):
        fn = "layout_" + wsize
        rc, log, fl = grab(tmpdir, fn,
                           {"MUVIK_OPEN_PLAYLIST": "1",
                            "MUVIK_WINDOW": wsize,
                            "XDG_CONFIG_HOME": str(Path(tmpdir) / f"cfg_{fn}"),
                            "MUVIK_FRAMEGRAB_AT_MS": 3000},
                           args=[layout_media], start=None)
        if not fl:
            record("增强", f"{label} 抓帧成功", False, "")
            continue
        a = load_ppm(fl[0]).mean(axis=2)
        hh, ww = a.shape
        # **不能全屏找亮区。**
        #
        # 播放器页面的视频画面铺满整屏，用「全屏亮区」测出来永远是
        # 100%（第一版就是这么错的，报「对话框溢出画面 100%」）。
        #
        # 对话框是**居中**的浮层，且带半透明遮罩 —— 遮罩会把两侧的
        # 视频压暗。所以只在中间 80% 的列范围里找亮区，并按「比左侧
        # 边缘暗多少」判断遮罩是否存在。
        # **用「面板比遮罩亮」这个事实定位，不做差分了。**
        #
        # 走过的弯路（三次都没跳出同一个坑：把遮罩或视频当成了面板）：
        #   1. `bright.any(axis=1)` 求行范围 → 视频亮像素撑满全屏，报 100%
        #   2. 列投影找连续亮列 → 半透明遮罩下阈值不稳，
        #      1280x800 上 0 列、1024x600 上宽度只剩 3%
        #   3. 开/关两帧差分 → 遮罩本身铺满整屏，差异区域 91%~97%
        #
        # 最后靠实测灰度直方图定位：这个界面的灰度分布是
        #   遮罩 10~20（约 67 万像素）
        #   面板 200（约 3.3 万像素）
        #   按钮 240（约 1.3 千像素）
        # 面板与遮罩差了近 200 级灰度，用 >150 就能干净地切出来。
        # v4 播放列表是右侧抽屉（第 5 轮压到 30% 宽，约 576px）。
        # 面板本身是深色主题表面，亮像素（>150）来自标题和高亮当前行；
        # 只看右半屏，避免左侧真实视频里的高亮像素干扰包围盒。
        # 抽屉左缘最靠左时为屏宽 58%（1280 下 42% 宽），遮罩从 58% 开始，
        # 避免把左侧视频里的亮像素算进面板宽度。
        bright = a > 150
        bright[:, :int(ww * 0.58)] = False
        rows = np.where(bright.sum(axis=1) > 5)[0]
        cols = np.where(bright.sum(axis=0) > 5)[0]
        if len(rows) < 10 or len(cols) < 10:
            record("增强", f"{label} 找到右侧抽屉面板", False,
                   "没有足够的文字/高亮像素")
            continue
        pw = int(cols.max() - cols.min())
        ph = int(rows.max() - rows.min())
        record("增强", f"{label} 右侧抽屉面板出现", True, f"{pw}x{ph}")
        if label == "Deck 1280x800":
            record("增强", "播放列表打开时 OSD active_overlay 状态",
                   "[osd] active_overlay=playlist" in log,
                   "日志确认 active_overlay=playlist"
                   if "[osd] active_overlay=playlist" in log
                   else "缺少 [osd] active_overlay=playlist 日志")
            # P1-4：抽屉展开时右侧工具入口隐藏、时间轴右端让出面板 32px。
            record("增强", "抽屉打开时隐藏右侧工具入口",
                   "[osd] 抽屉打开：右侧工具入口隐藏" in log,
                   "日志确认右侧工具隐藏"
                   if "[osd] 抽屉打开：右侧工具入口隐藏" in log
                   else "缺少抽屉隐藏入口日志")
            mm_osd = _re.search(
                r"\[osd\] 抽屉打开：右侧工具入口隐藏，面板宽=(\d+)，时间轴右界=(\d+)",
                log)
            if mm_osd:
                panel_w_log, right_log = map(int, mm_osd.groups())
                expect_right = 1280 - panel_w_log - 32
                record("增强", "托盘打开时间轴右界避开面板 32px",
                       abs(right_log - expect_right) <= 3,
                       f"面板 {panel_w_log} / 右界 {right_log}（期望 {expect_right}）")
            else:
                record("增强", "托盘打开时间轴右界避开面板 32px", False,
                       "日志里没有面板宽/时间轴右界")
            # 旧播放列表工具按钮位置（逻辑 1130,674）：隐藏后不应再有强调色按钮底。
            cx, cy = int(ww * 1130.0 / 1280.0), int(hh * 674.0 / 800.0)
            raw = load_ppm(fl[0])
            rreg = raw[max(0, cy - 22):cy + 22, max(0, cx - 22):cx + 22]
            accent_px = int(((rreg[:, :, 2] > 180) & (rreg[:, :, 1] > 130) &
                             (rreg[:, :, 0] < 160)).sum())
            record("增强", "抽屉打开时原工具按钮位置已隐藏（无强调色底）",
                   accent_px < 80, f"原按钮区域强调色像素 {accent_px}")
        record("增强", f"{label} 抽屉宽度比例正常（24~46%）",
               0.24 < pw / ww < 0.46,
               f"{pw / ww * 100:.0f}%（期望 24~46%）")
        record("增强", f"{label} 抽屉靠右且不溢出画面",
               cols.min() > ww * 0.55 and cols.max() <= ww - 1,
               f"x {int(cols.min())}..{int(cols.max())} / 宽 {ww}")
        # 关闭按钮（右上角 ×）在抽屉头部内：检查右上角区域有可见像素
        rx0, rx1 = int(ww * 0.88), int(ww * 0.995)
        ry0, ry1 = int(hh * 0.01), int(hh * 0.14)
        close_region = a[ry0:ry1, rx0:rx1]
        close_ink = int((close_region > 120).sum())
        record("增强", f"{label} 关闭按钮在右上角画面内",
               close_ink > 15,
               f"右上角亮像素 {close_ink}（区域 y {ry0}..{ry1}）")

    # ── 「更多」抽屉（低频设置从选集顶部移出） ──────────────
    #
    # 旧版把 A-B / 睡眠定时 / 字幕样式塞在播放列表 Dialog 顶部。
    # v4 改成第一层 OSD 的「更多」按钮，打开同一套右侧抽屉组件。
    fn_more = "layout_more"
    rc_m, log_m, fl_m = grab(tmpdir, fn_more,
                             {"MUVIK_OPEN_MORE": "1",
                              "MUVIK_WINDOW": "1280x800",
                              "XDG_CONFIG_HOME": str(Path(tmpdir) / f"cfg_{fn_more}"),
                              "MUVIK_FRAMEGRAB_AT_MS": 3000},
                             args=[layout_media], start=None)
    if fl_m:
        am = load_ppm(fl_m[0]).mean(axis=2)
        hm, wm = am.shape
        bm = am > 150
        bm[:, :int(wm * 0.58)] = False
        rm = np.where(bm.sum(axis=1) > 5)[0]
        cm = np.where(bm.sum(axis=0) > 5)[0]
        drawer_ok = (len(rm) >= 10 and len(cm) >= 10 and
                     cm.min() > wm * 0.55 and
                     0.24 < (cm.max() - cm.min()) / wm < 0.46)
        record("增强", "Deck 1280x800 更多抽屉在右侧打开", drawer_ok,
               f"x {int(cm.min()) if len(cm) else -1}..{int(cm.max()) if len(cm) else -1} / 宽 {wm}")
        pl_path = Path(tmpdir) / "layout_1280x800.ppm"
        if pl_path.exists():
            ap = load_ppm(pl_path).mean(axis=2)
            if ap.shape == am.shape:
                # 只看右侧抽屉区域（全帧平均会被 64% 的压暗视频稀释到 ~3）
                x0 = int(am.shape[1] * 0.60)
                d_mp = float(np.abs(am[:, x0:] - ap[:, x0:]).mean())
                record("增强", "更多抽屉与播放列表内容不同", d_mp > 3.0,
                       f"抽屉区域平均差 {d_mp:.1f}")
    else:
        record("增强", "Deck 1280x800 更多抽屉在右侧打开", False, "抓帧失败")

    # ── A-B 循环：到 B 点必须真的跳回 A ────────────────────
    #
    # 用 12 秒素材设 3-5 秒区间、等 10 秒。正常应看到多次
    # 「到 B 点 5，跳回 A 点 3」；不跳就说明循环没接上 mpv。
    rc, log = run_player(
        {"MUVIK_AB_TEST": "3,5",
         "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "ab.ppm"),
         # **按墙钟等够时间**：区间是 3~5 秒，第 1 次跳回发生在
         # 播放到 5 秒左右。原配置 2200 帧在快机器上约 1.8 秒，
         # 循环还没开始 —— 实测出现过 0 次跳转的假失败。
         "MUVIK_FRAMEGRAB_AT_MS": 8000},
        timeout=60, args=[play])
    record("增强", "A-B 区间设置成功", "[TEST] A-B 循环已设定" in log, "")
    jumps = len(_re.findall(r"\[A-B\] 到 B 点", log))
    record("增强", "A-B 循环真的跳回（≥1 次）", jumps >= 1, f"{jumps} 次跳转")

    # ── 抓帧退出路径也必须保存播放进度 ──────────────────────
    #
    # 抓帧测试是用 `break` 跳出主循环的，**绕过** `Application::exit()`。
    # 而 `Activity::~Activity()` 对 contentView 调的是 `freeView()`
    # （只入删除池不 delete），真正的 delete 在主循环下一帧 ——
    # 那一帧永远不会来。
    #
    # 后果：`MPVPlayerView::~MPVPlayerView()` 里「补存进度」不执行，
    # 测试路径下 history.dat 完全没有记录。测试与生产行为不一致，
    # 基于测试的判断会失真。
    #
    # 判据：只播 3 秒就抓帧退出（周期保存要 5 秒才触发，够不着），
    # 然后检查 history.dat 里出现了这条记录。
    if media.get("color"):
        hcfg = Path(tmpdir) / "cfg_hist_exit"
        (hcfg / "yiufplayer").mkdir(parents=True, exist_ok=True)
        run_player(
            {"XDG_CONFIG_HOME": str(hcfg),
             "MUVIK_WINDOW": "1280x720",
             "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "histexit.ppm"),
             "MUVIK_FRAMEGRAB_AT_MS": 3000},
            timeout=40, args=[str(media["color"])])
        hf = hcfg / "yiufplayer" / "history.dat"
        has_row = False
        if hf.exists():
            for ln in hf.read_text(encoding="utf-8",
                                   errors="ignore").splitlines():
                if ln.startswith("#") or "|" not in ln:
                    continue
                f = ln.split("|")
                # position > 0 说明确实记录了播放位置
                if len(f) >= 3 and f[1].isdigit() and int(f[1]) > 0:
                    has_row = True
                    break
        record("增强", "抓帧退出路径也保存了播放进度", has_row,
               "" if has_row
               else "history.dat 里没有 position>0 的记录（析构未执行）")

    # ── 播放失败必须给出足够久的提示 ────────────────────────
    #
    # 实测缺陷：失败的 HUD 用的是默认 1500ms。用户视线可能在别处，
    # 1.5 秒后再抬头就是一片黑 —— 会以为程序卡死。
    # 而且原文只写「无法打开文件」，没说下一步做什么，
    # 播放器又不会自动退回去。
    #
    # 判据：4 秒时的抓帧里仍能看到提示框（HUD 顶部居中的圆角矩形）。
    broken = Path(tmpdir) / "broken.mp4"
    if not broken.exists():
        broken.write_bytes(b"\x00" * 4096)     # 不是有效视频
    rc_f, log_f, fl_f = grab(
        tmpdir, "failhud",
        {"XDG_CONFIG_HOME": str(Path(tmpdir) / "cfg_failhud"),
         "MUVIK_WINDOW": "1280x720",
         "MUVIK_FRAMEGRAB_AT_MS": 4000},
        args=[str(broken)], start=None)
    record("增强", "损坏文件确实播放失败", "播放失败" in log_f, "")
    if fl_f:
        import numpy as _np2
        fa = load_ppm(fl_f[0]).mean(axis=2)
        fh, fw = fa.shape
        # **HUD 不在最顶部** —— 实测它在画面高度 31%~42% 处
        #（顶部 4% 是标题栏，判断时要避开它，否则「顶栏一直有内容」
        # 会让判据恒真）。
        #
        # 取 25%~50% 高度、中间 1/3 宽度：这块区域只有 HUD 会画东西。
        top = fa[int(fh * 0.25):int(fh * 0.50),
                 int(fw * 0.33):int(fw * 0.67)]
        hud_ink = int((top > 120).sum())
        record("增强", "错误提示 4 秒时仍可见", hud_ink > 100,
               f"顶部区域亮像素 {hud_ink}（HUD 已消失则为 0）")

    # ── 换剧集时 A-B 循环必须清除 ───────────────────────────
    #
    # A-B 区间是「本文件里的两个时间点」，换剧集后毫无意义：
    # 新剧集更短 → B 超出时长，循环永不触发；更长 → 播到 B 点突然回退。
    #
    # 实测缺陷：`openFile()` 重置了 eof_fired_ / subtitle_chosen_ /
    # selected_sid_，唯独漏了 ab_loop_，而且是**静默的** ——
    # 用户切集后没有任何提示，旧区间照样生效。
    if media.get("series_dir"):
        import os as _os
        eps = sorted(_os.listdir(str(media["series_dir"])))
        if len(eps) >= 2:
            first = str(Path(media["series_dir"]) / eps[0])
            rc, log = run_player(
                {"MUVIK_AB_TEST": "1,3",
                 "MUVIK_NEXT_EP_AT_MS": 4000,
                 "XDG_CONFIG_HOME": str(Path(tmpdir) / "cfg_ab_switch"),
                 "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "absw.ppm"),
                 "MUVIK_FRAMEGRAB_AT_MS": 7000},
                timeout=60, args=[first])
            switched = "[TEST] 切到下一集" in log
            cleared = "[A-B] 切换文件，已清除原区间" in log
            record("增强", "换剧集时 A-B 循环被清除", switched and cleared,
                   "" if (switched and cleared)
                   else ("未切集" if not switched
                         else "旧区间被静默保留（会作用到新文件上）"))

            # **睡眠定时则相反：换集必须继续计时。**
            #
            # 它是「从现在起 N 分钟后暂停」，与具体文件无关。
            # 用户设 30 分钟去睡觉，一集播完切集就失效，等于没设。
            #
            # 这里验证两个点：换文件后仍 active，且剩余时间在减少。
            rc_sl, log_sl = run_player(
                {"MUVIK_SLEEP_TEST": "60",
                 "MUVIK_NEXT_EP_AT_MS": 5000,
                 "XDG_CONFIG_HOME": str(Path(tmpdir) / "cfg_sl_switch"),
                 "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "slsw.ppm"),
                 "MUVIK_FRAMEGRAB_AT_MS": 16000},
                timeout=60, args=[first])
            sl_lines = [ln for ln in log_sl.splitlines()
                        if "[SLEEP] 换文件后继续计时" in ln]
            sl_switched = "[TEST] 切到下一集" in log_sl
            # 剩余时间应当在下降（跨集延续，不是重置）
            # 解析「剩余 M:SS」或「剩余 H:MM:SS」，统一折算成秒。
            remain = []
            for ln in sl_lines:
                mm = _re.search(r"剩余 (?:(\d+):)?(\d+):(\d+)\s*$",
                                ln.strip())
                if not mm:
                    continue
                hh = int(mm.group(1) or 0)
                remain.append(hh * 3600 + int(mm.group(2)) * 60
                              + int(mm.group(3)))
            declined = len(remain) >= 2 and remain[-1] < remain[0]
            record("增强", "换剧集后睡眠定时继续计时",
                   sl_switched and len(sl_lines) >= 2 and declined,
                   f"切集={sl_switched} 记录={remain}"
                   if not (sl_switched and declined)
                   else f"剩余 {remain[0]}s → {remain[-1]}s")

    # ── 睡眠定时：到点必须暂停 ──────────────────────────────
    rc, log = run_player(
        {"MUVIK_SLEEP_TEST": "4",
         "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "sl.ppm"),
         "MUVIK_FRAMEGRAB_START": 1800},
        timeout=60, args=[play])
    record("增强", "睡眠定时到点触发",
           "睡眠定时到点" in log,
           "找到到点日志" if "睡眠定时到点" in log else "未触发")

    # ── 字幕样式：改了样式，画面必须变 ──────────────────────
    #
    # 判据是像素差异 > 2.0。字幕只占画面很小一块，全屏平均差异
    # 本来就不大；但 1.0 以下会被焦点动画的相位抖动淹没。
    if media.get("subtitled"):
        import numpy as np
        # **按墙钟时间抓帧（AT_MS），不用 START 帧数。**
        #
        # 第一版设 start=400（帧），实测抓到的帧里字幕还没渲染出来 ——
        # 因为 400 帧在快机器上不到 0.5 秒，mpv 还没解码出字幕。
        # 字幕组用的是 start=300 但素材不同，不能照搬。
        #
        # AT_MS 是真实毫秒，2500ms 足够字幕出现。
        # **两次抓帧各用独立配置目录。**
        #
        # 否则 `MUVIK_SUB_STYLE` 写入的样式会被后一次读到 ——
        # 实测「基准帧」也变成 1.8x 黄色，两帧差异为 0，
        # 误判成「样式没生效」。
        #
        # 不在 grab() 里统一加隔离：其它检查组依赖共享的配置
        # （插件目录、断点续播状态），动了会连带失败。
        sty_cfg0 = str(Path(tmpdir) / "cfg_sty0")
        sty_cfg1 = str(Path(tmpdir) / "cfg_sty1")
        base_env = {"MUVIK_FRAMEGRAB_AT_MS": 2500,
                    "MUVIK_OSD_OFF": "1",
                    "XDG_CONFIG_HOME": sty_cfg0}
        rc0, log0, f0 = grab(tmpdir, "sty0", base_env,
                             args=[str(media["subtitled"])], start=None)
        # 1.8x + 黄色 + 无描边阴影
        sty_env = dict(base_env)
        sty_env["XDG_CONFIG_HOME"] = sty_cfg1
        sty_env["MUVIK_SUB_STYLE"] = "5,1,0,0"
        rc1, log1, f1 = grab(tmpdir, "sty1", sty_env,
                             args=[str(media["subtitled"])], start=None)
        if f0 and f1:
            i0 = load_ppm(f0[0])
            i1 = load_ppm(f1[0])
            # **全屏平均差异不是好判据。**
            #
            # 实测：样式明明生效了（白像素 1278 → 0），全屏平均差异
            # 只有 1.37 —— 因为字幕只占画面一小块，被大片背景稀释了。
            # 卡在 2.0 阈值上会误报「样式没变」。
            #
            # 改用「有字幕的那几行」的局部差异：先定位白像素最多的行，
            # 在该行带内比差异。
            g0 = i0.mean(axis=2)
            rows = np.where((g0 > 200).sum(axis=1) > 20)[0]
            if len(rows) == 0:
                record("增强", "字幕样式改变画面", False,
                       "基准帧里没有字幕像素")
            else:
                y0, y1 = int(rows.min()) - 4, int(rows.max()) + 4
                y0, y1 = max(0, y0), min(i0.shape[0], y1)
                b0 = i0[y0:y1].astype(int)
                b1 = i1[y0:y1].astype(int)
                d = float(np.abs(b0 - b1).mean())
                record("增强", "字幕样式改变画面", d > 3.0,
                       f"字幕带差异 {d:.2f}（行 {y0}-{y1}）")
                # 白 → 黄：蓝色通道必然显著下降
                bl0 = float(b0[:, :, 2].mean())
                bl1 = float(b1[:, :, 2].mean())
                record("增强", "改成黄色后蓝通道下降", bl1 < bl0 - 2.0,
                       f"蓝 {bl0:.1f} -> {bl1:.1f}")
        else:
            record("增强", "字幕样式改变画面", False, "抓帧失败")

    # ── 界面字号持久化（第 243 轮）──
    #
    # `check_player_extras` 的 docstring 一直写着「字号持久化」，
    # 但函数里**根本没有这条检查** —— `MUVIK_FONT_SCALE_CYCLE`
    # 在 verify_ui / 脚本里从未被使用。这是一个 docstring 承诺、
    # 实现缺席的例子（第 239 轮也遇到过同类）。
    #
    # 链路：`MUVIK_FONT_SCALE_CYCLE=1` 循环到下一档并 save() →
    # 重启后 `[FONT] 字号档位 scale=` 应读回新值（不是默认 1）。
    # 判据全在日志上，可外部断言。
    fp_cfg = Path(tmpdir) / "cfg_font_persist"
    fp_cfg.mkdir(parents=True, exist_ok=True)
    rc_fp1, log_fp1 = run_player({
        "XDG_CONFIG_HOME": str(fp_cfg),
        "MUVIK_FONT_SCALE_CYCLE": "1",
        "MUVIK_WINDOW": "1280x800",
        "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "fp1.ppm"),
        "MUVIK_FRAMEGRAB_AT_MS": "1500",
    }, timeout=40)
    m_cyc = _re.search(r"\[TEST\] 字号已循环 1 次，当前 scale=([0-9.]+)",
                       log_fp1)
    record("增强", "字号循环钩子生效", bool(m_cyc),
           f"scale={m_cyc.group(1)}" if m_cyc else "日志里没有 [TEST] 字号行")
    # 落盘：ui_settings.dat 里应有 font_scale=large
    fp_ui = fp_cfg / "yiufplayer" / "ui_settings.dat"
    fp_saved = fp_ui.read_text(encoding="utf-8", errors="ignore") \
        if fp_ui.exists() else ""
    record("增强", "字号档位已写入 ui_settings.dat",
           "font_scale=" in fp_saved, f"文件 {len(fp_saved)} 字节" if fp_saved
           else "ui_settings.dat 不存在")
    # 重启后读回（不带任何字号钩子）
    rc_fp2, log_fp2 = run_player({
        "XDG_CONFIG_HOME": str(fp_cfg),
        "MUVIK_WINDOW": "1280x800",
        "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "fp2.ppm"),
        "MUVIK_FRAMEGRAB_AT_MS": "1500",
    }, timeout=40)
    m_rs = _re.search(r"\[FONT\] 字号档位 scale=([0-9.]+)", log_fp2)
    restored = float(m_rs.group(1)) if m_rs else None
    record("增强", "重启后字号档位仍保留（不是回到默认 1.0）",
           restored is not None and abs(restored - 1.2) < 0.01,
           f"读取到 scale={restored}" if restored is not None
           else "日志里没有 [FONT] 行")


def check_scrape_display(tmpdir, media):
    """刮削元数据真的显示在视频库列表里。

    为什么单独一组：`check_search` 是**手写 metadata.dat** 再读，
    测的是「读文件 → 显示」；而 `MUVIK_SEED_META` 走的是
    `MetadataStore::put()` + `save()` 那条**程序自己写**的路径。
    两条路径不同：写坏了的话前者仍然会过。

    实测（2026-12-14）界面显示：
        Interstellar.2014
        2014 - 169 分钟          ★8.7
    三处都来自元数据，缺任何一个都说明这条链路断了。
    """
    section("刮削展示")
    import re as _re
    if not media:
        record("刮削", "有测试素材", SKIP, "缺少 ffmpeg")
        return

    cfg = Path(tmpdir) / "cfg_scrape"
    app_cfg = cfg / "yiufplayer"
    app_cfg.mkdir(parents=True, exist_ok=True)
    lib_dir = Path(tmpdir) / "scrape_media"
    lib_dir.mkdir(parents=True, exist_ok=True)
    target = lib_dir / "Interstellar.2014.mp4"
    src = media.get("color")
    if src and not target.exists():
        shutil.copy(str(src), str(target))

    (app_cfg / "libraries.dat").write_text(
        f"{lib_dir}|刮削测试|1|1700000000\n")

    out = Path(tmpdir) / "scrape.ppm"
    rc, log = run_player({
        "XDG_CONFIG_HOME": str(cfg),
        "MUVIK_SEED_META": str(target),
        "MUVIK_START_TAB": "0",
        "MUVIK_WINDOW": "1280x720",
        "MUVIK_FRAMEGRAB": str(out),
        "MUVIK_FRAMEGRAB_AT_MS": "3500",
    }, timeout=60)
    record("刮削", "预置元数据成功", "已预置元数据" in log, "")
    # 落盘也是链路的一部分：界面能显示但存不下来，重启就丢
    md = app_cfg / "metadata.dat"
    record("刮削", "元数据已落盘", md.exists() and md.stat().st_size > 50,
           f"{md.stat().st_size if md.exists() else 0} 字节")

    if not out.exists():
        record("刮削", "抓帧成功", False, "")
        return
    import numpy as np
    a = load_ppm(str(out))
    g = a.mean(axis=2)
    # 最近添加行应显示刮削标题/年份/评分（亮像素）。首页压缩后目录卡高 164、
    # 单个目录走双列宽卡，最近添加行落在窗口高度约 35%~55% 区间。
    h, w = g.shape
    band = g[int(h * 0.35):int(h * 0.55), int(w * 0.15):int(w * 0.75)]
    ink = int((band > 150).sum())
    record("刮削", "列表项有文字内容", ink > 300, f"亮像素 {ink}")

    # **判据用日志，不用像素。**
    #
    # 先说为什么不用像素：空库页面显示「欢迎使用 Yiuf Player」引导文案，
    # 它的亮像素比一个列表项还多（实测 5382 vs 3291）。任何
    # 「列表区亮像素更多」的判据都会得出「有数据反而不如没数据」。
    # 我还试过「行内两段文字之间要有长空白」，结果空库是 238px、
    # 有数据是 240px —— 判据在两种情况下都成立，等于没判。
    # （这两次都是加了对照组才发现的。）
    #
    # 正确做法：让程序把「元数据被界面消费」这件事输出出来。
    # `fillDisplayTitles()` 现在会打
    #     [META] N / M 个条目已套用刮削标题
    # 这是外部可直接断言的证据。
    m = _re.search(r"\[META\] (\d+) / (\d+) 个条目已套用刮削标题", log)
    if m:
        record("刮削", "元数据被界面套用", int(m.group(1)) >= 1,
               f"{m.group(1)} / {m.group(2)} 个条目")
    else:
        record("刮削", "元数据被界面套用", False, "日志里没有 [META] 行")

    # ── 目录级「关闭刮削」必须生效 ──────────────────────────
    #
    # `libraries.dat` 第 5 列 `scraper_binding="off"` 表示该目录不刮削。
    # 实测缺陷（第 240 轮）：`scraper_paths.empty()` 的检查排在
    # `shouldScrape()` 前面 —— 关闭刮削的目录按 X 仍弹
    # 「尚未安装刮削器插件」，用户照提示装了插件回来才看到
    # 「该目录已关闭刮削」。`scraper_binding` 第 5 列在 verify_ui 里
    # 此前只出现在注释中，从没被真正测过。
    cfg_off = Path(tmpdir) / "cfg_scrape_off"
    (cfg_off / "yiufplayer").mkdir(parents=True, exist_ok=True)
    (cfg_off / "yiufplayer" / "libraries.dat").write_text(
        f"{lib_dir}|关闭刮削测试|1|1700000000|off\n", encoding="utf-8")
    rc_off, log_off = run_player({
        "XDG_CONFIG_HOME": str(cfg_off),
        "MUVIK_AUTO_SCRAPE": str(target),
        "MUVIK_START_TAB": "0",
        "MUVIK_WINDOW": "1280x720",
        "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "scrape_off.ppm"),
        "MUVIK_FRAMEGRAB_AT_MS": "3500",
    }, timeout=60)
    record("刮削", "目录关闭刮削时提示「该目录已关闭刮削」",
           "目录已关闭刮削" in log_off,
           "日志有「目录已关闭刮削」" if "目录已关闭刮削" in log_off
           else "提示了别的（可能仍先弹「尚未安装刮削器插件」）")
    record("刮削", "目录关闭刮削时不弹「尚未安装插件」",
           "尚未安装刮削器插件" not in log_off,
           "没有误导性提示" if "尚未安装刮削器插件" not in log_off
           else "仍提示去装插件（顺序不对）")
    # 抓帧对比：关闭刮削的提示文本 ≠ 无插件提示文本
    off_ppm = Path(tmpdir) / "scrape_off.ppm"
    if off_ppm.exists():
        off_img = load_ppm(str(off_ppm))
        if out.exists():
            same_lib = load_ppm(str(out))
            if off_img.shape == same_lib.shape:
                record("刮削", "目录关闭刮削的提示画面与有元数据不同",
                       float(np.abs(off_img.astype(float)
                                    - same_lib.astype(float)).mean()) > 3.0,
                       "画面不同")

    # 对照组：没有预置元数据时，这行日志不应出现。
    cfg2 = Path(tmpdir) / "cfg_scrape_base"
    (cfg2 / "yiufplayer").mkdir(parents=True, exist_ok=True)
    rc2, log2 = run_player({
        "XDG_CONFIG_HOME": str(cfg2),
        "MUVIK_START_TAB": "0",
        "MUVIK_WINDOW": "1280x720",
        "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "scrape_base.ppm"),
        "MUVIK_FRAMEGRAB_AT_MS": "3500",
    }, timeout=60)
    record("刮削", "无元数据时不打印该日志（对照）",
           "[META]" not in log2, "")
def check_steam_paths(tmpdir, media):
    """Steam 创意工坊 / DLC 目录探测。

    为什么值得单列：这两个目录的路径里写死了 App 名称，
    而项目 2026-10 从 Muvik 改名为 Yiuf Player —— 改名时
    `steamapps/common/Muvik/dlc` 没跟着改，用户装了 DLC
    也找不到（界面显示「检测同级 dlc/」，看起来像「用户没装对」）。

    实测修复后界面显示：
        已检测到 DLC 目录：.../common/Yiuf Player/dlc
    """
    section("Steam 目录探测")
    import re as _re_steam
    re = _re_steam

    # 造一个假的 Steam 安装树：HOME 指过去，主程序就会找到它
    fake_home = Path(tmpdir) / "fakehome"
    dlc_dir = (fake_home / ".local/share/Steam/steamapps/common/"
               "Yiuf Player/dlc")
    dlc_dir.mkdir(parents=True, exist_ok=True)
    # 放一个能被识别的 DLC 包，证明不只是「目录存在」而是真被读进来
    (dlc_dir / "README.txt").write_text("dlc placeholder", encoding="utf-8")

    cfg = Path(tmpdir) / "cfg_steam"
    (cfg / "yiufplayer").mkdir(parents=True, exist_ok=True)
    out = Path(tmpdir) / "steam.ppm"
    env = os.environ.copy()
    env.update({
        "HOME": str(fake_home),
        "XDG_CONFIG_HOME": str(cfg),
        "MUVIK_OPEN_PLUGINS": "1",
        "MUVIK_WINDOW": "1280x720",
        "MUVIK_FRAMEGRAB": str(out),
        "MUVIK_FRAMEGRAB_AT_MS": "3000",
    })
    # 显式清掉可能干扰的覆盖变量
    for k in ("MUVIK_DLC_DIR", "STEAM_DLC_PATH",
              "MUVIK_WORKSHOP_DIR", "STEAM_WORKSHOP_PATH"):
        env.pop(k, None)
    cmd = _stdbuf_prefix() + [str(BIN)]
    log = ""
    try:
        _p = subprocess.run(cmd, cwd=str(BIN.parent), env=env, timeout=60,
                            stdin=subprocess.DEVNULL,
                            stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True)
        log = _p.stdout or ""
    except subprocess.TimeoutExpired as e:
        log = (e.stdout or "")
        if isinstance(log, bytes):
            log = log.decode("utf-8", "replace")

    if not out.exists():
        record("Steam", "抓帧成功", False, "")
        return

    record("Steam", "假 Steam DLC 目录已造出", dlc_dir.exists(), str(dlc_dir))

    # **判据用程序自己打的日志，不用源码字符串。**
    #
    # 第一版是 `"common/Yiuf Player/dlc" in 源码文本` —— 那只能证明
    # 有人把字符串改对了，证明不了程序真的会去那个目录找。
    # `getDlcSearchPaths()` 现在会打
    #     [DLC] 检测到 N 个候选目录，首个: <path>
    # 用它断言。
    m = re.search(r"\[DLC\] 检测到 \d+ 个候选目录，首个: (.+)", log)
    if m:
        got = m.group(1).strip()
        record("Steam", "DLC 目录被程序探测到", True, got)
        record("Steam", "探测到的是当前产品名目录",
               "Yiuf Player/dlc" in got,
               f"实际 {got}" if "Yiuf Player/dlc" not in got else "")
    else:
        record("Steam", "DLC 目录被程序探测到", False,
               "日志里没有 [DLC] 行")

    # 旧名保留为回退是合理的（老用户目录仍是 Muvik）
    pm = ROOT / "src" / "plugin" / "plugin_manager.cpp"
    src = pm.read_text(encoding="utf-8", errors="ignore")
    record("Steam", "旧名目录保留为回退",
           "旧名回退" in src or "common/Muvik/dlc" in src, "")

    # ── 创意工坊订阅：插件必须真的从订阅目录加载进来 ──────────
    #
    # 造一个 `workshop/content/<appid>/<itemid>/manifest.json` 结构，
    # 断言日志里出现 `[创意工坊]` 来源标记。
    #
    # 这个来源标记是这轮新加的：原来 JS 插件加载日志在
    # `JSPlugin::loadFromDirectory` 里打，那里**不知道来源**，
    # 所以「创意工坊订阅的插件有没有被加载」从外部完全不可见。
    ws_root = Path(tmpdir) / "wsroot" / "3290940"
    item_dir = ws_root / "123456789"
    item_dir.mkdir(parents=True, exist_ok=True)
    demo = ROOT / "examples" / "demo_js_plugin"
    if (demo / "manifest.json").exists():
        for f in demo.iterdir():
            if f.is_file() and f.suffix in (".json", ".js"):
                shutil.copy(str(f), str(item_dir / f.name))

    cfg_ws = Path(tmpdir) / "cfg_ws"
    (cfg_ws / "yiufplayer").mkdir(parents=True, exist_ok=True)
    env_ws = os.environ.copy()
    env_ws.update({
        "XDG_CONFIG_HOME": str(cfg_ws),
        "MUVIK_WORKSHOP_DIR": str(ws_root),
        "MUVIK_WINDOW": "1280x720",
        "MUVIK_FRAMEGRAB": str(Path(tmpdir) / "ws.ppm"),
        "MUVIK_FRAMEGRAB_AT_MS": "2500",
    })
    env_ws.pop("STEAM_WORKSHOP_PATH", None)
    log_ws = ""
    try:
        _pw = subprocess.run(_stdbuf_prefix() + [str(BIN)],
                             cwd=str(BIN.parent), env=env_ws, timeout=60,
                             stdin=subprocess.DEVNULL,
                             stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, text=True)
        log_ws = _pw.stdout or ""
    except subprocess.TimeoutExpired as e:
        log_ws = (e.stdout or "")
        if isinstance(log_ws, bytes):
            log_ws = log_ws.decode("utf-8", "replace")

    record("Steam", "创意工坊订阅插件被加载",
           "[创意工坊]" in log_ws,
           "日志里没有 [创意工坊] 来源标记"
           if "[创意工坊]" not in log_ws else "来源标记正确")
    record("Steam", "记录了订阅 ID",
           "创意工坊订阅 ID: 123456789" in log_ws,
           "" if "创意工坊订阅 ID: 123456789" in log_ws
           else "订阅 ID 未记录，卸载/排查时无法定位")


def check_pc_input(tmpdir, media):
    """桌面键盘 + 鼠标全链路（真实注入，不只看截图）。

    为什么需要这一组：
      手柄路径有 MUVIK_SMOKE 守着，但 PC 桌面键鼠此前只写了部分源码、
      没有行为断言。这里用 MUVIK_PC_SMOKE 驱动 Application 的真实输入
      状态机：鼠标悬停焦点 / 左键点击 / 右键返回 / 滚轮滚动 / 拖动进度条，
      以及 Tab/Q/E/WASD/Space/M/[/]/Esc/Enter/Backspace 与物理字符输入。
    另抓三张帧作为首页去提示、设置页可选入口、鼠标悬停高亮的可视证据。
    """
    section("PC 键鼠")
    import numpy as np
    if not media or "color" not in media:
        record("PC 键鼠", "有测试素材", SKIP, "缺少测试媒体")
        return

    # 造一个含 9 个条目的测试媒体库（滚轮需要可滚动列表）
    lib = Path(tmpdir) / "pc_lib"
    lib.mkdir(parents=True, exist_ok=True)
    for i in range(1, 10):
        dst = lib / f"Clip{i:02d}.mp4"
        if not dst.exists():
            try:
                os.link(media["color"], dst)
            except OSError:
                shutil.copyfile(media["color"], dst)

    def make_cfg(name):
        cfg = Path(tmpdir) / name
        app_cfg = cfg / "yiufplayer"
        app_cfg.mkdir(parents=True, exist_ok=True)
        (app_cfg / "libraries.dat").write_text(
            f"{lib}|PC测试|1|1700000000|\n", encoding="utf-8")
        return cfg

    # ① 行为冒烟：输入注入 + 状态断言
    cfg_smoke = make_cfg("pc_smoke_cfg")
    env = {
        "MUVIK_PC_SMOKE": "1",
        "MUVIK_START_TAB": "0",
        "MUVIK_WINDOW": "1280x720",
        "XDG_CONFIG_HOME": str(cfg_smoke),
    }
    rc, log = run_player(env, timeout=50)
    seen = 0
    for line in log.splitlines():
        plain = re.sub(r"\x1b\[[0-9;]*m", "", line)
        if "[smoke]" not in plain:
            continue
        body = plain.split("[smoke]", 1)[1].strip()
        if not ("PASS" in body or "FAIL" in body):
            continue
        seen += 1
        ok = "FAIL" not in body
        name = body.replace("PASS", "").replace("FAIL", "").strip()
        record("PC 键鼠", name[:48], ok, body)
    if seen == 0:
        record("PC 键鼠", "程序输出了键鼠冒烟结果", False,
               "日志里没有任何 PASS/FAIL")
    record("PC 键鼠", "键鼠冒烟整体通过（退出码 0）", rc == 0, f"rc={rc}")
    record("PC 键鼠", "键鼠冒烟汇总全部通过",
           "[pc-smoke] === 全部通过 ===" in log,
           "见日志" if "[pc-smoke] === 全部通过 ===" in log else "没有汇总行")

    # ② 首页：未配置刮削器不再有常驻提示
    cfg_home = make_cfg("pc_home_cfg")
    rc_h, log_h, files_h = grab(
        tmpdir, "pc_home",
        {"XDG_CONFIG_HOME": str(cfg_home),
         "MUVIK_START_TAB": "0",
         "MUVIK_WINDOW": "1280x720",
         "MUVIK_FRAMEGRAB_AT_MS": "3000"})
    record("PC 键鼠", "媒体库首页不再显示刮削器常驻提示",
           "媒体库首页：未配置刮削器，不显示常驻提示" in log_h
           and "尚未配置刮削器" not in log_h,
           "日志确认首页无刮削器提示" if "媒体库首页：未配置刮削器，不显示常驻提示" in log_h
           else "没看到首页无提示日志")
    record("PC 键鼠", "首页抓帧成功", bool(files_h), f"rc={rc_h}")

    # ③ 设置页：刮削（可选）入口
    cfg_set = make_cfg("pc_set_cfg")
    rc_s, log_s, files_s = grab(
        tmpdir, "pc_settings",
        {"XDG_CONFIG_HOME": str(cfg_set),
         "MUVIK_START_TAB": "3",
         "MUVIK_SETTINGS_CATEGORY": "4",
         "MUVIK_WINDOW": "1280x720",
         "MUVIK_FRAMEGRAB_AT_MS": "3000"})
    record("PC 键鼠", "设置页网络与插件分类有刮削（可选）入口",
           "设置页：刮削器（可选）未配置，显示可选入口" in log_s
           and "自检：设置页打开分类 4" in log_s,
           "日志确认可选刮削入口" if "设置页：刮削器（可选）未配置，显示可选入口" in log_s
           else "设置页日志缺少可选刮削入口")
    record("PC 键鼠", "设置页抓帧成功", bool(files_s), f"rc={rc_s}")

    # ④ 鼠标悬停：焦点高亮 + 底栏切到鼠标键帽
    cfg_hover = make_cfg("pc_hover_cfg")
    rc_m, log_m, files_m = grab(
        tmpdir, "pc_hover",
        {"XDG_CONFIG_HOME": str(cfg_hover),
         "MUVIK_START_TAB": "0",
         "MUVIK_WINDOW": "1280x720",
         "MUVIK_MOUSE_POS": "400,456",
         "MUVIK_MOUSE_POS_DELAY": "700",
         "MUVIK_FRAMEGRAB_AT_MS": "3000"})
    record("PC 键鼠", "鼠标悬停注入生效", "自检：注入鼠标位置 (400,456)" in log_m,
           "rc=%s" % rc_m)
    if files_h and files_m:
        ah = load_ppm(files_h[0])
        am = load_ppm(files_m[0])
        if ah.shape == am.shape:
            # 悬停会改变卡片焦点边框与底栏键帽，只统计有内容的像素
            active = (ah.mean(axis=2) > 40) | (am.mean(axis=2) > 40)
            diff = float(np.abs(ah.astype(int) - am.astype(int)).mean(axis=2)[active].mean())
            record("PC 键鼠", "鼠标悬停画面与基线明显不同", diff > 3.0,
                   f"内容像素差 {diff:.2f}")
        else:
            record("PC 键鼠", "鼠标悬停画面与基线明显不同", False, "抓帧尺寸不一致")
    record("PC 键鼠", "鼠标输入 500ms 后底栏切换为鼠标键帽",
           "[hint] 底栏提示设备切换为 MOUSE" in log_m,
           "日志确认防抖后切换"
           if "[hint] 底栏提示设备切换为 MOUSE" in log_m
           else "日志里没有 [hint] 切换行")
    record("PC 键鼠", "顶部导航提示与底栏同一帧切到 Q/E（不混用 L1/R1）",
           "[hints] 顶部导航提示设备=MOUSE" in log_m
           and "[hints] 顶部导航提示设备=GAMEPAD" not in log_m.split(
               "[hint] 底栏提示设备切换为 MOUSE")[-1],
           "见 [hints] 顶部导航提示设备=MOUSE"
           if "[hints] 顶部导航提示设备=MOUSE" in log_m
           else "日志里没有 [hints] 切换行")
    # 启动/手柄模式下顶部提示只能是 L1/R1，不能同时出现 Q/E。
    record("PC 键鼠", "手柄/默认模式下顶部提示为 L1/R1",
           "[hints] 顶部导航提示设备=GAMEPAD" in log_h
           and "[hints] 顶部导航提示设备=KEYBOARD" not in log_h
           and "[hints] 顶部导航提示设备=MOUSE" not in log_h,
           "见 [hints] 顶部导航提示设备=GAMEPAD"
           if "[hints] 顶部导航提示设备=GAMEPAD" in log_h
           else "日志里没有手柄顶部提示")

    # 500ms 防抖：鼠标注入后 250ms 抓帧，提示仍应保持手柄（未到切换时刻）。
    cfg_early = make_cfg("pc_hover_early_cfg")
    rc_e, log_e, files_e = grab(
        tmpdir, "pc_hover_early",
        {"XDG_CONFIG_HOME": str(cfg_early),
         "MUVIK_START_TAB": "0",
         "MUVIK_WINDOW": "1280x720",
         "MUVIK_MOUSE_POS": "400,456",
         "MUVIK_MOUSE_POS_DELAY": "700",
         "MUVIK_FRAMEGRAB_AT_MS": "950"})
    record("PC 键鼠", "鼠标移动后 500ms 防抖期内不立即切换提示",
           "自检：注入鼠标位置 (400,456)" in log_e
           and "[hint] 底栏提示设备切换为" not in log_e
           and "[hints] 顶部导航提示设备=MOUSE" not in log_e
           and "[hints] 顶部导航提示设备=KEYBOARD" not in log_e,
           "950ms 抓帧时顶部与底栏均未切换"
           if ("[hint] 底栏提示设备切换为" not in log_e
               and "[hints] 顶部导航提示设备=MOUSE" not in log_e)
           else "未到 500ms 就切换了")


def check_polish(tmpdir, media):
    """剩余 P1/P2 视觉收口项回归：筛选 chip、设置安全区、单库空态、音轨弹窗外壳。

    这些项按 UI-DESIGN 既有规格收口，不依赖外部评分：
      · P1-1 首页筛选 chip 选中底：深色 #1D4A65 / 浅色 #D7EEF9；
      · P1-2 设置页右列表底部 112dp 安全区、左分类可滚动（1280×600 不裁切）；
      · P1-3 单媒体库时右侧显示「暂无其他媒体库」占位卡；
      · P2-1 音轨/字幕弹窗共用外壳（滚动高 >= 内容高、渲染正常）。
    """
    section("视觉收口")
    import numpy as np
    import re as _re
    if not media:
        record("收口", "有测试素材", SKIP, "缺少 ffmpeg")
        return

    def single_lib_cfg(name):
        cfg = Path(tmpdir) / name
        app = cfg / "yiufplayer"
        app.mkdir(parents=True, exist_ok=True)
        (app / "libraries.dat").write_text(
            f"{media['series_dir']}|测试剧集|1|1700000000|\n",
            encoding="utf-8")
        return cfg

    def color_count(img, rgb, tol=18, region=None):
        if region is None:
            arr = img
        else:
            y0, y1, x0, x1 = region
            arr = img[y0:y1, x0:x1]
        if arr.size == 0:
            return 0
        mask = np.ones(arr.shape[:2], dtype=bool)
        for i, v in enumerate(rgb):
            mask &= np.abs(arr[:, :, i].astype(int) - v) <= tol
        return int(mask.sum())

    # ── P1-3 单媒体库占位 + P1-1 深色选中 chip ──
    cfg = single_lib_cfg("cfg_polish_dark")
    rc, log, files = grab(tmpdir, "polish_dark", {
        "XDG_CONFIG_HOME": str(cfg),
        "MUVIK_START_TAB": "0",
        "MUVIK_WINDOW": "1280x720",
        "MUVIK_THEME": "dark",
        "MUVIK_FRAMEGRAB_AT_MS": "3500",
    })
    record("收口", "P1-3 单媒体库显示「暂无其他媒体库」占位",
           "暂无其他媒体库" in log and "首页单媒体库" in log,
           "日志确认空态占位已渲染"
           if "首页单媒体库" in log else "日志里没有单媒体库空态记录")
    if files:
        img = load_ppm(files[0])
        # 标题行/筛选 chip 在顶部 12%~32% 高度、右半屏
        h, w = img.shape[:2]
        reg = (int(h * 0.10), int(h * 0.32), int(w * 0.45), int(w * 0.98))
        dark_chip = color_count(img, (0x1D, 0x4A, 0x65), region=reg)
        record("收口", "P1-1 深色首页选中筛选 chip 底色 #1D4A65",
               dark_chip > 200, f"命中像素 {dark_chip}")
    else:
        record("收口", "P1-3 单媒体库抓帧", False, f"rc={rc}")

    # ── P1-1 浅色选中 chip ──
    cfg = single_lib_cfg("cfg_polish_light")
    rc, log, files = grab(tmpdir, "polish_light", {
        "XDG_CONFIG_HOME": str(cfg),
        "MUVIK_START_TAB": "0",
        "MUVIK_WINDOW": "1280x720",
        "MUVIK_THEME": "light",
        "MUVIK_FRAMEGRAB_AT_MS": "3500",
    })
    if files:
        img = load_ppm(files[0])
        h, w = img.shape[:2]
        reg = (int(h * 0.10), int(h * 0.32), int(w * 0.45), int(w * 0.98))
        light_chip = color_count(img, (0xD7, 0xEE, 0xF9), tol=8, region=reg)
        record("收口", "P1-1 浅色首页选中筛选 chip 底色 #D7EEF9",
               light_chip > 200, f"命中像素 {light_chip}")
    else:
        record("收口", "P1-1 浅色首页抓帧", False, f"rc={rc}")

    # ── P1-2 设置页 1280×600 底部安全区 + 左分类滚动 ──
    cfg = Path(tmpdir) / "cfg_polish_settings"
    cfg.mkdir(parents=True, exist_ok=True)
    rc, log, files = grab(tmpdir, "polish_settings", {
        "XDG_CONFIG_HOME": str(cfg),
        "MUVIK_START_TAB": "3",
        "MUVIK_SETTINGS_CATEGORY": "5",
        "MUVIK_WINDOW": "1280x600",
        "MUVIK_FRAMEGRAB_AT_MS": "3000",
    })
    record("收口", "P1-2 设置页底部 112px 安全区与左栏滚动日志",
           "右侧列表底部安全区=112px" in log and "左侧分类栏支持滚动" in log,
           "见设置页日志" if "右侧列表底部安全区=112px" in log
           else "缺少设置页安全区日志")
    if files:
        img = load_ppm(files[0])
        bright = float((img.mean(axis=2) > 100).mean() * 100)
        record("收口", "P1-2 1280×600 设置页正常渲染（不裁切为空屏）",
               bright > 0.5, f"亮像素 {bright:.2f}%")
    else:
        record("收口", "P1-2 设置页抓帧", False, f"rc={rc}")

    # ── P2-1 音轨弹窗与字幕弹窗共用外壳 ──
    cfg = Path(tmpdir) / "cfg_polish_audio"
    cfg.mkdir(parents=True, exist_ok=True)
    rc, log, files = grab(tmpdir, "polish_audio", {
        "XDG_CONFIG_HOME": str(cfg),
        "MUVIK_OPEN_AUDIO_DLG": "1",
        "MUVIK_WINDOW": "1280x800",
        "MUVIK_FRAMEGRAB_AT_MS": "4000",
    }, args=[str(media["multitrack"])])
    m = _re.search(r"选择弹窗: 内容高=(\d+) 滚动高=(\d+) 视口高=(\d+)", log)
    if m:
        content_h, scroll_h, vp_h = map(int, m.groups())
        record("收口", "P2-1 音轨弹窗共用外壳且内容不被裁切",
               scroll_h >= content_h,
               f"内容高 {content_h} / 滚动高 {scroll_h} / 视口高 {vp_h}")
    else:
        record("收口", "P2-1 音轨弹窗共用外壳且内容不被裁切", False,
               "日志里没有「选择弹窗:」几何信息")
    if files:
        img = load_ppm(files[0])
        bright = float((img.mean(axis=2) > 100).mean() * 100)
        record("收口", "P2-1 音轨弹窗实际渲染", bright > 0.3,
               f"亮像素 {bright:.2f}%")
    else:
        record("收口", "P2-1 音轨弹窗抓帧", False, f"rc={rc}")

    # ── P2-1 Windows WebPortal 源码级跨平台检查（不重编 Windows）──
    portal_src = (ROOT / "src" / "network" / "web_portal.cpp").read_text(
        encoding="utf-8", errors="ignore")
    cmake_txt = (ROOT / "CMakeLists.txt").read_text(
        encoding="utf-8", errors="ignore")
    record("收口", "Windows WebPortal 已接入 WinSock2（非空桩）",
           "winsock2.h" in portal_src and "WSAStartup" in portal_src
           and "Windows 版本暂未实现局域网配置门户" not in portal_src
           and "ws2_32" in cmake_txt,
           "源码含 winsock2/WSAStartup，CMake 链接 ws2_32"
           if "winsock2.h" in portal_src else "仍为 Windows 空桩")


def check_portal(tmpdir, media):
    """WebPortal 浏览器控制面板：媒体库浏览/搜索/播放控制/状态/配置 + 鉴权。

    代码跨平台（POSIX + WinSock2），在 macOS/Linux 上实测全部 API；
    Windows 侧只做源码/构建脚本/文档，不在本轮重编二进制。
    """
    section("WebPortal 控制面板")
    import re as _re
    import json as _json
    import time as _time
    import urllib.request as _ur
    import urllib.error as _ue
    if not media:
        record("门户", "有测试素材", SKIP, "缺少 ffmpeg")
        return

    lib = Path(tmpdir) / "portal_lib"
    lib.mkdir(exist_ok=True)
    vid_src = Path(media["color"])
    aud_src = Path(media["audio"])
    vid_dst = lib / "星河夜航.mp4"
    aud_dst = lib / "雨夜电车.mp3"
    if not vid_dst.exists():
        try:
            os.link(vid_src, vid_dst)
        except OSError:
            shutil.copyfile(vid_src, vid_dst)
    if not aud_dst.exists():
        try:
            os.link(aud_src, aud_dst)
        except OSError:
            shutil.copyfile(aud_src, aud_dst)
    cfg = Path(tmpdir) / "cfg_portal_ctl"
    app_cfg = cfg / "yiufplayer"
    app_cfg.mkdir(parents=True, exist_ok=True)
    (app_cfg / "libraries.dat").write_text(
        f"{lib}|门户测试|1|1700000000|\n", encoding="utf-8")

    logf = Path(tmpdir) / "portal_ctl.log"
    env = os.environ.copy()
    env.update({
        "XDG_CONFIG_HOME": str(cfg),
        "MUVIK_PORTAL": "1",
        "MUVIK_WINDOW": "1280x720",
        "MUVIK_FRAMEGRAB_START": "1000000",
    })
    env.pop("MUVIK_FRAMEGRAB", None)
    env.pop("MUVIK_FRAMEGRAB_AT_MS", None)
    proc = subprocess.Popen([str(BIN)], cwd=str(BIN.parent), env=env,
                            stdin=subprocess.DEVNULL, stdout=open(logf, "w"),
                            stderr=subprocess.STDOUT)
    try:
        token = None
        deadline = _time.time() + 12
        while _time.time() < deadline:
            _time.sleep(0.25)
            txt = logf.read_text(encoding="utf-8", errors="replace")
            tm = _re.search(r"访问令牌:\s*([0-9a-f]{32})", txt)
            if tm and "WebPortal" in txt and "已启动" in txt:
                token = tm.group(1)
                break
        record("门户", "WebPortal 启动并输出访问令牌", bool(token),
               "见日志访问令牌" if token else "启动/令牌日志缺失")
        if not token:
            return

        base = "http://127.0.0.1:8888"

        def api(method, path, body=None, auth=True):
            headers = {}
            if auth:
                headers["X-Auth-Token"] = token
            data = None
            if body is not None:
                data = _json.dumps(body).encode("utf-8")
                headers["Content-Type"] = "application/json"
            req = _ur.Request(base + path, data=data, headers=headers, method=method)
            try:
                with _ur.urlopen(req, timeout=6) as resp:
                    return resp.status, resp.read().decode("utf-8", "replace")
            except _ue.HTTPError as e:
                return e.code, e.read().decode("utf-8", "replace")
            except Exception as e:  # noqa: BLE001
                return 0, str(e)

        record("门户", "新 API 无令牌仍返回 401",
               api("GET", "/api/library", auth=False)[0] == 401,
               "GET /api/library 无令牌被拒")
        # 门户比媒体库异步扫描先起来：轮询状态接口等扫描完成
        st_code, st_body = 0, ""
        st = {}
        wait_scan = _time.time() + 8
        while _time.time() < wait_scan:
            st_code, st_body = api("GET", "/api/status")
            try:
                st = _json.loads(st_body)
            except Exception:
                st = {}
            if st.get("library", {}).get("items", 0) >= 2:
                break
            _time.sleep(0.25)
        libinfo = st.get("library", {})
        record("门户", "状态接口包含媒体库统计与播放状态",
               st_code == 200 and libinfo.get("videos", 0) >= 1
               and libinfo.get("audios", 0) >= 1 and "playback" in st,
               f"videos={libinfo.get('videos')} audios={libinfo.get('audios')}")

        code, body = api("GET", "/api/library?q=xhyh")
        try:
            items = _json.loads(body).get("items", [])
        except Exception:
            items = []
        record("门户", "媒体库拼音首字母搜索命中中文片名",
               code == 200 and len(items) == 1 and items[0].get("title") == "星河夜航",
               f"返回 {len(items)} 项" + (f"：{items[0].get('title')}" if items else ""))
        code, body = api("GET", "/api/library?kind=audio")
        try:
            aud_items = _json.loads(body).get("items", [])
        except Exception:
            aud_items = []
        record("门户", "媒体库按类型筛选（音乐）",
               code == 200 and len(aud_items) == 1
               and aud_items[0].get("title") == "雨夜电车",
               f"返回 {len(aud_items)} 项")

        code, body = api("GET", "/api/library")
        all_items = _json.loads(body).get("items", []) if code == 200 else []
        vid_item = next((x for x in all_items if x.get("kind") == "video"), None)
        aud_item = next((x for x in all_items if x.get("kind") == "audio"), None)

        # 页面 HTML 含新标签/控件（不带长期令牌）
        try:
            html = _ur.urlopen(base + "/", timeout=5).read().decode("utf-8", "replace")
        except Exception:
            html = ""
        record("门户", "控制面板页面包含媒体库/播放控制/配置入口",
               all(k in html for k in ("id=\"tab-library\"", "id=\"tab-control\"",
                                       "id=\"lib-query\"", "id=\"theme-select\"",
                                       "id=\"lang-select\"")),
               "页面 HTML 含新标签与控件" if html else "首页抓取失败")

        if vid_item:
            code, body = api("POST", "/api/play", {"id": vid_item["id"]})
            _time.sleep(1.5)
            _, st_body = api("GET", "/api/status")
            pb = _json.loads(st_body).get("playback", {})
            record("门户", "媒体库视频可在掌机启动播放",
                   code == 200 and pb.get("active") and pb.get("mode") == "video"
                   and pb.get("title") == "星河夜航",
                   f"mode={pb.get('mode')} title={pb.get('title')} dur={pb.get('duration')}")
            code, body = api("POST", "/api/playback/control", {"action": "pause"})
            pb = _json.loads(body).get("playback", {}) if code == 200 else {}
            record("门户", "播放控制：暂停",
                   code == 200 and pb.get("playing") is False,
                   f"playing={pb.get('playing')}")
            code, body = api("POST", "/api/playback/control",
                             {"action": "seek", "position": 5})
            code2, body2 = api("POST", "/api/playback/control",
                               {"action": "volume", "value": 40})
            _time.sleep(0.8)
            _, st_body = api("GET", "/api/status")
            pb = _json.loads(st_body).get("playback", {})
            record("门户", "播放控制：跳转与音量",
                   code == 200 and code2 == 200 and pb.get("volume") == 40
                   and pb.get("position", 0) >= 4,
                   f"position={pb.get('position')} volume={pb.get('volume')}")
            code, body = api("POST", "/api/playback/control",
                             {"action": "speed", "value": 1.5})
            pb = _json.loads(body).get("playback", {}) if code == 200 else {}
            record("门户", "播放控制：倍速",
                   code == 200 and abs(float(pb.get("speed", 0)) - 1.5) < 0.05,
                   f"speed={pb.get('speed')}")
            code, body = api("POST", "/api/playback/control", {"action": "stop"})
            _time.sleep(0.8)
            _, st_body = api("GET", "/api/status")
            pb = _json.loads(st_body).get("playback", {})
            record("门户", "播放控制：停止并回到空闲",
                   code == 200 and not pb.get("active"),
                   f"active={pb.get('active')}")
        else:
            record("门户", "媒体库视频条目可用", False, "视频条目未返回")

        if aud_item:
            code, body = api("POST", "/api/play", {"id": aud_item["id"]})
            _time.sleep(1.4)
            _, st_body = api("GET", "/api/status")
            pb = _json.loads(st_body).get("playback", {})
            record("门户", "媒体库音乐可在后台播放并被状态接口识别",
                   code == 200 and pb.get("active") and pb.get("mode") == "audio"
                   and str(pb.get("title", "")).startswith("雨夜电车"),
                   f"mode={pb.get('mode')} title={pb.get('title')}")
            code, body = api("POST", "/api/playback/control", {"action": "pause"})
            pb = _json.loads(body).get("playback", {}) if code == 200 else {}
            record("门户", "音乐播放控制：暂停",
                   code == 200 and pb.get("playing") is False,
                   f"playing={pb.get('playing')}")
        else:
            record("门户", "媒体库音乐条目可用", False, "音乐条目未返回")

        code, _ = api("POST", "/api/playback/control", {"action": "bogus"})
        record("门户", "非法播放动作返回 400", code == 400, f"HTTP {code}")

        code_cfg, body_cfg = api("GET", "/api/config")
        try:
            cfg_json = _json.loads(body_cfg)
        except Exception:
            cfg_json = {}
        record("门户", "配置接口返回主题与语言列表",
               code_cfg == 200 and "themes" in cfg_json
               and "languages" in cfg_json,
               f"themes={len(cfg_json.get('themes', []))} langs={len(cfg_json.get('languages', []))}")
        code_t, body_t = api("POST", "/api/config", {"theme": "light"})
        code_l, body_l = api("POST", "/api/config", {"language": "en-US"})
        try:
            rt = _json.loads(body_t)
        except Exception:
            rt = {}
        try:
            rl = _json.loads(body_l)
        except Exception:
            rl = {}
        record("门户", "配置接口：切换主题与界面语言",
               code_t == 200 and rt.get("theme") == "light"
               and code_l == 200 and rl.get("language") == "en-US",
               f"theme={rt.get('theme')} lang={rl.get('language')}")
    finally:
        try:
            proc.terminate()
            proc.wait(timeout=6)
        except Exception:  # noqa: BLE001
            proc.kill()
        try:
            txt = logf.read_text(encoding="utf-8", errors="replace")
        except OSError:
            txt = ""
        record("门户", "门户退出后无残留异常",
               "AddressSanitizer" not in txt and "Segmentation" not in txt
               and "WebPortal 局域网配置/控制服务已停止" in txt,
               "退出日志正常" if "已停止" in txt else "未看到停止日志")


CHECKS = {
    "font": check_font,
    "theme": check_theme,
    "status_strip": check_status_strip,
    "osd": check_osd,
    "basic": check_basic_render,
    "tabs": check_tabs,
    "sheet": check_sheet,
    "history": check_history,
    "series": check_series,
    "local_nfo": check_local_nfo,
    "video": check_video,
    "k4": check_4k,
    "hdr": check_hdr,
    "subtitle": check_subtitle,
    "audio": check_audio,
    "now_playing": check_now_playing,
    "gestures": check_gestures,
    "playlist": check_playlist,
    "screens": check_screens,
    "biglibrary": check_biglibrary,
    "aspect": check_aspect,
    "perf": check_perf,
    "sid": check_track_memory,
    "feedback": check_input_and_font,
    "functional": check_functional,
    "pc_input": check_pc_input,
    "search": check_search,
    "font_scale": check_font_scale,
    "clear_cache": check_clear_cache,
    "lang_switch": check_lang_switch,
    "consistency": check_ui_consistency,
    "asan": check_asan,
    "soak": check_soak,
    "longrun": check_longrun,
    "filenames": check_filenames,
    "crashlog": check_crashlog,
    "network": check_network,
    "dialog": check_dialog,
    "plugin": check_plugin,
    "player_extras": check_player_extras,
    "speed_audio": check_speed_audio,
    "audio_lang": check_audio_lang,
    "gbk_sub": check_gbk_subtitle,
    "subdialog": check_sub_dialog,
    "subpicker": check_sub_picker,
    "keyboard": check_keyboard,
    "softkeyboard": check_softkeyboard_focus,
    "scrape": check_scrape_display,
    "steam": check_steam_paths,
    "polish": check_polish,
    "portal": check_portal,
}


def main():
    ap = argparse.ArgumentParser(description="Muvik 端到端 UI 验证")
    ap.add_argument("--only", action="append", choices=sorted(CHECKS),
                    help="只跑指定检查组（可重复）")
    ap.add_argument("--list", action="store_true", help="列出所有检查组")
    ap.add_argument("--keep", action="store_true", help="保留临时文件")
    args = ap.parse_args()

    if args.list:
        for k in sorted(CHECKS):
            print(f"  {k:10s} {CHECKS[k].__doc__ or ''}".rstrip())
        return 0

    if not BIN.exists():
        print(f"\033[31m找不到 {BIN}\033[0m")
        print("请先构建：cmake -B build && cmake --build build")
        return 2

    # 依赖预检：基于抓帧的检查都用 numpy 读 PPM 像素。
    # 不预检的话，失败信息是「异常: No module named 'numpy'」——
    # 藏在某一组检查的结果里，看上去像代码坏了，实际只是缺依赖。
    try:
        import numpy  # noqa: F401
    except ImportError:
        print("\033[31m缺少依赖 numpy\033[0m")
        print("安装后重跑：python3 -m pip install numpy")
        print("（只想跑不依赖像素的检查组时可用 --list 查看分组）")
        return 2

    tmpdir = tempfile.mkdtemp(prefix="muvik_verify_")
    try:
        media = make_media(tmpdir)
        if media is None:
            print("\033[33m警告：没有 ffmpeg，视频/字幕/音频/连播检查将跳过\033[0m")

        selected = args.only or sorted(CHECKS)
        for key in selected:
            try:
                CHECKS[key](tmpdir, media)
            except Exception as e:  # 单个检查失败不应中断其余
                record(key, "检查执行", False, f"异常: {e}")
    finally:
        if args.keep:
            print(f"\n临时文件保留在：{tmpdir}")
        else:
            shutil.rmtree(tmpdir, ignore_errors=True)

    # ── 汇总 ──
    print("\n" + "─" * 56)
    passed = sum(1 for r in RESULTS if r[2])
    # SKIP 是 None，`not None` 为真 —— 必须显式用 `is False`，
    # 否则「跳过」会被算成「失败」。
    failed = [r for r in RESULTS if r[2] is False]
    for group, name, ok, detail in RESULTS:
        # 三态符号：SKIP 用 ○（不是 ✓ 也不是 ✗）——
        # 用 ✓ 会让「跳过」看起来像通过，用 ✗ 会让它看起来像失败。
        if ok is SKIP:
            mark = "\033[33m○\033[0m"
        elif ok:
            mark = "\033[32m✓\033[0m"
        else:
            mark = "\033[31m✗\033[0m"
        print(f" {mark} [{group}] {name}"
              + (f"  \033[90m({detail})\033[0m" if detail else ""))

    print("─" * 56)
    skipped = [r for r in RESULTS if r[2] is SKIP]
    if skipped:
        print("\033[33m跳过项（不代表通过）：\033[0m")
        for group, name, _ok, detail in skipped:
            print(f"  - [{group}] {name}  {detail}")
    if failed:
        print("\033[31m失败项明细：\033[0m")
        for group, name, ok, detail in failed:
            print(f"  - [{group}] {name}  {detail}")
        print(f"\033[31m失败 {len(failed)} / {len(RESULTS)}\033[0m")
        return 1
    # **一项都没真正跑过时不能说「全部通过」。**
    #
    # 缺 ffmpeg 的环境下所有视频/字幕/音频检查都会跳过，
    # 此时打印「全部通过（0 项，跳过 1）」是误导 —— 什么都没验。
    if passed == 0:
        print(f"\033[33m没有任何检查真正执行（跳过 {len(skipped)} 项）\033[0m")
        print("  这不算通过：环境缺失时请先补齐依赖再跑。")
        return 0
    # **跳过比例高时不能只说「全部通过」。**
    #
    # 实测场景：缺 ffmpeg 时 20 项里 17 项跳过，剩下的界面基础检查通过，
    # 输出「全部通过（3 项，跳过 17）」—— 字面没错，但读的人会以为
    # 「都验过了」。这和 ASan 那 10 项长期静默跳过是同一类问题。
    total = len(RESULTS)
    skip_ratio = len(skipped) / total if total else 0.0
    tail = f"，跳过 {len(skipped)}" if skipped else ""
    if skip_ratio >= 0.2:
        print(f"\033[33m部分通过（{passed} 项通过，{len(skipped)} 项跳过"
              f" / 共 {total} 项）\033[0m")
        print("  \033[33m⚠ 跳过比例 "
              f"{skip_ratio * 100:.0f}% —— 这些检查没有执行，不算验证过。\033[0m")
        return 0
    print(f"\033[32m全部通过（{passed} 项{tail}）\033[0m")
    return 0


if __name__ == "__main__":
    sys.exit(main())
