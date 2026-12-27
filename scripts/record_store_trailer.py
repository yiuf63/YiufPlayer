#!/usr/bin/env python3
"""录制 Steam 商店真实 gameplay 预告片（可复现）。

不再用截图做推近/淡入幻灯片，而是：
  1. 在临时假 HOME 里生成程序化合成媒体（渐变画面 + 虚构字幕 + 双音轨）；
  2. 启动**真实的 deck-player 程序**（1920×1080@30fps GL 帧缓冲）；
  3. 通过 MUVIK_DEMO_TOUR=1 注入真实手柄/键盘输入，走完：
       媒体库浏览 → 进入文件夹 → 剧集详情 → 播放视频（真实画面+字幕）
       → 暂停/恢复 OSD → 快进进度 → 播放列表 → 音轨选择 → 字幕设置
       → 返回首页 → 搜索软键盘输入并提交 → 设置页 → 返回媒体库
  4. GL 帧缓冲逐帧写入 FIFO（MUVIK_FRAMEGRAB_PIPE），由 ffmpeg image2pipe
     直接编码成 H.264，不落 GB 级中间帧；
  5. 叠加程序化合成的柔和环境音（AAC 48kHz 立体声），并快速启动输出 MP4。

官方要求（https://partner.steamgames.com/doc/store/trailer）：
  · 最多 1920×1080、16:9、30/29.97 或 60/59.94 fps
  · 码率 5,000+ Kbps、H.264 + AAC 优先
  · 至少一支标记为 Gameplay，且至少一支应展示真实 gameplay

用法：
    python3 scripts/record_store_trailer.py
    python3 scripts/record_store_trailer.py --keep   # 保留临时目录/日志排查
"""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BIN = ROOT / "build" / "yiufplayer"
sys.path.insert(0, str(ROOT / "scripts"))
import gen_store_screenshots as shots_helpers  # noqa: E402


def run(cmd, **kw):
    kw.setdefault("stdin", subprocess.DEVNULL)
    return subprocess.run(cmd, check=True, **kw)


def probe(path, entries, stream=None):
    cmd = ["ffprobe", "-v", "error"]
    if stream:
        cmd += ["-select_streams", stream]
    cmd += ["-show_entries", entries, "-of", "default=nw=1:nk=1", str(path)]
    r = run(cmd, capture_output=True, text=True)
    return r.stdout.strip()


def make_dual_audio_episode(src, out, dur=300):
    """给剧集第 1 集追加第二条音轨（供预告片展示音轨选择；保留完整时长）。"""
    tmp = out.with_suffix(".tmp.mp4")
    run([
        "ffmpeg", "-y", "-loglevel", "error",
        "-i", str(src),
        "-f", "lavfi", "-i", f"sine=frequency=330:duration={dur}",
        "-f", "lavfi", "-i", f"sine=frequency=495:duration={dur}",
        "-map", "0:v", "-map", "1:a", "-map", "2:a",
        "-c:v", "copy", "-c:a", "aac", "-b:a", "96k",
        "-metadata:s:a:0", "language=chi", "-metadata:s:a:0", "title=中文",
        "-metadata:s:a:1", "language=eng", "-metadata:s:a:1", "title=English",
        "-shortest", str(tmp),
    ])
    tmp.replace(out)


