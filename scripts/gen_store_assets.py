#!/usr/bin/env python3
"""生成 Steam 商店宣传图（2026 官方尺寸）。

为什么用脚本生成而不是用图像模型：
    宣传图需要**精确的尺寸、精确的 logo、精确的字体**。Valve 对每种
    胶囊图有固定像素要求，且明确要求「宣传图需包含清楚易读的产品
    名称或标志」。用生成模型做这件事会得到尺寸不准、logo 变形、
    文字拼错的图 —— 那是审核退回的常见原因。

    logo 的几何定义在 resources/icon/logo.svg 里，只有 6 个图元，
    用 PIL 按比例重绘既准确又可复现；字体用仓库自带 font-bold.ttf，
    保证 macOS / Linux 生成结果一致。

官方规格（2024-08 起，旧尺寸不再接受）：
    Header Capsule        920×430
    Small Capsule         462×174
    Main Capsule          1232×706
    Vertical Capsule      748×896
    Library Capsule       600×900
    Library Header        920×430
    Library Hero          3840×1240 PNG（无任何文字，中心 860×380 安全区）
    Library Logo          1280×720 PNG RGBA 透明（仅 logotype + 可选 logomark）
    Page Background       1438×810（可选，低对比氛围图）
    App Icon              184×184 JPG
    Shortcut Icon         256×256 PNG（透明，来源于 resources/icon/icon.png）

用法：
    python3 scripts/gen_store_assets.py
    python3 scripts/gen_store_assets.py <capsules输出目录> [icons输出目录]
"""

import os
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parent.parent

# ── 品牌参数（与 resources/icon/logo.svg、src/ui/design.cpp 对齐）──
BG_DARK = (9, 12, 17)            # #090C11
BG_DEEP = (16, 27, 38)           # 深青蓝渐变
BG_PANEL = (20, 27, 36)          # #141B24
ICE = (98, 199, 245)             # #62C7F5 accent
ICE_DIM = (52, 124, 160)
INK = (242, 245, 247)            # #F2F5F7
DIM = (180, 194, 208)            # #B4C2D0

# logo 在 512 画布上的原始坐标（来自 logo.svg）
LOGO_BODY = (96, 170, 320, 150, 56)      # x, y, w, h, r
LOGO_GRIP_L = (92, 248, 104, 104, 44)
LOGO_GRIP_R = (316, 248, 104, 104, 44)
LOGO_SCREEN = (150, 196, 212, 98, 14)
LOGO_TRI = ((220, 202), (220, 288), (294, 245))

BUNDLED_FONT_BOLD = ROOT / "resources" / "font" / "font-bold.ttf"
BUNDLED_FONT_REG = ROOT / "resources" / "font" / "font.ttf"


def font(size, bold=True):
    """优先用仓库自带字体，保证跨平台/CI 一致；失败才用系统字体。"""
    candidates = [BUNDLED_FONT_BOLD if bold else BUNDLED_FONT_REG]
    candidates += [
        Path("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"),
        Path("/System/Library/Fonts/HelveticaNeue.ttc"),
    ]
    for p in candidates:
        if p.exists():
            try:
                return ImageFont.truetype(str(p), max(1, int(size)))
            except Exception:
                continue
    return ImageFont.load_default()


def _line_color(y, h, c0, c1):
    t = y / max(1, h - 1)
    # 轻微 ease-in-out，避免中点出现明显色带
    t = t * t * (3.0 - 2.0 * t)
    return tuple(int(c0[i] + (c1[i] - c0[i]) * t) for i in range(3))


def bg_gradient(img, c0=BG_DARK, c1=BG_DEEP):
    """竖向渐变底。"""
    w, h = img.size
    d = ImageDraw.Draw(img)
    for y in range(h):
        d.line([(0, y), (w, y)], fill=_line_color(y, h, c0, c1))


