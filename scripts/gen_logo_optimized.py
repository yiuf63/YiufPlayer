#!/usr/bin/env python3
"""生成保留原 Logo 理念的优化变体 V1/V2/V3（矢量 + 程序化重绘）。

设计约束（owner 决定保留原理念）：
  - 深海军蓝底 + 白色掌机/屏幕轮廓 + 单一冰蓝#62C7F5 强调色 + 播放三角；
  - 不加摇杆/十字键/小按钮；不再用斜线/同心圆装饰；
  - 每个变体有一个可记忆的自有细节：
      V1 Play-Corner Deck  : 机身与屏幕开口同向切角（播放方向）
      V2 Media Card Deck   : 顶部插入式媒体卡轮廓（本地/离线媒体）
      V3 Shelf Dock Deck   : 掌机置于媒体层架/底座上（本地媒体库/桌面）
  - 字标：Noto Sans Regular 自绘字标系统（Yiuf 较大、略加粗、紧字距；
    Player 较小、宽字距；i 的点改为冰蓝圆角方点）；SVG 中全部转轮廓路径；
  - 透明 Library Logo 同时输出深底用白字版与浅底用深色墨版；
  - 按 Steam 各素材尺寸重新构图，不再全部套同一居中模板；
  - 所有最终图形均为**程序化/矢量重绘，非 AI 生成**（未调用生图模型）。

注意：本脚本只写 docs/store-assets/logo-optimized/，**绝不覆盖**
docs/store-assets/{capsules,icons}/ 或 resources/icon/ 里的生产素材。

依赖：Pillow、numpy、fontTools（用于把字标字形转成 SVG 路径）。
用法：
    pip install fonttools
    python3 scripts/gen_logo_optimized.py
    # 可指定输出目录：
    python3 scripts/gen_logo_optimized.py <输出目录>
"""

import math
import os
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

try:
    from fontTools.ttLib import TTFont
    from fontTools.pens.svgPathPen import SVGPathPen
    from fontTools.pens.transformPen import TransformPen
except ImportError as e:  # pragma: no cover
    raise SystemExit(
        "需要 fontTools 生成 SVG 字形路径：pip install fonttools\n"
        f"原始错误：{e}")

ROOT = Path(__file__).resolve().parent.parent
FONT_PATH = ROOT / "resources" / "font" / "font.ttf"
OUT_ROOT = Path(sys.argv[1]) if len(sys.argv) > 1 else (
    ROOT / "docs" / "store-assets" / "logo-optimized")

INK_LIGHT = (242, 245, 247)       # #F2F5F7（深色底用）
ACCENT_LIGHT = (98, 199, 245)     # #62C7F5
INK_DARK = (15, 23, 34)           # #0F1722（浅色底用）
ACCENT_DARK = (24, 134, 180)      # #1886B4（浅底上更清晰）
BG_DARK = (9, 12, 17)             # #090C11
BG_DEEP = (12, 25, 37)            # 略亮深海军蓝
SURFACE = (20, 27, 36)            # #141B24
DIM = (150, 168, 184)

VARIANTS = {
    "V1": {
        "dir": "V1-play-corner",
        "title": "V1 · Play-Corner Deck",
        "tagline": "Original handheld + chamfered play-corner shell & matching screen aperture",
        "desc": "最接近原 logo：保留掌机轮廓与屏幕/播放三角；把机身右上角与屏幕开口做成同向切角，"
                "让“播放方向”成为外形的一部分；无额外零件，32px 仍保持剪影。",
    },
    "V2": {
        "dir": "V2-media-card",
        "title": "V2 · Media Card Deck",
        "tagline": "Handheld with inserted media card tab (local / offline library cue)",
        "desc": "在掌机轮廓顶部加入一张带切角的媒体卡（本地媒体/离线库暗示），不改屏幕与播放三角；"
                "轮廓在 32px 有明确特征，也能区分于通用游戏掌机。",
    },
    "V3": {
        "dir": "V3-shelf-dock",
        "title": "V3 · Shelf Dock Deck",
        "tagline": "Handheld resting on a media shelf / dock base",
        "desc": "掌机置于同宽的媒体层架/底座上（本地媒体库/桌面感）；屏幕与播放三角不变，"
                "整体更有陈列感，但需注意不要被读成电视/显示器。",
    },
}
ORDER = ["V1", "V2", "V3"]

# mark 在 512 坐标系中的内容边界（用于居中/排版/SVG 变换）
MARK_BOUNDS = {
    "V1": (64, 140, 448, 372),
    "V2": (64, 112, 448, 392),
    "V3": (48, 112, 464, 400),
}


def mark_ops(variant):
    """返回 (ops, accents)。ops: ('rrect', (x0,y0,x1,y1,r), 1/0) / ('poly', pts, 1/0)。"""
    if variant == "V1":
        ops = [
            ("rrect", (74, 140, 438, 338, 56), 1),     # 机身
            ("poly", [(354, 140), (450, 140), (450, 236)], 0),  # 机身右上切角
            ("rrect", (64, 244, 180, 372, 52), 1),     # 左握把
            ("rrect", (332, 244, 448, 372, 52), 1),    # 右握把
            ("rrect", (144, 188, 364, 288, 20), 0),    # 屏幕负空间
            ("poly", [(324, 188), (380, 188), (380, 244)], 0),  # 屏幕同向切角
        ]
        accents = [[(228, 200), (228, 276), (304, 238)]]
    elif variant == "V2":
        ops = [
            ("rrect", (74, 164, 438, 358, 56), 1),     # 机身
            ("rrect", (64, 266, 180, 392, 52), 1),     # 左握把
            ("rrect", (332, 266, 448, 392, 52), 1),    # 右握把
            ("rrect", (122, 112, 278, 194, 22), 1),    # 媒体卡凸起
            ("poly", [(252, 106), (290, 106), (290, 144)], 0),  # 媒体卡切角
            ("rrect", (142, 212, 370, 308, 22), 0),    # 屏幕负空间
        ]
        accents = [[(230, 225), (230, 295), (306, 260)]]
    elif variant == "V3":
        ops = [
            ("rrect", (82, 112, 430, 294, 54), 1),     # 机身
            ("rrect", (64, 210, 178, 328, 48), 1),     # 左握把
            ("rrect", (334, 210, 448, 328, 48), 1),    # 右握把
            ("rrect", (48, 344, 464, 400, 26), 1),     # 媒体层架/底座
            ("rrect", (142, 158, 370, 254, 22), 0),    # 屏幕负空间
        ]
        accents = [[(230, 174), (230, 238), (304, 206)]]
    else:
        raise ValueError(variant)
    return ops, accents


# ── 通用绘图工具 ──────────────────────────────────────────────

