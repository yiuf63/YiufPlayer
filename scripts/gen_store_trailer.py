#!/usr/bin/env python3
"""生成 Steam 商店页宣传片（Trailer）。

## 为什么必须有

Valve 官方文档（https://partner.steamgames.com/doc/store/trailer）原文：

> As part of the release process on Steam, you will be required to upload
> a trailer for your product.

**这是发版必需项**，不是可选项。此前差距清单里漏了这一条 ——
即使商店页文字、截图、系统需求全部就绪，没有宣传片仍然发不了版。

## 规格（同官方文档）

| 项 | 要求 |
| :--- | :--- |
| 分辨率 | 最高 1920×1080（16:9 优先） |
| 帧率 | 30/29.97 或 60/59.94 fps |
| 码率 | 5,000+ Kbps |
| 容器 | .mov / .wmv / .mp4 |
| 编码 | H.264 视频 + AAC 音频（首选） |

## 做法

不录制真实操作（那需要一个会动的桌面 + 人操作），而是用已有的
12 张 1920×1080 界面截图剪一支无声演示片：

- 每张停留 3 秒，配**缓慢推近**（zoompan），避免静态画面看着像 PPT
- 片段间用 xfade 淡入淡出
- 最后统一编码为 H.264 / yuv420p / 6000 kbps / 30fps

这样产出的视频**完全由程序生成、可复现**，不含任何外部素材，
也与商店截图的画面一致（同一批截图）。

## 注意：这是「演示片」，不是「操作录屏」

Valve 没有要求宣传片必须是录屏。但审核可能希望看到产品真实运行。
本脚本产出的是界面演示；**如果后续有条件录屏，应该替换成录屏**。
这一点写在这里，避免后人误以为已经是最佳形态。
"""

import argparse
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SHOTS = ROOT / "docs" / "store-assets" / "screenshots"
OUT = ROOT / "docs" / "store-assets" / "trailer"

# 每张停留秒数 / 转场时长
SEG_SECONDS = 3.0
XFADE_SECONDS = 0.4
FPS = 30
BITRATE = "6000k"        # Valve: 5,000+ Kbps


def run(cmd, desc):
    # ffmpeg 会读 stdin 收交互命令；不关掉且父进程不停，会永久阻塞
    #（AGENTS.md 陷阱 13）。所有调用统一走这里。
    r = subprocess.run(cmd, stdin=subprocess.DEVNULL,
                       capture_output=True, text=True)
    if r.returncode != 0:
        print(f"  ✗ {desc} 失败：{r.stderr.strip()[:300]}")
        return False
    return True