def add_glow(img, cx, cy, rx, ry, color, strength=70, blur_ratio=0.18):
    """柔和径向光晕（用低分辨率遮罩 + 高斯模糊，避免大图逐像素计算）。"""
    w, h = img.size
    scale = 4
    sw, sh = max(32, w // scale), max(32, h // scale)
    mask = Image.new("L", (sw, sh), 0)
    md = ImageDraw.Draw(mask)
    scx, scy = cx / scale, cy / scale
    srx, sry = rx / scale, ry / scale
    steps = 36
    for i in range(steps, 0, -1):
        t = i / steps
        v = int(strength * (1.0 - t) ** 1.8)
        md.ellipse([scx - srx * t, scy - sry * t,
                    scx + srx * t, scy + sry * t], fill=v)
    mask = mask.filter(ImageFilter.GaussianBlur(radius=max(4, int(min(sw, sh) * blur_ratio))))
    mask = mask.resize((w, h), Image.BILINEAR)
    glow = Image.new("RGB", (w, h), color)
    return Image.composite(glow, img, mask)


def add_vignette(img, top=0.0, bottom=0.0, side=0.0, color=(4, 6, 9)):
    """可选上下/两侧压暗，保证标题/logo 对比度。

    三个方向必须分别画到独立 mask 再取逐像素最大值；直接在同一张
    mask 上叠画会用侧边的低值覆盖底部的渐变（会留下矩形暗块）。
    """
    from PIL import ImageChops
    w, h = img.size
    mask = Image.new("L", (w, h), 0)
    if top > 0:
        m = Image.new("L", (w, h), 0)
        d = ImageDraw.Draw(m)
        for y in range(int(h * 0.42)):
            a = int(255 * top * (1.0 - y / max(1.0, h * 0.42)) ** 1.4)
            d.line([(0, y), (w, y)], fill=a)
        mask = ImageChops.lighter(mask, m)
    if bottom > 0:
        m = Image.new("L", (w, h), 0)
        d = ImageDraw.Draw(m)
        for y in range(int(h * 0.48)):
            yy = h - 1 - y
            a = int(255 * bottom * (1.0 - y / max(1.0, h * 0.48)) ** 1.3)
            d.line([(0, yy), (w, yy)], fill=a)
        mask = ImageChops.lighter(mask, m)
    if side > 0:
        m = Image.new("L", (w, h), 0)
        d = ImageDraw.Draw(m)
        for x in range(int(w * 0.28)):
            a = int(255 * side * (1.0 - x / max(1.0, w * 0.28)) ** 1.4)
            d.line([(x, 0), (x, h)], fill=a)
            d.line([(w - 1 - x, 0), (w - 1 - x, h)], fill=a)
        mask = ImageChops.lighter(mask, m)
    dark = Image.new("RGB", (w, h), color)
    return Image.composite(dark, img, mask)


def draw_artwork(w, h, seed=0, warm=False, subtle=False):
    """程序化背景：深空蓝渐变 + 冰蓝/青色光晕 + 电影感细线，不含文字/版权素材。"""
    img = Image.new("RGB", (w, h), BG_DARK)
    c1 = (34, 24, 18) if warm else BG_DEEP
    bg_gradient(img, BG_DARK, c1)
    k = min(w, h)
    # 两团主光：冷青 + 冰蓝，位置随画幅变化
    img = add_glow(img, w * 0.78, h * 0.34, w * 0.36, h * 0.55,
                   (28, 70, 94) if not warm else (72, 42, 26), 64, 0.20)
    img = add_glow(img, w * 0.18, h * 0.78, w * 0.32, h * 0.46,
                   (18, 48, 68) if not warm else (44, 28, 20), 55, 0.22)
    img = add_glow(img, w * 0.50, h * 0.46, w * 0.26, h * 0.34,
                   (24, 64, 86), 36, 0.25)
    # 细线纹理：低对比弧线/斜线，带出“放映室光束”气质（无文字）
    overlay = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    od = ImageDraw.Draw(overlay)
    line_alpha = 10 if subtle else 16
    step = max(18, int(k / 16))
    for i in range(-h, w + h, step):
        od.line([(i, 0), (i + int(h * 0.45), h)],
                fill=ICE + (line_alpha,), width=1)
    # 中央椭圆环：呼应“屏幕/镜头”
    for r_scale, alpha in ((0.33, 12), (0.45, 8)):
        rx, ry = w * r_scale * 0.72, h * r_scale * 0.62
        od.ellipse([w / 2 - rx, h / 2 - ry, w / 2 + rx, h / 2 + ry],
                   outline=INK + (alpha,), width=max(1, int(k / 260)))
    # 上下细边框线（很淡）
    od.line([(0, int(h * 0.055)), (w, int(h * 0.055))], fill=INK + (8,), width=1)
    od.line([(0, h - 1 - int(h * 0.055)), (w, h - 1 - int(h * 0.055))],
            fill=INK + (8,), width=1)
    img = Image.alpha_composite(img.convert("RGBA"), overlay).convert("RGB")
    # 上下暗角：保证 logo/产品名可读
    top = 0.10 if subtle else 0.22
    bot = 0.08 if subtle else 0.34
    img = add_vignette(img, top=top, bottom=bot, side=0.06 if not subtle else 0.02)
    return img


def draw_logo(img, cx, cy, size, ink=None, accent=None):
    """在 (cx, cy) 处居中画一个 size×size 的 logo。

    「屏幕」是**真正的负空间**（不是填一块深色）。用 4x 超采样再缩小，
    避免 PIL rounded_rectangle 边缘锯齿。
    """
    ink = ink or INK
    accent = accent or ICE
    ss = 4
    big = max(4, int(size) * ss)
    s = big / 512.0

    def box(spec):
        x, y, w, h, r = spec
        return [x * s, y * s, (x + w) * s, (y + h) * s], r * s

    mask = Image.new("L", (big, big), 0)
    md = ImageDraw.Draw(mask)
    for spec in (LOGO_BODY, LOGO_GRIP_L, LOGO_GRIP_R):
        xy, r = box(spec)
        md.rounded_rectangle(xy, radius=r, fill=255)
    xy, r = box(LOGO_SCREEN)
    md.rounded_rectangle(xy, radius=r, fill=0)
    mask = mask.resize((int(size), int(size)), Image.LANCZOS)

    layer = Image.new("RGBA", (int(size), int(size)), (0, 0, 0, 0))
    layer.paste(Image.new("RGBA", (int(size), int(size)), ink + (255,)), (0, 0), mask)

    tri = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    td = ImageDraw.Draw(tri)
    td.polygon([(px * s, py * s) for px, py in LOGO_TRI], fill=accent + (255,))
    tri = tri.resize((int(size), int(size)), Image.LANCZOS)

    x = int(cx - size / 2)
    y = int(cy - size / 2)
    img.paste(tri, (x, y), tri)
    img.paste(layer, (x, y), layer)


def text_size(draw, text, f):
    bbox = draw.textbbox((0, 0), text, font=f)
    return bbox[2] - bbox[0], bbox[3] - bbox[1]


def make_capsule(w, h, out, title, logo_size, title_size, warm=False):
    """标准 capsule：程序化氛围底 + 居中 logomark + 产品名（仅标题文字）。"""
    img = draw_artwork(w, h, warm=warm)
    # 标题区再压暗一点，保证任何缩放下白字对比
    img = add_vignette(img, top=0.0, bottom=0.36, side=0.02)

    logo_cy = h * 0.345
    draw_logo(img, w / 2, logo_cy, logo_size)

    lines = title.split("\n")
    f = font(title_size, bold=True)
    d = ImageDraw.Draw(img)
    line_h = title_size * 1.14
    block_h = line_h * len(lines)
    # 标题块中心略低于 logo，给小尺寸留清晰字距
    title_cy = h * 0.70
    y = title_cy - block_h / 2 + line_h / 2
    for ln in lines:
        # 加极淡阴影提升亮背景上的清晰度
        d.text((w / 2 + max(1, title_size * 0.025),
                y + max(1, title_size * 0.035)), ln,
               font=f, fill=(4, 7, 10), anchor="mm")
        d.text((w / 2, y), ln, font=f, fill=INK, anchor="mm")
        y += line_h
    img.save(out, "PNG")
    return out


def make_page_background(w, h, out):
    """可选商店背景：低对比、无文字，避免抢截图/描述内容。"""
    img = draw_artwork(w, h, subtle=True)
    # 进一步压低整体亮度，背景只做氛围
    img = Image.blend(img, Image.new("RGB", (w, h), (7, 10, 14)), 0.28)
    img.save(out, "PNG")
    return out


def make_library_hero(w, h, out):
    """库主视觉：**不含任何文字**，关键图形在居中 860×380 安全区内。"""
    img = draw_artwork(w, h)
    # 中央光晕 + 播放器图标：尺寸小于安全区高度，整体居中
    img = add_glow(img, w * 0.5, h * 0.5, w * 0.30, h * 0.42, (22, 58, 78), 46, 0.26)
    draw_logo(img, w * 0.5, h * 0.5, int(380 * 0.86))
    img.save(out, "PNG")
    return out


def make_library_logo(out, w=1280, h=720):
    """库徽标：透明背景 RGBA；仅完整产品字标 + 可选 logomark，无其它文字。"""
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    title = "Yiuf Player"
    # 自适应字标尺寸，让整体 lockup 占画面约 75% 宽、且高度合适
    size = 132
    while size > 60:
        f = font(size, bold=True)
        tw, th = text_size(d, title, f)
        logo_sz = int(size * 1.28)
        total = logo_sz + int(size * 0.34) + tw
        if total <= w * 0.80:
            break
        size -= 4
    f = font(size, bold=True)
    tw, th = text_size(d, title, f)
    logo_sz = int(size * 1.28)
    gap = int(size * 0.34)
    total_w = logo_sz + gap + tw
    x0 = (w - total_w) / 2.0
    cy = h * 0.5
    draw_logo(img, x0 + logo_sz / 2.0, cy, logo_sz)
    tx = x0 + logo_sz + gap + tw / 2.0
    # 透明底上的字标：仅完整产品字标（可叠加在 hero 上）
    d.text((tx, cy), title, font=f, fill=INK + (255,), anchor="mm")
    img.save(out, "PNG")
    return out


def make_app_icon(out, size=184):
    """App Icon：184×184 不透明 JPG，深色底 + 居中 logomark（不放小字，保持清晰）。"""
    img = draw_artwork(size, size)
    img = add_glow(img, size * 0.5, size * 0.45, size * 0.47, size * 0.47,
                   (28, 68, 92), 58, 0.22)
    draw_logo(img, size * 0.5, size * 0.5, int(size * 0.68))
    img.save(out, "JPEG", quality=95, subsampling=0)
    return out


def make_shortcut_icon(out, size=256):
    """Shortcut Icon：256×256 PNG；使用仓库既有品牌图标（透明背景）。"""
    src = ROOT / "resources" / "icon" / "icon.png"
    if src.exists():
        im = Image.open(src).convert("RGBA")
        if im.size != (size, size):
            im = im.resize((size, size), Image.LANCZOS)
        im.save(out, "PNG")
    else:
        img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
        draw_logo(img, size / 2, size / 2, int(size * 0.78))
        img.save(out, "PNG")
    return out


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else str(ROOT / "docs/store-assets/capsules")
    icons_dir = (sys.argv[2] if len(sys.argv) > 2
                 else str(ROOT / "docs/store-assets/icons"))
    os.makedirs(out_dir, exist_ok=True)
    os.makedirs(icons_dir, exist_ok=True)
    made = []

    # 官方 2026 尺寸（2024-08 之后）——旧尺寸不再接受
    made.append(make_capsule(920, 430, f"{out_dir}/header-capsule.png",
                             "Yiuf Player", 150, 76))
    made.append(make_capsule(462, 174, f"{out_dir}/small-capsule.png",
                             "Yiuf Player", 62, 32, warm=True))
    made.append(make_capsule(1232, 706, f"{out_dir}/main-capsule.png",
                             "Yiuf Player", 250, 124))
    made.append(make_capsule(748, 896, f"{out_dir}/vertical-capsule.png",
                             "Yiuf\nPlayer", 250, 100, warm=True))
    made.append(make_capsule(600, 900, f"{out_dir}/library-capsule.png",
                             "Yiuf\nPlayer", 196, 78))
    # Library Header 与商店 Header 同尺寸；可共用同一套 art
    made.append(make_capsule(920, 430, f"{out_dir}/library-header.png",
                             "Yiuf Player", 150, 76))
    made.append(make_page_background(1438, 810, f"{out_dir}/page-background.png"))
    made.append(make_library_hero(3840, 1240, f"{out_dir}/library-hero.png"))
    made.append(make_library_logo(f"{out_dir}/library-logo.png"))
    # App Icon / Shortcut Icon 输出到独立 icons/ 目录（官方归为 Community/Client Icons）
    made.append(make_app_icon(f"{icons_dir}/app-icon.jpg"))
    made.append(make_shortcut_icon(f"{icons_dir}/shortcut-icon.png"))

    for p in made:
        im = Image.open(p)
        print(f"  {os.path.basename(p):26s} {im.size[0]}x{im.size[1]} "
              f"mode={im.mode} format={im.format}")


if __name__ == "__main__":
    main()
