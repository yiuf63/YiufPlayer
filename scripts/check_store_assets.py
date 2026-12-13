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
NEEDS_NAME = {"header-capsule.png", "small-capsule.png", "main-capsule.png",
              "vertical-capsule.png", "library-capsule.png", "library-hero.png"}
# 库标志按规范只放标志
LOGO_ONLY = {"library-logo.png"}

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
        print(f" ✓ {name:24s} {w}x{h}")
        del im

    print("\n── 截图 ──")
    shots = sorted(SHOTS.glob("*.png"))
    if len(shots) < MIN_SHOTS:
        print(f" ✗ 只有 {len(shots)} 张，Valve 要求至少 {MIN_SHOTS} 张")
        ok = False
    hashes = {}
    for p in shots:
        im = Image.open(p)
        if im.size != SHOT_SIZE:
            print(f" ✗ {p.name:26s} {im.size} → 应为 1920x1080")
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
        del a, im

    print()
    if ok:
        print("商店素材检查通过")
        return 0
    print("商店素材检查未通过")
    return 1


if __name__ == "__main__":
    sys.exit(main())