def main():
    ap = argparse.ArgumentParser(description="生成 Steam 商店宣传片")
    ap.add_argument("--out", default=str(OUT))
    ap.add_argument("--keep-segments", action="store_true",
                    help="保留中间片段（排查用）")
    args = ap.parse_args()

    if not shutil.which("ffmpeg"):
        print("需要 ffmpeg")
        return 1

    shots = sorted(SHOTS.glob("*.png"))
    if len(shots) < 5:
        print(f"截图不足（{len(shots)} 张），先跑 gen_store_screenshots.py")
        return 1

    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)
    seg_dir = out_dir / "_segments"
    if seg_dir.exists():
        shutil.rmtree(seg_dir)
    seg_dir.mkdir(parents=True)

    print(f"=== 生成 {len(shots)} 个片段（每段 {SEG_SECONDS}s）===")
    segs = []
    for i, shot in enumerate(shots):
        seg = seg_dir / f"seg_{i:02d}.mp4"
        # 缓慢推近：从 1.0 倍到 1.06 倍，持续整段。
        #
        # **`d` 必须设 1。**
        #
        # zoompan 的 `d` 是「每个输入帧输出多少帧」。`-loop 1` 会让
        # 图片按 fps 重复 3 秒 = 90 个输入帧；若再写 `d=90`，
        # 每个输入帧都输出 90 帧 —— 时长会从 3 秒暴涨到 270 秒。
        # 实测第一版就是这样得到一支 253.6 秒的「宣传片」。
        # 设 `d=1`：一个输入帧对应一个输出帧，`on` 就是输出帧序号。
        frames = int(SEG_SECONDS * FPS)
        vf = (f"scale=1920:1080:force_original_aspect_ratio=decrease,"
              f"pad=1920:1080:(ow-iw)/2:(oh-ih)/2,"
              f"zoompan=z='1+0.06*on/{frames}':d=1:"
              f"x='iw/2-(iw/zoom/2)':y='ih/2-(ih/zoom/2)':"
              f"s=1920x1080:fps={FPS},"
              f"format=yuv420p")
        ok = run(["ffmpeg", "-y", "-loglevel", "error",
                  "-loop", "1", "-framerate", str(FPS),
                  "-t", str(SEG_SECONDS), "-i", str(shot),
                  "-vf", vf, "-c:v", "libx264", "-preset", "medium",
                  str(seg)], f"片段 {shot.name}")
        if not ok:
            return 1
        segs.append(seg)

    # 串联：用 xfade 逐段过渡。
    #
    # 拼接 n 段的 offset 计算：第 k 次转场的 offset = k*(段长-转场长)。
    # 写错这个会让视频时长忽长忽短或丢帧。
    print("=== 串联片段（xfade）===")
    inputs = []
    for s in segs:
        inputs += ["-i", str(s)]
    filt = []
    cur = "[0:v]"
    for k in range(1, len(segs)):
        nxt = f"[v{k}]"
        offset = k * (SEG_SECONDS - XFADE_SECONDS)
        # **转场用 fadeblack，不用 crossfade。**
        #
        # 实测（第 158 轮）：`xfade=transition=fade` 是交叉溶解 ——
        # 两张**文字密集的界面**在中间帧同时以 ~50% 叠加，看起来像
        # 重影（历史页的列表与设置页的列表叠在一起，字全糊了）。
        # 第 8 秒抓帧时特别明显。
        #
        # `fadeblack` 先淡出到黑再淡入，中间帧是纯黑，干净利落；
        # 对 UI 截图这类满屏文字的画面比交叉溶解合适得多。
        filt.append(f"{cur}[{k}:v]xfade=transition=fadeblack:"
                    f"duration={XFADE_SECONDS}:offset={offset:.2f}{nxt}")
        cur = nxt
    filter_complex = ";".join(filt)

    silent = out_dir / "_silent.mp4"
    ok = run(["ffmpeg", "-y", "-loglevel", "error"] + inputs +
             ["-filter_complex", filter_complex, "-map", cur,
              "-c:v", "libx264", "-preset", "medium", "-r", str(FPS),
              "-b:v", BITRATE, "-pix_fmt", "yuv420p", str(silent)],
             "串联")
    if not ok:
        return 1

    # 加一条静音 AAC 音轨：Valve 规格写的是「H.264 视频 + AAC 音频」，
    # 没有音轨的 mp4 在部分播放器/审核流程里会被当成异常。
    # 用 anullsrc 生成静音，长度对齐视频。
    print("=== 加静音音轨并封装 ===")
    final = out_dir / "yiufplayer-trailer.mp4"
    ok = run(["ffmpeg", "-y", "-loglevel", "error",
              "-i", str(silent),
              "-f", "lavfi", "-i", "anullsrc=channel_layout=stereo:sample_rate=48000",
              "-shortest", "-c:v", "copy", "-c:a", "aac", "-b:a", "128k",
              str(final)], "加音轨")
    silent.unlink(missing_ok=True)
    if not args.keep_segments:
        shutil.rmtree(seg_dir, ignore_errors=True)

    if not ok or not final.exists():
        print("✗ 生成失败")
        return 1

    size_mb = final.stat().st_size / 1048576
    # `--out` 指到仓库外（如 /tmp 试跑）时 relative_to 会抛 ValueError，
    # 整个脚本已经产出视频却以异常退出 —— 落盘前就打印路径，不做相对化。
    try:
        shown = final.relative_to(ROOT)
    except ValueError:
        shown = final
    print(f"✓ {shown} ({size_mb:.1f} MB)")
    print("  验证规格：")
    r = subprocess.run(["ffprobe", "-v", "error", "-show_entries",
                        "stream=codec_name,width,height,r_frame_rate,bit_rate",
                        "-of", "default=nw=1", str(final)],
                       stdin=subprocess.DEVNULL, capture_output=True,
                       text=True)
    for ln in r.stdout.splitlines():
        print("   ", ln)
    return 0


if __name__ == "__main__":
    sys.exit(main())