def make_audio_bed(out_wav, dur):
    """程序化合成的柔和环境铺底音（无版权素材，双声道 48k）。"""
    import math
    import wave
    sr = 48000
    n = int(dur * sr)
    # 两个缓慢交替的和弦，低音量避免刺耳；每 200 个样本算一次包络
    with wave.open(str(out_wav), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(sr)
        buf = bytearray()
        two_pi = 2.0 * math.pi
        for i in range(n):
            t = i / sr
            fade_in = min(1.0, t / 1.5)
            fade_out = min(1.0, max(0.0, (dur - t) / 2.2))
            env = fade_in * fade_out
            # 轻微 LFO 让铺底不呆板
            lfo = 0.85 + 0.15 * math.sin(two_pi * 0.08 * t)
            # A 小调色彩：
            # 左: A2 110 + E3 164.81 + A3 220 + C4 261.63
            # 右: A2 110 + E3 164.81 + B3 246.94 + E4 329.63
            g = 2.2
            l = g * (0.030 * math.sin(two_pi * 110.0 * t) +
                     0.018 * math.sin(two_pi * 164.81 * t) +
                     0.012 * math.sin(two_pi * 220.0 * t) +
                     0.008 * math.sin(two_pi * 261.63 * t))
            r = g * (0.030 * math.sin(two_pi * 110.0 * t) +
                     0.018 * math.sin(two_pi * 164.81 * t) +
                     0.012 * math.sin(two_pi * 246.94 * t) +
                     0.008 * math.sin(two_pi * 329.63 * t))
            l = max(-1.0, min(1.0, l * env * lfo))
            r = max(-1.0, min(1.0, r * env * lfo))
            buf += int(l * 32767).to_bytes(2, "little", signed=True)
            buf += int(r * 32767).to_bytes(2, "little", signed=True)
        w.writeframes(buf)


def prepare_demo_env(tmp_base):
    """生成与截图脚本同风格的合成演示环境（不触碰真实个人文件）。"""
    fake_home = tmp_base / "fakehome_deck"
    cfg = fake_home / ".config" / "yiufplayer"
    cfg.mkdir(parents=True)
    tmp = fake_home / "Videos"
    (tmp / "星河夜航").mkdir(parents=True, exist_ok=True)
    (tmp / "Demos").mkdir(parents=True, exist_ok=True)
    for sub in ("Movies", "Music", "Downloads"):
        (fake_home / sub).mkdir(parents=True, exist_ok=True)

    (cfg / "libraries.dat").write_text(
        f"{tmp}/星河夜航|剧集演示|1|1700000000|\n"
        f"{tmp}/Demos|演示媒体|1|1700000000|\n",
        encoding="utf-8")

    def _meta_row(item_path, title, overview, date, genres, rating, runtime):
        sep = "\x1f"
        return sep.join([str(item_path), title, overview, "", "", date,
                         genres, str(rating), str(runtime), "demo", "1700000000"])

    meta_rows = []
    for i in range(1, 4):
        meta_rows.append(_meta_row(
            tmp / "星河夜航" / f"星河夜航.S01E{i:02d}.mp4",
            f"星河夜航 第{i:02d}集",
            "一座浮空城的守夜人，在每一集里拆解一个未解之谜。",
            "2024-03-08", "剧情,科幻", "8.6", "5"))
    meta_rows += [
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

    demos = tmp / "Demos"
    demos.mkdir(parents=True, exist_ok=True)
    if not any(demos.iterdir()):
        shots_helpers.make_sample_media(demos)

    # 给第 1 集加双音轨 + 外挂字幕（合成演示用，虚构对话，无版权内容）
    ep1 = tmp / "星河夜航" / "星河夜航.S01E01.mp4"
    if ep1.exists():
        make_dual_audio_episode(ep1, ep1, dur=300)
        (tmp / "星河夜航" / "星河夜航.S01E01.srt").write_text(
            "1\n"
            "00:00:00,000 --> 00:00:04,000\n"
            "The observatory lights are still on.\n\n"
            "2\n"
            "00:00:04,000 --> 00:00:08,000\n"
            "Let's check the night log before we go.\n\n"
            "3\n"
            "00:00:08,000 --> 00:00:12,000\n"
            "Another signal from the lower deck.\n\n"
            "4\n"
            "00:00:12,000 --> 00:00:16,000\n"
            "Keep the channel open until morning.\n\n"
            "5\n"
            "00:00:20,000 --> 00:00:24,000\n"
            "The city remembers every quiet night.\n\n"
            "6\n"
            "00:00:30,000 --> 00:00:34,000\n"
            "We can still make it back before dawn.\n",
            encoding="utf-8")

    # 复现首页「继续观看」：只给 Demos 下的独立视频写历史；
    # 剧集第 1 集保持未看，才能从片头播放并显示开头字幕。
    mp4s = sorted(demos.glob("*.mp4")) + sorted(demos.glob("*.mkv"))
    if mp4s:
        lines = ["# Muvik Playback History"]
        now = int(time.time())
        for i, m in enumerate(mp4s[:6]):
            pos = 90 + i * 40
            lines.append(f"{m}|{pos}|300|{now - i * 3600}|1|1|0")
        (cfg / "history.dat").write_text("\n".join(lines) + "\n",
                                         encoding="utf-8")
    return fake_home, cfg


def main():
    ap = argparse.ArgumentParser(description="录制真实 gameplay 商店预告片")
    ap.add_argument("--out", default=str(
        ROOT / "docs/store-assets/trailer/yiufplayer-trailer.mp4"))
    ap.add_argument("--keep", action="store_true", help="保留临时目录和日志")
    ap.add_argument("--end-ms", type=int, default=58000,
                    help="导览在主循环启动后第几毫秒结束（默认 58000）")
    args = ap.parse_args()

    for tool in ("ffmpeg", "ffprobe"):
        if not shutil.which(tool):
            print(f"需要 {tool}")
            return 1
    if not BIN.exists():
        print(f"找不到 {BIN}；先构建：cmake --build build")
        return 1

    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)

    tmp_base = Path(tempfile.gettempdir()) / "yiufplayer_trailer_rec"
    shutil.rmtree(tmp_base, ignore_errors=True)
    tmp_base.mkdir(parents=True)
    fake_home, cfg = prepare_demo_env(tmp_base)

    fifo = tmp_base / "frames.fifo"
    os.mkfifo(fifo)
    video_tmp = tmp_base / "video_only.mp4"
    audio_wav = tmp_base / "bed.wav"
    log_path = tmp_base / "app.log"

    # ffmpeg 先阻塞等 FIFO 写端；程序第一次抓帧时才打开写端。
    ff_cmd = [
        "ffmpeg", "-y", "-loglevel", "warning",
        "-f", "image2pipe", "-framerate", "30", "-vcodec", "ppm",
        "-i", str(fifo),
        "-an", "-c:v", "libx264", "-preset", "fast", "-pix_fmt", "yuv420p",
        "-r", "30",
        "-b:v", "6500k", "-minrate", "6500k", "-maxrate", "6500k",
        "-bufsize", "13M", "-x264-params", "nal-hrd=cbr:force-cfr=1",
        "-movflags", "+faststart", str(video_tmp),
    ]
    ff = subprocess.Popen(ff_cmd, stdin=subprocess.DEVNULL,
                          stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                          text=True)

    env = dict(os.environ)
    env.update({
        "HOME": str(fake_home),
        "XDG_CONFIG_HOME": str(cfg.parent),
        "MUVIK_WINDOW": "1920x1080",
        "MUVIK_LANG": "zh-CN",
        "MUVIK_FRAMEGRAB": str(tmp_base / "unused.ppm"),
        "MUVIK_FRAMEGRAB_PIPE": str(fifo),
        "MUVIK_FRAMEGRAB_AT_MS": "8000",
        "MUVIK_FRAMEGRAB_INTERVAL_MS": "33",
        "MUVIK_FRAMEGRAB_COUNT": "4000",
        "MUVIK_FRAMEGRAB_EXIT": "0",
        "MUVIK_DEMO_TOUR": "1",
        "MUVIK_DEMO_TOUR_END_MS": str(args.end_ms),
    })
    print(f"录制真实操作画面（{args.end_ms - 8000}ms → 1920×1080@30fps）…")
    t0 = time.time()
    with open(log_path, "w", encoding="utf-8") as logf:
        app = subprocess.Popen([str(BIN)], env=env, stdout=logf,
                               stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
        try:
            rc = app.wait(timeout=100)
        except subprocess.TimeoutExpired:
            app.kill()
            rc = -9
            print("✗ 程序录制超时")
    ff_err = ""
    try:
        _, ff_err = ff.communicate(timeout=180)
    except subprocess.TimeoutExpired:
        ff.kill()
        _, ff_err = ff.communicate()
    elapsed = time.time() - t0

    ok = (rc == 0 and ff.returncode == 0 and video_tmp.exists() and
          video_tmp.stat().st_size > 100000)
    if not ok:
        print(f"✗ 录制失败：app rc={rc} ffmpeg rc={ff.returncode} "
              f"耗时={elapsed:.1f}s")
        if ff_err:
            print(ff_err[-2000:])
        log_txt = log_path.read_text(encoding="utf-8", errors="ignore")
        print(log_txt[-2500:])
        if args.keep:
            print(f"临时目录: {tmp_base}")
        return 1

    dur = float(probe(video_tmp, "format=duration"))
    print(f"视频录制完成：{dur:.1f}s（耗时 {elapsed:.1f}s）")

    # 程序化柔和铺底音，不采样任何第三方内容
    make_audio_bed(audio_wav, dur)
    run([
        "ffmpeg", "-y", "-loglevel", "error",
        "-i", str(video_tmp), "-i", str(audio_wav),
        "-map", "0:v:0", "-map", "1:a:0",
        "-c:v", "copy", "-c:a", "aac", "-b:a", "192k", "-ar", "48000", "-ac", "2",
        "-shortest", "-movflags", "+faststart", str(out),
    ])

    log_txt = log_path.read_text(encoding="utf-8", errors="ignore")
    demo_lines = [ln for ln in log_txt.splitlines() if "[demo]" in ln]
    print(f"已生成 {out} ({out.stat().st_size / 1024 / 1024:.1f} MB)")
    for ln in demo_lines:
        print("  " + ln.split("]", 1)[-1].strip() if "]" in ln else ln)
    if args.keep:
        print(f"临时目录: {tmp_base}")
    else:
        shutil.rmtree(tmp_base, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