def draw_ops_mask(size, ops, ss=1):
    """在 L 掩码上绘制 ops（viewBox 512 → size 像素），返回 L 图。"""
    s = size * ss
    m = Image.new("L", (s, s), 0)
    d = ImageDraw.Draw(m)
    k = s / 512.0
    for kind, data, fill in ops:
        val = 255 if fill else 0
        if kind == "rrect":
            x0, y0, x1, y1, r = data
            d.rounded_rectangle([x0 * k, y0 * k, x1 * k, y1 * k],
                                radius=r * k, fill=val)
        elif kind == "poly":
            d.polygon([(x * k, y * k) for x, y in data], fill=val)
    if ss > 1:
        m = m.resize((size, size), Image.LANCZOS)
    return m


def draw_accents_mask(size, accents, ss=1):
    s = size * ss
    m = Image.new("L", (s, s), 0)
    d = ImageDraw.Draw(m)
    k = s / 512.0
    for pts in accents:
        d.polygon([(x * k, y * k) for x, y in pts], fill=255)
    if ss > 1:
        m = m.resize((size, size), Image.LANCZOS)
    return m


_MASTER_CACHE = {}


def mark_master(variant, ink=INK_LIGHT, accent=ACCENT_LIGHT):
    """返回裁剪到 bbox 的高分辨率 RGBA mark（约 1600px 高）。"""
    key = (variant, ink, accent)
    if key in _MASTER_CACHE:
        return _MASTER_CACHE[key]
    ops, accents = mark_ops(variant)
    x0, y0, x1, y1 = MARK_BOUNDS[variant]
    S = 2048
    wm = draw_ops_mask(S, ops, ss=1)
    am = draw_accents_mask(S, accents, ss=1)
    layer = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    ink_l = Image.new("RGBA", (S, S), ink + (255,))
    ink_l.putalpha(wm)
    layer.alpha_composite(ink_l)
    acc_l = Image.new("RGBA", (S, S), accent + (255,))
    acc_l.putalpha(am)
    layer.alpha_composite(acc_l)
    k = S / 512.0
    bbox = (int(math.floor(x0 * k)), int(math.floor(y0 * k)),
            int(math.ceil(x1 * k)), int(math.ceil(y1 * k)))
    cropped = layer.crop(bbox)
    _MASTER_CACHE[key] = cropped
    return cropped


def mark_sized(variant, height, ink=INK_LIGHT, accent=ACCENT_LIGHT):
    m = mark_master(variant, ink, accent)
    w = max(1, int(round(m.width * height / m.height)))
    return m.resize((w, int(round(height))), Image.LANCZOS)


def mark_fit(variant, max_w, max_h, ink=INK_LIGHT, accent=ACCENT_LIGHT):
    m = mark_master(variant, ink, accent)
    k = min(max_w / m.width, max_h / m.height)
    return m.resize((max(1, int(round(m.width * k))),
                     max(1, int(round(m.height * k)))), Image.LANCZOS)


def mark_mask_fit(variant, height):
    """只取 mark alpha 掩码，用于背景水印。"""
    m = mark_master(variant, INK_LIGHT, ACCENT_LIGHT)
    w = max(1, int(round(m.width * height / m.height)))
    return m.getchannel("A").resize((w, int(round(height))), Image.LANCZOS)


def gradient_bg(w, h, c0=BG_DARK, c1=BG_DEEP):
    arr = np.zeros((h, w, 3), dtype=np.float32)
    t = np.linspace(0.0, 1.0, h, dtype=np.float32)
    t = t * t * (3.0 - 2.0 * t)
    for i in range(3):
        arr[:, :, i] = (c0[i] + (c1[i] - c0[i]) * t[:, None])
    return Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), "RGB")


def add_glow(img, cx, cy, rx, ry, color, strength=58, blur=0.24):
    """低分辨率径向光晕（柔和、不产生斜线/圆环）。"""
    w, h = img.size
    scale = 4
    sw, sh = max(32, w // scale), max(32, h // scale)
    mask = Image.new("L", (sw, sh), 0)
    md = ImageDraw.Draw(mask)
    ccx, ccy = cx / scale, cy / scale
    srx, sry = rx / scale, ry / scale
    steps = 32
    for i in range(steps, 0, -1):
        t = i / steps
        val = int(strength * (1.0 - t) ** 1.8)
        md.ellipse([ccx - srx * t, ccy - sry * t,
                    ccx + srx * t, ccy + sry * t], fill=val)
    mask = mask.filter(ImageFilter.GaussianBlur(
        radius=max(4, int(min(sw, sh) * blur))))
    mask = mask.resize((w, h), Image.BILINEAR)
    return Image.composite(Image.new("RGB", (w, h), color), img, mask)


def add_watermark(bg, variant, cx, cy, height, color=(22, 58, 80), opacity=0.30):
    """在深色背景上叠加低对比的大型 mark 剪影（非斜线/圆环装饰）。"""
    alpha = mark_mask_fit(variant, height).point(
        lambda v: int(v * opacity))
    layer = Image.new("RGB", alpha.size, color)
    bg.paste(layer, (int(cx - alpha.width / 2), int(cy - alpha.height / 2)),
             alpha)
    return bg


def dark_bg(variant, w, h, glow_pos=(0.5, 0.46), glow_color=(18, 58, 82),
            glow_rx=0.36, glow_ry=0.55, strength=56,
            wm_center=None, wm_height=None, wm_opacity=0.26):
    img = gradient_bg(w, h)
    if wm_center and wm_height:
        img = add_watermark(img, variant, wm_center[0], wm_center[1],
                            wm_height, (21, 58, 80), wm_opacity)
    img = add_glow(img, w * glow_pos[0], h * glow_pos[1],
                   w * glow_rx, h * glow_ry, glow_color, strength)
    # 轻微暗角（顶部/底部压暗，保证文字可读）
    grad = Image.new("L", (w, 1), 0)
    gd = ImageDraw.Draw(grad)
    for x in range(w):
        t = x / max(1, w - 1)
        v = int(26 * (abs(t - 0.5) * 2.0) ** 1.6)
        gd.point((x, 0), fill=v)
    overlay = Image.new("RGB", (w, h), (4, 7, 10))
    grad_img = grad.resize((w, h))
    img = Image.composite(overlay, img, grad_img)
    return img


# ── 字标系统（矢量字形路径 + 自绘 i/dot） ──────────────────────

_FONT = TTFont(str(FONT_PATH))
_GLYPHS = _FONT.getGlyphSet()
_CMAP = _FONT.getBestCmap()
_USED_CHARS = set("YiufPlayer")
_ADV = {ch: _FONT["hmtx"][_CMAP[ord(ch)]][0] / _FONT["head"].unitsPerEm
        for ch in _USED_CHARS}
_PIL_FONT_CACHE = {}
_PATH_CACHE = {}


def pil_font(size):
    size = int(round(size))
    if size not in _PIL_FONT_CACHE:
        _PIL_FONT_CACHE[size] = ImageFont.truetype(str(FONT_PATH), size)
    return _PIL_FONT_CACHE[size]


def glyph_path(ch, x, baseline, size):
    """返回该字符在最终像素坐标下的 SVG path d（不含 i，i 自绘）。"""
    key = (ch, round(x, 3), round(baseline, 3), size)
    if key in _PATH_CACHE:
        return _PATH_CACHE[key]
    pen = SVGPathPen(_GLYPHS)
    s = size / _FONT["head"].unitsPerEm
    tpen = TransformPen(pen, (s, 0, 0, -s, x, baseline))
    _GLYPHS[_CMAP[ord(ch)]].draw(tpen)
    d = pen.getCommands()
    _PATH_CACHE[key] = d
    return d


def word_advance(word, size, tracking):
    return sum(_ADV[ch] * size for ch in word) + tracking * (len(word) - 1)


def word_bounds(word, size, stroke=0):
    """返回相对基线的 (top, bottom)（y 向下为正）。"""
    top = 0.0
    bottom = 0.0
    f = pil_font(size)
    for ch in word:
        if ch == "i":
            top = min(top, -0.7875 * size - stroke)
            bottom = max(bottom, stroke)
        else:
            bb = f.getbbox(ch, anchor="ls")
            top = min(top, bb[1] - stroke)
            bottom = max(bottom, bb[3] + stroke)
    return top, bottom


def draw_word_pil(draw, word, x, baseline, size, ink, accent, tracking,
                  stroke=0, with_accent=True):
    f = pil_font(size)
    cur = x
    for ch in word:
        adv = _ADV[ch] * size
        if ch == "i":
            cx = cur + adv * 0.5
            if with_accent:
                sw = 0.096 * size
                sh = 0.543 * size
                draw.rounded_rectangle(
                    [cx - sw / 2, baseline - sh, cx + sw / 2, baseline],
                    radius=0.014 * size, fill=ink)
                ds = 0.145 * size
                dcy = baseline - 0.715 * size
                if accent is not None:
                    draw.rounded_rectangle(
                        [cx - ds / 2, dcy - ds / 2, cx + ds / 2, dcy + ds / 2],
                        radius=0.042 * size, fill=accent)
                else:
                    draw.rounded_rectangle(
                        [cx - ds / 2, dcy - ds / 2, cx + ds / 2, dcy + ds / 2],
                        radius=0.042 * size, fill=ink)
            else:
                draw.text((cur, baseline), "i", font=f, fill=ink, anchor="ls",
                          stroke_width=stroke, stroke_fill=ink)
        else:
            draw.text((cur, baseline), ch, font=f, fill=ink, anchor="ls",
                      stroke_width=stroke, stroke_fill=ink)
        cur += adv + tracking
    return cur - tracking


def svg_word(word, x, baseline, size, ink, accent, tracking, stroke=0,
             with_accent=True):
    cur = x
    out = []
    ink_hex = "#%02X%02X%02X" % ink
    acc_hex = "#%02X%02X%02X" % accent
    stroke_attr = ""
    if stroke > 0:
        stroke_attr = (f' stroke="{ink_hex}" stroke-width="{stroke}" '
                       f'stroke-linejoin="round" stroke-linecap="round"')
    for ch in word:
        adv = _ADV[ch] * size
        if ch == "i" and with_accent and accent is not None:
            cx = cur + adv * 0.5
            sw = 0.096 * size
            sh = 0.543 * size
            out.append(
                f'<rect x="{cx - sw/2:.2f}" y="{baseline - sh:.2f}" '
                f'width="{sw:.2f}" height="{sh:.2f}" rx="{0.014*size:.2f}" '
                f'fill="{ink_hex}"/>')
            ds = 0.145 * size
            dcy = baseline - 0.715 * size
            out.append(
                f'<rect x="{cx - ds/2:.2f}" y="{dcy - ds/2:.2f}" '
                f'width="{ds:.2f}" height="{ds:.2f}" rx="{0.042*size:.2f}" '
                f'fill="{acc_hex}"/>')
        else:
            d = glyph_path(ch, cur, baseline, size)
            out.append(f'<path d="{d}" fill="{ink_hex}"{stroke_attr}/>')
        cur += adv + tracking
    return "\n".join(out), cur - tracking


def style_for(yiuf_size):
    """随字号缩放的统一字标参数（整数像素，保证 PIL/SVG 一致）。"""
    yiuf_size = int(round(yiuf_size))
    player_size = max(12, int(round(yiuf_size * 0.74)))
    tracking_big = round(-0.010 * yiuf_size, 2)
    tracking_small = round(0.022 * player_size, 2)
    gap = round(0.18 * yiuf_size, 2)
    stroke = max(1, int(round(0.012 * yiuf_size)))
    return yiuf_size, player_size, tracking_big, tracking_small, gap, stroke


def draw_single_wordmark_pil(draw, x, center_y, yiuf_size, ink, accent,
                             align_center=False):
    ysz, psz, tb, ts, gap, stroke = style_for(yiuf_size)
    w1 = word_advance("Yiuf", ysz, tb)
    w2 = word_advance("Player", psz, ts)
    total = w1 + gap + w2
    if align_center:
        x = x - total / 2.0
    t1, b1 = word_bounds("Yiuf", ysz, stroke)
    t2, b2 = word_bounds("Player", psz, 0)
    top = min(t1, t2)
    bot = max(b1, b2)
    baseline = center_y - (top + bot) / 2.0
    draw_word_pil(draw, "Yiuf", x, baseline, ysz, ink, accent, tb, stroke)
    draw_word_pil(draw, "Player", x + w1 + gap, baseline, psz, ink, accent,
                  ts, 0)
    return total, baseline


def single_wordmark_svg(x, center_y, yiuf_size, ink, accent,
                        align_center=False):
    ysz, psz, tb, ts, gap, stroke = style_for(yiuf_size)
    w1 = word_advance("Yiuf", ysz, tb)
    w2 = word_advance("Player", psz, ts)
    total = w1 + gap + w2
    if align_center:
        x = x - total / 2.0
    t1, b1 = word_bounds("Yiuf", ysz, stroke)
    t2, b2 = word_bounds("Player", psz, 0)
    top = min(t1, t2)
    bot = max(b1, b2)
    baseline = center_y - (top + bot) / 2.0
    s1, _ = svg_word("Yiuf", x, baseline, ysz, ink, accent, tb, stroke)
    s2, _ = svg_word("Player", x + w1 + gap, baseline, psz, ink, accent,
                     ts, 0)
    return s1 + "\n" + s2, total, baseline


def draw_stacked_wordmark_pil(draw, x, center_y, yiuf_size, ink, accent,
                              align="left", line_gap_ratio=0.90):
    ysz, psz, tb, ts, gap, stroke = style_for(yiuf_size)
    w1 = word_advance("Yiuf", ysz, tb)
    w2 = word_advance("Player", psz, ts)
    maxw = max(w1, w2)
    if align == "center":
        x1 = x - w1 / 2.0
        x2 = x - w2 / 2.0
    else:
        x1 = x
        x2 = x
    t1, b1 = word_bounds("Yiuf", ysz, stroke)
    t2, b2 = word_bounds("Player", psz, 0)
    line_gap = ysz * line_gap_ratio
    top = t1
    bot = line_gap + b2
    base1 = center_y - (top + bot) / 2.0
    base2 = base1 + line_gap
    draw_word_pil(draw, "Yiuf", x1, base1, ysz, ink, accent, tb, stroke)
    draw_word_pil(draw, "Player", x2, base2, psz, ink, accent, ts, 0)
    return maxw, base1, base2


def stacked_wordmark_svg(x, center_y, yiuf_size, ink, accent, align="left",
                         line_gap_ratio=0.90):
    ysz, psz, tb, ts, gap, stroke = style_for(yiuf_size)
    w1 = word_advance("Yiuf", ysz, tb)
    w2 = word_advance("Player", psz, ts)
    maxw = max(w1, w2)
    if align == "center":
        x1 = x - w1 / 2.0
        x2 = x - w2 / 2.0
    else:
        x1 = x
        x2 = x
    t1, b1 = word_bounds("Yiuf", ysz, stroke)
    t2, b2 = word_bounds("Player", psz, 0)
    line_gap = ysz * line_gap_ratio
    top = t1
    bot = line_gap + b2
    base1 = center_y - (top + bot) / 2.0
    base2 = base1 + line_gap
    s1, _ = svg_word("Yiuf", x1, base1, ysz, ink, accent, tb, stroke)
    s2, _ = svg_word("Player", x2, base2, psz, ink, accent, ts, 0)
    return s1 + "\n" + s2, maxw


def small_single_wordmark_pil(draw, x, center_y, ink, accent):
    """Small Capsule 专用简化单行字标：Yiuf 稍大略加粗、Player 略小，
    去掉大字号字标中的宽松留白，优先保证 120×45 缩放后仍可读。"""
    ysz = 56
    psz = 50
    tb = -0.7
    ts = 0.6
    gap = 16.0
    stroke = 1
    w1 = word_advance("Yiuf", ysz, tb)
    w2 = word_advance("Player", psz, ts)
    total = w1 + gap + w2
    t1, b1 = word_bounds("Yiuf", ysz, stroke)
    t2, b2 = word_bounds("Player", psz, 0)
    baseline = center_y - (min(t1, t2) + max(b1, b2)) / 2.0
    draw_word_pil(draw, "Yiuf", x, baseline, ysz, ink, accent, tb, stroke)
    draw_word_pil(draw, "Player", x + w1 + gap, baseline, psz, ink, accent,
                  ts, 0)
    return total


# ── SVG mark helpers ──────────────────────────────────────────

def svg_shape(op, fill):
    kind, data, _ = op
    if kind == "rrect":
        x0, y0, x1, y1, r = data
        return (f'<rect x="{x0:.2f}" y="{y0:.2f}" '
                f'width="{x1-x0:.2f}" height="{y1-y0:.2f}" '
                f'rx="{r:.2f}" fill="{fill}"/>')
    pts = " ".join(f"{x:.2f},{y:.2f}" for x, y in data)
    return f'<polygon points="{pts}" fill="{fill}"/>'


def svg_mark_inner(variant, ink, accent, mask_id):
    ops, accents = mark_ops(variant)
    ink_hex = "#%02X%02X%02X" % ink
    acc_hex = "#%02X%02X%02X" % accent
    shapes = [svg_shape(op, "#FFFFFF" if fill else "#000000")
              for op, fill in zip(ops, [o[2] for o in ops])]
    acc = "\n".join(svg_shape(("poly", pts, 1), acc_hex) for pts in accents)
    return (f'<defs><mask id="{mask_id}" maskUnits="userSpaceOnUse" '
            f'x="0" y="0" width="512" height="512">'
            f'<rect x="0" y="0" width="512" height="512" fill="#000000"/>'
            f'{"".join(shapes)}</mask></defs>\n'
            f'<rect x="0" y="0" width="512" height="512" fill="{ink_hex}" '
            f'mask="url(#{mask_id})"/>\n{acc}')


# ── 各素材生成 ────────────────────────────────────────────────

def make_mark_assets(variant, out):
    for name, ink, accent in (("mark", INK_LIGHT, ACCENT_LIGHT),
                              ("mark-dark-ink", INK_DARK, ACCENT_DARK)):
        # 1024 透明 PNG：mark 居中，留约 9% 安全边
        m = mark_fit(variant, 1024 * 0.82, 1024 * 0.82, ink, accent)
        canvas = Image.new("RGBA", (1024, 1024), (0, 0, 0, 0))
        canvas.alpha_composite(m, ((1024 - m.width) // 2,
                                   (1024 - m.height) // 2))
        canvas.save(out / f"{name}-1024.png")
        svg = (f'<svg xmlns="http://www.w3.org/2000/svg" '
               f'viewBox="0 0 512 512" width="512" height="512">\n'
               f'<title>Yiuf Player mark ({variant}, {name}) — vector, non-AI</title>\n'
               + svg_mark_inner(variant, ink, accent, f"mask-{variant}")
               + "\n</svg>\n")
        (out / f"{name}.svg").write_text(svg, encoding="utf-8")


def library_logo_layout(variant):
    # 1280×720 透明安全区：内容宽 <= ~75% (960)，高 <= 320
    mark_h = 200
    m = mark_master(variant)
    mark_w = mark_h * m.width / m.height
    gap = 42
    # 先以基准字号求宽，必要时整体缩放
    base_yiuf = 140
    for scale in [1.0, 0.96, 0.92, 0.88, 0.84]:
        ysz = int(round(base_yiuf * scale))
        _, psz, tb, ts, wgap, stroke = style_for(ysz)
        w1 = word_advance("Yiuf", ysz, tb)
        w2 = word_advance("Player", psz, ts)
        ww = w1 + wgap + w2
        mh = mark_h * scale
        mw = mh * m.width / m.height
        total = mw + gap * scale + ww
        if total <= 1280 * 0.78:
            break
    cy = 360
    x0 = (1280 - total) / 2.0
    mark_cx = x0 + mw / 2.0
    text_x = x0 + mw + gap * scale
    return {
        "scale": scale, "mark_h": mh, "mark_w": mw, "mark_cx": mark_cx,
        "cy": cy, "text_x": text_x, "x0": x0, "total": total,
        "ysz": ysz, "psz": psz, "tb": tb, "ts": ts, "wgap": wgap,
        "stroke": stroke,
    }


def make_library_logo(variant, out):
    lay = library_logo_layout(variant)
    for name, ink, accent, bg in (
            ("library-logo", INK_LIGHT, ACCENT_LIGHT, None),
            ("library-logo-dark-ink", INK_DARK, ACCENT_DARK, "light")):
        # PNG
        canvas = Image.new("RGBA", (1280, 720), (0, 0, 0, 0))
        m = mark_sized(variant, lay["mark_h"], ink, accent)
        canvas.alpha_composite(m, (int(round(lay["mark_cx"] - m.width / 2)),
                                   int(round(lay["cy"] - m.height / 2))))
        d = ImageDraw.Draw(canvas)
        draw_single_wordmark_pil(d, lay["text_x"], lay["cy"],
                                 lay["ysz"], ink, accent)
        canvas.save(out / f"{name}.png")
        # SVG
        mimg = mark_master(variant, ink, accent)
        bx0, by0, bx1, by1 = MARK_BOUNDS[variant]
        s = lay["mark_h"] / (by1 - by0)
        # mark local coords (pre-translated by -bx0/-by0) → place center at mark_cx/cy
        bw, bh = bx1 - bx0, by1 - by0
        ttx = lay["mark_cx"] - (bw / 2.0) * s
        tty = lay["cy"] - (bh / 2.0) * s
        mark_svg = svg_mark_inner(variant, ink, accent, f"mask-{name}")
        word_svg, _, _ = single_wordmark_svg(
            lay["text_x"], lay["cy"], lay["ysz"], ink, accent)
        svg = (f'<svg xmlns="http://www.w3.org/2000/svg" '
               f'viewBox="0 0 1280 720" width="1280" height="720">\n'
               f'<title>Yiuf Player Library Logo ({variant}, {name}) — vector, non-AI</title>\n'
               f'<g transform="translate({ttx:.2f},{tty:.2f}) scale({s:.6f}) '
               f'translate({-bx0:.2f},{-by0:.2f})">\n{mark_svg}\n</g>\n'
               f'{word_svg}\n</svg>\n')
        (out / f"{name}.svg").write_text(svg, encoding="utf-8")
        if bg == "light":
            # 仅用于预览/浅底检查的合成图（不替代透明 PNG）
            prev = Image.new("RGB", (1280, 720), (244, 246, 248))
            prev.paste(canvas, (0, 0), canvas)
            prev.save(out / "library-logo-on-light-preview.png")


def make_app_icon(variant, out):
    S = 2048
    bg = dark_bg(variant, S, S, glow_pos=(0.5, 0.44),
                 glow_color=(17, 55, 80), glow_rx=0.42, glow_ry=0.48,
                 strength=66)
    bg = add_glow(bg, S * 0.5, S * 0.45, S * 0.34, S * 0.32,
                  (20, 66, 94), 34)
    m = mark_fit(variant, S * 0.88, S * 0.68)
    bg_rgba = bg.convert("RGBA")
    bg_rgba.alpha_composite(m, ((S - m.width) // 2, (S - m.height) // 2))
    icon = bg_rgba.convert("RGB")
    icon.resize((1024, 1024), Image.LANCZOS).save(out / "app-icon-1024.png")
    icon.resize((184, 184), Image.LANCZOS).save(
        out / "app-icon-184.jpg", "JPEG", quality=95, subsampling=0)
    # SVG app icon
    ops, accents = mark_ops(variant)
    bx0, by0, bx1, by1 = MARK_BOUNDS[variant]
    bw, bh = bx1 - bx0, by1 - by0
    scale = min(S * 0.88 / bw, S * 0.68 / bh) * 1024.0 / S
    mw = bw * scale
    mh = bh * scale
    tx = 512 - (bw / 2.0) * scale
    ty = 512 - (bh / 2.0) * scale
    mark_svg = svg_mark_inner(variant, INK_LIGHT, ACCENT_LIGHT, "mask-icon")
    svg = f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1024 1024" width="1024" height="1024">
<title>Yiuf Player App Icon ({variant}) — vector, non-AI</title>
<defs>
  <linearGradient id="bg" x1="0" y1="0" x2="0" y2="1">
    <stop offset="0" stop-color="#090C11"/><stop offset="1" stop-color="#0C1925"/>
  </linearGradient>
  <radialGradient id="glow" cx="0.5" cy="0.44" r="0.55">
    <stop offset="0" stop-color="#16425A" stop-opacity="0.62"/>
    <stop offset="0.55" stop-color="#16425A" stop-opacity="0.22"/>
    <stop offset="1" stop-color="#16425A" stop-opacity="0"/>
  </radialGradient>
</defs>
<rect width="1024" height="1024" fill="url(#bg)"/>
<rect width="1024" height="1024" fill="url(#glow)"/>
<g transform="translate({tx:.2f},{ty:.2f}) scale({scale:.6f}) translate({-bx0:.2f},{-by0:.2f})">
{mark_svg}
</g>
</svg>
'''
    (out / "app-icon.svg").write_text(svg, encoding="utf-8")


def make_shortcut_icon(variant, out):
    S = 1024
    bg = dark_bg(variant, S, S, glow_pos=(0.5, 0.42),
                 glow_color=(17, 55, 80), glow_rx=0.40, glow_ry=0.44,
                 strength=62)
    m = mark_fit(variant, S * 0.80, S * 0.60)
    bg_rgba = bg.convert("RGBA")
    bg_rgba.alpha_composite(m, ((S - m.width) // 2, (S - m.height) // 2))
    # 圆角方形 tile，tile 外透明
    mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle(
        [0, 0, S - 1, S - 1], radius=int(S * 0.22), fill=255)
    tile = bg_rgba.copy()
    tile.putalpha(mask)
    tile.resize((256, 256), Image.LANCZOS).save(
        out / "shortcut-icon-256.png")


def make_header_capsule(variant, out):
    W, H = 920, 430
    bg = dark_bg(variant, W, H, glow_pos=(0.30, 0.48),
                 glow_color=(18, 58, 82), glow_rx=0.38, glow_ry=0.62,
                 strength=62)
    bg = add_glow(bg, W * 0.72, H * 0.55, W * 0.30, H * 0.50,
                  (16, 48, 70), 26)
    # 横向锁定：mark 左 + 字标右；整体光学居中
    ysz = 112
    ysz, psz, tb, ts, wgap, stroke = style_for(ysz)
    w1 = word_advance("Yiuf", ysz, tb)
    w2 = word_advance("Player", psz, ts)
    ww = w1 + wgap + w2
    mh = 172
    m = mark_master(variant)
    mw = mh * m.width / m.height
    gap = 38
    total = mw + gap + ww
    if total > W * 0.86:
        k = (W * 0.86) / total
        mh *= k
        ysz = max(40, int(round(ysz * k)))
        ysz, psz, tb, ts, wgap, stroke = style_for(ysz)
        w1 = word_advance("Yiuf", ysz, tb)
        w2 = word_advance("Player", psz, ts)
        ww = w1 + wgap + w2
        mw = mh * m.width / m.height
        total = mw + gap * k + ww
    gap *= (mh / 172.0) if (mh / 172.0) < 1 else 1
    x0 = (W - total) / 2.0
    cy = H * 0.50
    mark = mark_sized(variant, mh)
    bg_rgba = bg.convert("RGBA")
    bg_rgba.alpha_composite(mark, (int(round(x0)), int(round(cy - mh / 2))))
    d = ImageDraw.Draw(bg_rgba)
    draw_single_wordmark_pil(d, x0 + mw + gap, cy, ysz, INK_LIGHT,
                             ACCENT_LIGHT)
    bg_rgba.convert("RGB").save(out / "header-capsule.png")
    bg_rgba.convert("RGB").save(out / "library-header.png")


def make_small_capsule(variant, out):
    W, H = 462, 174
    bg = gradient_bg(W, H, (9, 12, 17), (12, 26, 39))
    bg = add_glow(bg, W * 0.25, H * 0.5, W * 0.45, H * 0.85,
                  (18, 58, 82), 54)
    # 简化布局：mark 左 + 单行 Yiuf Player，无背景装饰/水印
    mh = 82
    m = mark_sized(variant, mh)
    # 计算简化字标宽度
    ysz, psz, tb, ts, gapw, stroke = 56, 50, -0.7, 0.6, 16.0, 1
    w1 = word_advance("Yiuf", ysz, tb)
    w2 = word_advance("Player", psz, ts)
    ww = w1 + gapw + w2
    gap = 20
    total = m.width + gap + ww
    if total > W - 56:
        k = (W - 56) / total
        mh *= k
        m = mark_sized(variant, mh)
        total = m.width + gap + ww
    x0 = (W - total) / 2.0
    cy = H * 0.52
    bg_rgba = bg.convert("RGBA")
    bg_rgba.alpha_composite(m, (int(round(x0)), int(round(cy - m.height / 2))))
    d = ImageDraw.Draw(bg_rgba)
    small_single_wordmark_pil(d, x0 + m.width + gap, cy, INK_LIGHT, ACCENT_LIGHT)
    img = bg_rgba.convert("RGB")
    img.save(out / "small-capsule.png")
    # 仅预览：Steam 自动缩小版的尺寸检查
    img.resize((120, 45), Image.LANCZOS).save(out / "small-capsule-120x45-preview.png")
    img.resize((184, 69), Image.LANCZOS).save(out / "small-capsule-184x69-preview.png")


def make_main_capsule(variant, out):
    W, H = 1232, 706
    bg = dark_bg(variant, W, H, glow_pos=(0.32, 0.48),
                 glow_color=(18, 58, 82), glow_rx=0.38, glow_ry=0.62,
                 strength=62)
    bg = add_glow(bg, W * 0.76, H * 0.52, W * 0.32, H * 0.55,
                  (16, 48, 70), 28)
    # 左 mark + 右侧上下堆叠字标（与 header 单行区分）
    ysz = 158
    ysz, psz, tb, ts, wgap, stroke = style_for(ysz)
    w1 = word_advance("Yiuf", ysz, tb)
    w2 = word_advance("Player", psz, ts)
    tw = max(w1, w2)
    mh = 330
    m = mark_master(variant)
    mw = mh * m.width / m.height
    gap = 54
    total = mw + gap + tw
    if total > W * 0.84:
        k = (W * 0.84) / total
        mh *= k
        ysz = max(48, int(round(ysz * k)))
        ysz, psz, tb, ts, wgap, stroke = style_for(ysz)
        w1 = word_advance("Yiuf", ysz, tb)
        w2 = word_advance("Player", psz, ts)
        tw = max(w1, w2)
        mw = mh * m.width / m.height
        total = mw + gap * k + tw
    x0 = (W - total) / 2.0
    cy = H * 0.50
    mark = mark_sized(variant, mh)
    bg_rgba = bg.convert("RGBA")
    bg_rgba.alpha_composite(mark, (int(round(x0)), int(round(cy - mh / 2))))
    d = ImageDraw.Draw(bg_rgba)
    draw_stacked_wordmark_pil(d, x0 + mw + gap, cy, ysz, INK_LIGHT,
                              ACCENT_LIGHT, align="left")
    bg_rgba.convert("RGB").save(out / "main-capsule.png")


def make_vertical_capsule(variant, out):
    W, H = 748, 896
    bg = dark_bg(variant, W, H, glow_pos=(0.50, 0.36),
                 glow_color=(18, 58, 82), glow_rx=0.44, glow_ry=0.48,
                 strength=64)
    mh = 316
    m = mark_sized(variant, mh)
    bg_rgba = bg.convert("RGBA")
    bg_rgba.alpha_composite(m, ((W - m.width) // 2, int(H * 0.33 - m.height / 2)))
    d = ImageDraw.Draw(bg_rgba)
    draw_stacked_wordmark_pil(d, W * 0.5, H * 0.70, 132, INK_LIGHT,
                              ACCENT_LIGHT, align="center")
    bg_rgba.convert("RGB").save(out / "vertical-capsule.png")


def make_library_capsule(variant, out):
    W, H = 600, 900
    bg = dark_bg(variant, W, H, glow_pos=(0.34, 0.26),
                 glow_color=(18, 58, 82), glow_rx=0.46, glow_ry=0.46,
                 strength=62)
    bg = add_glow(bg, W * 0.78, H * 0.65, W * 0.42, H * 0.40,
                  (16, 48, 70), 24)
    # 左侧海报式构图：mark 左上，字标左下（与 vertical 居中区分）
    mh = 236
    m = mark_sized(variant, mh)
    left = 76
    if m.width > W - left * 2:
        mh *= (W - left * 2) / m.width
        m = mark_sized(variant, mh)
    bg_rgba = bg.convert("RGBA")
    bg_rgba.alpha_composite(m, (left, int(H * 0.21 - m.height / 2)))
    d = ImageDraw.Draw(bg_rgba)
    draw_stacked_wordmark_pil(d, left, H * 0.68, 116, INK_LIGHT,
                              ACCENT_LIGHT, align="left")
    bg_rgba.convert("RGB").save(out / "library-capsule.png")


def make_library_hero(variant, out):
    W, H = 3840, 1240
    bg = gradient_bg(W, H, (9, 12, 17), (11, 24, 36))
    # 巨型低对比 mark 剪影铺满画面，让 hero 有体量而不空洞（无文字）
    bg = add_watermark(bg, variant, W * 0.5, H * 0.5, H * 0.94,
                       (20, 58, 82), 0.30)
    bg = add_glow(bg, W * 0.5, H * 0.5, W * 0.30, H * 0.62,
                  (18, 62, 90), 60)
    bg = add_glow(bg, W * 0.5, H * 0.5, W * 0.15, H * 0.36,
                  (30, 86, 118), 36)
    # 前景清晰 mark：高度 368 < 安全区 380，宽度也 < 860
    m = mark_fit(variant, 840, 372, INK_LIGHT, ACCENT_LIGHT)
    bg_rgba = bg.convert("RGBA")
    # 前景 mark 下方柔和暗影光晕，增强层次（无文字）
    shadow = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    sd = ImageDraw.Draw(shadow)
    cx, cy = W // 2, H // 2
    rx, ry = m.width * 0.62, m.height * 0.62
    for i in range(20, 0, -1):
        t = i / 20
        a = int(70 * (1 - t) ** 2)
        sd.ellipse([cx - rx * t, cy - ry * t, cx + rx * t, cy + ry * t],
                   fill=(4, 8, 12, a))
    shadow = shadow.filter(ImageFilter.GaussianBlur(radius=28))
    bg_rgba = Image.alpha_composite(bg_rgba, shadow)
    bg_rgba.alpha_composite(m, ((W - m.width) // 2, (H - m.height) // 2))
    bg_rgba.convert("RGB").save(out / "library-hero.png")


def make_page_background(variant, out):
    W, H = 1438, 810
    bg = gradient_bg(W, H, (9, 12, 17), (11, 23, 34))
    bg = add_watermark(bg, variant, W * 0.72, H * 0.48, H * 1.05,
                       (18, 50, 72), 0.13)
    bg = add_glow(bg, W * 0.70, H * 0.42, W * 0.36, H * 0.55,
                  (18, 58, 82), 42)
    bg.save(out / "page-background.png")


def make_previews(variant, out, meta):
    # 由调用方后续统一生成汇总 sheets；这里保留单变体可视化在 make_all 内实现
    return


def make_preview_sheet(variant, out, title, tagline):
    W, H = 1800, 2070
    sheet = Image.new("RGB", (W, H), (17, 21, 27))
    d = ImageDraw.Draw(sheet)
    f_title = pil_font(32)
    f_sub = pil_font(18)
    f_lbl = pil_font(17)
    f_small = pil_font(14)
    d.text((40, 26), title, font=f_title, fill=(242, 245, 247))
    d.text((40, 68), tagline, font=f_sub, fill=(160, 175, 190))
    d.text((40, 96), "Vector / programmatic redraw — NOT AI-generated. Proposal only; production assets unchanged.",
           font=f_small, fill=(130, 148, 164))

    def put(path, box, bg=None, label=None, contain=True):
        x, y, bw, bh = box
        im = Image.open(path)
        if im.mode == "RGBA":
            base = Image.new("RGB", (bw, bh), bg or (9, 12, 17))
            k = min(bw / im.width, bh / im.height) if contain else 1.0
            rw, rh = max(1, int(im.width * k)), max(1, int(im.height * k))
            out_im = im.resize((rw, rh), Image.LANCZOS)
            base.paste(out_im, ((bw - rw) // 2, (bh - rh) // 2), out_im)
            sheet.paste(base, (x, y))
        else:
            k = min(bw / im.width, bh / im.height) if contain else 1.0
            rw, rh = max(1, int(im.width * k)), max(1, int(im.height * k))
            sheet.paste(im.resize((rw, rh), Image.LANCZOS), (x, y))
        if label:
            d.text((x, y + bh + 8), label, font=f_lbl, fill=(205, 216, 228))

    # Row 1: library logo dark/light
    put(out / "library-logo.png", (40, 140, 850, 478),
        bg=(9, 12, 17),
        label="Library Logo 1280×720 (transparent, white/ice — for dark UI)")
    put(out / "library-logo-dark-ink.png", (910, 140, 850, 478),
        bg=(244, 246, 248),
        label="Library Logo 1280×720 (transparent, dark ink — for light UI)")

    # Row 2: mark + app icon + small sizes (dark and light)
    put(out / "mark-1024.png", (40, 690, 180, 180), bg=(9, 12, 17),
        label="Mark on dark")
    put(out / "mark-dark-ink-1024.png", (250, 690, 180, 180),
        bg=(244, 246, 248), label="Mark on light")
    put(out / "app-icon-1024.png", (470, 690, 184, 184),
        label="App Icon 184×184 JPG")
    ic = Image.open(out / "app-icon-1024.png").convert("RGB")
    sx = 700
    d.text((sx, 670), "App icon sizes 32 / 48 / 64 / 128 / 184 px (dark bg)",
           font=f_lbl, fill=(205, 216, 228))
    for sz in (32, 48, 64, 128, 184):
        tile = Image.new("RGB", (sz, sz), (9, 12, 17))
        tile.paste(ic.resize((sz, sz), Image.LANCZOS), (0, 0))
        sheet.paste(tile, (sx, 700))
        sx += sz + 20
    mk_light = Image.open(out / "mark-dark-ink-1024.png").convert("RGBA")
    sx = 700
    d.text((sx, 950), "Mark sizes 32 / 48 / 64 / 128 / 184 px (light bg, dark-ink variant)",
           font=f_lbl, fill=(205, 216, 228))
    for sz in (32, 48, 64, 128, 184):
        tile = Image.new("RGB", (sz, sz), (244, 246, 248))
        m = mk_light.resize((sz, sz), Image.LANCZOS)
        tile.paste(m, (0, 0), m)
        sheet.paste(tile, (sx, 980))
        sx += sz + 20

    # Row 3: header capsule + small capsule + auto-downscale previews
    put(out / "header-capsule.png", (40, 1160, 660, 308),
        label="Header Capsule 920×430 (also Library Header)")
    put(out / "small-capsule.png", (740, 1160, 462, 174),
        label="Small Capsule 462×174 (simplified single-line lockup)")
    put(out / "small-capsule-184x69-preview.png", (740, 1395, 184, 69),
        label="184×69 preview")
    put(out / "small-capsule-120x45-preview.png", (960, 1395, 120, 45),
        label="120×45 preview", contain=False)
    small120 = Image.open(out / "small-capsule-120x45-preview.png").convert("RGB")
    z = small120.resize((360, 135), Image.NEAREST)
    sheet.paste(z, (1140, 1370))
    d.text((1140, 1513), "120×45 @3× nearest view", font=f_small,
           fill=(150, 168, 184))

    # Row 4: main, vertical, library capsule, hero, light preview
    put(out / "main-capsule.png", (40, 1580, 560, 321),
        label="Main Capsule 1232×706 (mark left + stacked wordmark)")
    put(out / "vertical-capsule.png", (640, 1580, 260, 311),
        label="Vertical Capsule 748×896")
    put(out / "library-capsule.png", (940, 1580, 214, 321),
        label="Library Capsule 600×900")
    put(out / "library-hero.png", (1200, 1580, 560, 181),
        label="Library Hero 3840×1240 (text-free)")
    put(out / "library-logo-on-light-preview.png", (1200, 1830, 330, 186),
        label="Library Logo on light (dark-ink preview)")
    sheet.save(out / "preview-sheet.png")


def make_comparison_sheet(root):
    W, H = 2200, 2320
    sheet = Image.new("RGB", (W, H), (17, 21, 27))
    d = ImageDraw.Draw(sheet)
    f_title = pil_font(34)
    f_lbl = pil_font(18)
    f_small = pil_font(14)
    d.text((36, 24), "Yiuf Player — Optimized logo variants V1 / V2 / V3 (original concept preserved)",
           font=f_title, fill=(242, 245, 247))
    d.text((36, 68), "Vector / programmatic redraw (non-AI). Production assets untouched. All previews below are candidate proposals for owner selection.",
           font=f_small, fill=(160, 175, 190))
    row_h = 740
    y = 110
    for idx, v in enumerate(ORDER):
        meta = VARIANTS[v]
        out = root / meta["dir"]
        d.rectangle([24, y - 8, W - 24, y + row_h - 12], fill=(23, 29, 37))
        d.text((44, y + 8), meta["title"], font=pil_font(28), fill=(242, 245, 247))
        d.text((44, y + 44), meta["tagline"], font=f_small, fill=(158, 174, 190))
        # mark
        m = Image.open(out / "mark-1024.png").convert("RGBA")
        tile = Image.new("RGB", (160, 160), (9, 12, 17))
        mm = m.resize((140, 140), Image.LANCZOS)
        tile.paste(mm, (10, 10), mm)
        sheet.paste(tile, (48, y + 86))
        d.text((48, y + 254), "mark", font=f_small, fill=(150, 168, 184))
        # icon + sizes
        ic = Image.open(out / "app-icon-1024.png").convert("RGB")
        sheet.paste(ic.resize((132, 132), Image.LANCZOS), (230, y + 92))
        d.text((230, y + 232), "app icon 184 JPG", font=f_small, fill=(150, 168, 184))
        sx = 230
        for sz in (32, 48, 64, 128):
            sheet.paste(ic.resize((sz, sz), Image.LANCZOS), (sx, y + 280))
            sx += sz + 14
        # library logo dark + light
        for col, fname, bg, label in (
                (0, "library-logo.png", (9, 12, 17), "library logo (dark UI)"),
                (1, "library-logo-dark-ink.png", (244, 246, 248), "library logo (light UI)")):
            lg = Image.open(out / fname).convert("RGBA")
            bgim = Image.new("RGB", (450, 253), bg)
            lgr = lg.resize((450, 253), Image.LANCZOS)
            bgim.paste(lgr, (0, 0), lgr)
            px = 420 + col * 470
            sheet.paste(bgim, (px, y + 92))
            d.text((px, y + 352), label, font=f_small, fill=(150, 168, 184))
        # header & small
        hd = Image.open(out / "header-capsule.png")
        sheet.paste(hd.resize((360, 168), Image.LANCZOS), (1400, y + 92))
        d.text((1400, y + 268), "header capsule", font=f_small, fill=(150, 168, 184))
        sm = Image.open(out / "small-capsule.png")
        sheet.paste(sm.resize((270, 102), Image.LANCZOS), (1790, y + 92))
        d.text((1790, y + 202), "small capsule", font=f_small, fill=(150, 168, 184))
        s184 = Image.open(out / "small-capsule-184x69-preview.png")
        sheet.paste(s184, (1790, y + 236))
        s120 = Image.open(out / "small-capsule-120x45-preview.png")
        sheet.paste(s120, (1990, y + 236))
        d.text((1790, y + 314), "184×69 / 120×45 previews", font=f_small, fill=(150, 168, 184))
        # second row: main, vertical, library capsule, hero
        mn = Image.open(out / "main-capsule.png")
        sheet.paste(mn.resize((400, 229), Image.LANCZOS), (48, y + 390))
        d.text((48, y + 626), "main capsule", font=f_small, fill=(150, 168, 184))
        vc = Image.open(out / "vertical-capsule.png")
        sheet.paste(vc.resize((170, 204), Image.LANCZOS), (480, y + 390))
        d.text((480, y + 604), "vertical", font=f_small, fill=(150, 168, 184))
        lc = Image.open(out / "library-capsule.png")
        sheet.paste(lc.resize((140, 210), Image.LANCZOS), (680, y + 390))
        d.text((680, y + 612), "library capsule", font=f_small, fill=(150, 168, 184))
        hero = Image.open(out / "library-hero.png")
        sheet.paste(hero.resize((420, 136), Image.LANCZOS), (860, y + 420))
        d.text((860, y + 566), "library hero (text-free)", font=f_small, fill=(150, 168, 184))
        # description
        # wrap desc roughly at 50 chars per line for 2-3 lines by manual chunks
        desc = meta["desc"]
        lines = []
        cur = ""
        for ch in desc:
            cur += ch
            if len(cur) >= 56:
                lines.append(cur)
                cur = ""
        if cur:
            lines.append(cur)
        for li, ln in enumerate(lines[:3]):
            d.text((1400, y + 370 + li * 26), ln, font=f_small, fill=(190, 203, 215))
        y += row_h
    sheet.save(root / "comparison-sheet.png")


def main():
    OUT_ROOT.mkdir(parents=True, exist_ok=True)
    # 清理旧输出（仅限本目录内部，确保可重复生成；不触碰生产目录）
    for child in OUT_ROOT.iterdir():
        if child.is_dir():
            import shutil
            shutil.rmtree(child)
        elif child.name in ("comparison-sheet.png", "README.md"):
            pass
    for v in ORDER:
        meta = VARIANTS[v]
        out = OUT_ROOT / meta["dir"]
        out.mkdir(parents=True, exist_ok=True)
        make_mark_assets(v, out)
        make_library_logo(v, out)
        make_app_icon(v, out)
        make_shortcut_icon(v, out)
        make_header_capsule(v, out)
        make_small_capsule(v, out)
        make_main_capsule(v, out)
        make_vertical_capsule(v, out)
        make_library_capsule(v, out)
        make_library_hero(v, out)
        make_page_background(v, out)
        make_preview_sheet(v, out, meta["title"], meta["tagline"])
        print(f"✓ {v} {meta['dir']}")
    make_comparison_sheet(OUT_ROOT)
    print(f"✓ comparison-sheet.png\n输出目录: {OUT_ROOT}")


if __name__ == "__main__":
    main()
