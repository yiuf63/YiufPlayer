#!/usr/bin/env python3
"""生成 Steam 商店宣传图。

为什么用脚本生成而不是用图像模型：
    宣传图需要**精确的尺寸、精确的 logo、精确的字体**。Valve 对每种
    胶囊图有固定像素要求，且明确要求「宣传图需包含清楚易读的产品
    名称或标志」。用生成模型做这件事会得到尺寸不准、logo 变形、
    文字拼错的图 —— 那是审核退回的常见原因。

    logo 的几何定义在 resources/icon/logo.svg 里，只有 6 个图元，
    用 PIL 按比例重绘既准确又可复现。

用法：
    python3 scripts/gen_store_assets.py [输出目录]
    默认输出到 docs/store-assets/capsules/

依赖：Pillow
"""

import os
import sys

from PIL import Image, ImageDraw, ImageFilter, ImageFont

# ── 品牌参数（与 resources/icon/logo.svg、src/ui/design.cpp 一致）──
BG_DARK = (11, 14, 19)         # palette.bg (#0B0E13)
BG_PANEL = (18, 23, 31)        # palette.surface (#12171F)
ICE = (111, 199, 255)          # palette.accent (#6FC7FF)
INK = (244, 247, 250)          # palette.text (#F4F7FA)
DIM = (178, 191, 205)          # palette.textDim (#B2BFCD)

# logo 在 512 画布上的原始坐标（来自 logo.svg）
LOGO_BODY = (96, 170, 320, 150, 56)      # x, y, w, h, r
LOGO_GRIP_L = (92, 248, 104, 104, 44)
LOGO_GRIP_R = (316, 248, 104, 104, 44)
LOGO_SCREEN = (150, 196, 212, 98, 14)
LOGO_TRI = ((220, 202), (220, 288), (294, 245))

FONT_BOLD = "/System/Library/Fonts/HelveticaNeue.ttc"
FONT_REG = "/System/Library/Fonts/HelveticaNeue.ttc"


def font(size, bold=False):
    idx = 1 if bold else 0
    try:
        return ImageFont.truetype(FONT_BOLD, size, index=idx)
    except Exception:
        return ImageFont.load_default()


def draw_logo(img, cx, cy, size, ink=None, accent=None):
    """在 (cx, cy) 处居中画一个 size×size 的 logo。

    「屏幕」是**真正的负空间**（不是填一块深色）。
    logo.svg 的注释写着「屏幕 —— 用背景色挖空，负空间即屏幕」，
    但在渐变背景上填固定色会露馅：第一版把屏幕填成 palette.surface，
    在胶囊图上看起来就是一块黑屏，像图片加载失败。

    做法：先用遮罩画出「机身 + 握把」，再从遮罩里**抠掉**屏幕区域，
    最后把色料透过遮罩贴上去。这样背景渐变会自然透出屏幕。

    用 4x 超采样再缩小，否则 PIL 的 rounded_rectangle 边缘锯齿明显。
    """
    ink = ink or INK
    accent = accent or ICE
    ss = 4
    big = size * ss
    s = big / 512.0

    def box(spec):
        x, y, w, h, r = spec
        return [x * s, y * s, (x + w) * s, (y + h) * s], r * s

    # 1) 遮罩：机身 + 两侧握把
    mask = Image.new("L", (big, big), 0)
    md = ImageDraw.Draw(mask)
    for spec in (LOGO_BODY, LOGO_GRIP_L, LOGO_GRIP_R):
        xy, r = box(spec)
        md.rounded_rectangle(xy, radius=r, fill=255)
    # 2) 从遮罩里抠掉屏幕（真正的负空间）
    xy, r = box(LOGO_SCREEN)
    md.rounded_rectangle(xy, radius=r, fill=0)

    mask = mask.resize((size, size), Image.LANCZOS)

    # 3) 色料透过遮罩
    layer = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    layer.paste(Image.new("RGBA", (size, size), ink + (255,)), (0, 0), mask)

    # 4) 播放三角画在屏幕中央（单独一层，也有抗锯齿）
    tri = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    td = ImageDraw.Draw(tri)
    td.polygon([(px * s, py * s) for px, py in LOGO_TRI], fill=accent + (255,))
    tri = tri.resize((size, size), Image.LANCZOS)

    img.paste(tri, (int(cx - size / 2), int(cy - size / 2)), tri)
    img.paste(layer, (int(cx - size / 2), int(cy - size / 2)), layer)


def bg_gradient(img, c0=BG_DARK, c1=BG_PANEL):
    """竖向渐变底。"""
    w, h = img.size
    d = ImageDraw.Draw(img)
    for y in range(h):
        t = y / max(1, h - 1)
        col = tuple(int(c0[i] + (c1[i] - c0[i]) * t) for i in range(3))
        d.line([(0, y), (w, y)], fill=col)


def make_capsule(w, h, out, title=None, title_size=None, logo_size=None):
    img = Image.new("RGB", (w, h), BG_DARK)
    bg_gradient(img)

    logo_size = logo_size or int(min(w, h) * 0.46)
    if title:
        lines = title.split("\n")
        draw_logo(img, w / 2, h * 0.38, logo_size)
        d = ImageDraw.Draw(img)
        f = font(title_size or int(h * 0.20), bold=True)
        # 逐行画 —— PIL 的 draw.text 不处理 \n，多行必须自己拆
        line_h = int((title_size or int(h * 0.20)) * 1.18)
        y = h * 0.68 - line_h * (len(lines) - 1) / 2
        for ln in lines:
            bbox = d.textbbox((0, 0), ln, font=f)
            tw = bbox[2] - bbox[0]
            th = bbox[3] - bbox[1]
            d.text(((w - tw) / 2, y - th / 2), ln, font=f, fill=INK)
            y += line_h
    else:
        # 无文字的纯标志图（小胶囊）：logo 要占更大比例，否则看不清
        draw_logo(img, w / 2, h / 2, logo_size)

    img.save(out, "PNG")
    return out


def make_wide(w, h, out, title="Yiuf Player", sub=""):
    """宽幅（header / library hero / 背景图）：左文右图。"""
    img = Image.new("RGB", (w, h), BG_DARK)
    bg_gradient(img, BG_DARK, (30, 41, 56))

    # 右侧放一个大 logo，左侧放文字
    draw_logo(img, w * 0.78, h * 0.5, int(h * 0.62))

    d = ImageDraw.Draw(img)
    f = font(int(h * 0.17), bold=True)
    d.text((w * 0.07, h * 0.34), title, font=f, fill=INK)
    if sub:
        f2 = font(int(h * 0.075))
        d.text((w * 0.07, h * 0.56), sub, font=f2, fill=DIM)

    img.save(out, "PNG")
    return out


def make_library_hero(out, w=3840, h=1240):
    """库主视觉：**不含任何文字**，关键内容在居中 860×380 安全区内。

    Valve 规范原文："This image cannot include any text."
    安全区会随客户端窗口缩放而不被裁掉，超出部分可能被 crop。

    视觉处理：
    第一版只画了「渐变 + 居中图标」，实测亮度均值 18.7、范围 15~22，
    整张图接近纯色 —— 合规但作为商店首图太空洞。
    这里加两种**不含文字**的层次：
      · 居中径向光晕（把视线引到图标）
      · 细横线纹理（暗示播放进度条，与产品气质一致）
    两者都保持低对比，不喧宾夺主。
    """
    img = Image.new("RGB", (w, h), BG_DARK)
    bg_gradient(img, BG_DARK, (30, 41, 56))

    # ① 径向光晕：中心亮、向外衰减
    halo = Image.new("L", (w, h), 0)
    hd = ImageDraw.Draw(halo)
    cx, cy = w // 2, h // 2
    max_r = int(h * 0.95)
    steps = 60
    for i in range(steps, 0, -1):
        r = int(max_r * i / steps)
        # 越靠中心越亮；上限 46 避免过曝
        v = int(46 * (1.0 - i / steps) ** 1.6)
        hd.ellipse([cx - r, cy - int(r * 0.62),
                    cx + r, cy + int(r * 0.62)], fill=v)
    halo = halo.filter(ImageFilter.GaussianBlur(radius=h * 0.05))
    glow = Image.new("RGB", (w, h), (70, 130, 180))
    img = Image.composite(glow, img, halo.point(lambda v: v))

    # ② 细横线纹理（等距，低对比）
    d = ImageDraw.Draw(img)
    line_color = (30, 41, 56)
    step = max(8, h // 46)
    for y in range(step, h, step):
        d.line([(0, y), (w, y)], fill=line_color, width=1)

    # ③ 图标：小于安全区高度，居中
    draw_logo(img, w * 0.5, h * 0.5, int(380 * 0.8))

    img.save(out, "PNG")
    return out


def make_library_logo(out, w=1280, h=720):
    """库徽标：只含标志文字与图标，**透明背景**。

    Valve 规范：仅含徽标文字（可加图案），透明背景 PNG，
    宽度 1280 和/或高度 720。
    """
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    # 左侧文字
    d = ImageDraw.Draw(img)
    f = font(int(h * 0.17), bold=True)
    d.text((w * 0.07, h * 0.40), "Yiuf", font=f, fill=INK + (255,))
    # 右侧图标（draw_logo 直接画在 RGBA 上，背景保持透明）
    draw_logo(img, w * 0.78, h * 0.5, int(h * 0.42))
    img.save(out, "PNG")
    return out


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else "docs/store-assets/capsules"
    os.makedirs(out_dir, exist_ok=True)
    made = []

    # Valve 的胶囊图规格（官方文档）
    made.append(make_capsule(616, 353, f"{out_dir}/main-capsule.png",
                             "Yiuf Player", int(353 * 0.155), int(353 * 0.46)))
    made.append(make_capsule(460, 215, f"{out_dir}/header-capsule.png",
                             "Yiuf Player", int(215 * 0.155), int(215 * 0.44)))
    # **小宣传图必须有产品名。**
    #
    # Valve 的胶囊图规范：231x87 这张会单独出现在搜索结果、好友动态、
    # 库存列表里，用户看不到别的上下文 —— 只有 logo 的话无法辨认是
    # 哪个产品。（早期版本这里传 None，只画了个居中的大 logo。）
    #
    # 尺寸小，文字不能按比例缩得太小：87px 高的图里给字号 17px，
    # logo 相应缩小并上移，给文字留出位置。
    made.append(make_capsule(231, 87, f"{out_dir}/small-capsule.png",
                             "Yiuf Player", 17, int(87 * 0.42)))
    made.append(make_capsule(374, 448, f"{out_dir}/vertical-capsule.png",
                             "Yiuf\nPlayer", int(448 * 0.105), int(448 * 0.40)))
    # **不得添加营销标语。**
    #
    # Valve 图形素材规则（[Graphical Asset Rules]）原文：
    #   「Content on base graphical asset capsules on Steam is limited to
    #    game artwork, the game name, and any official subtitle.」
    #
    # "Play your own library on a handheld" 是营销标语，不是官方副标题 ——
    # 归入「no other miscellaneous text」。而且实测字号下它会在
    # 810 高的图里与右侧 logo 重叠（截图上明显被图标压住一截）。
    made.append(make_wide(1438, 810, f"{out_dir}/page-background.png",
                          "Yiuf Player"))
    # **库主视觉不得含任何文字。**
    #
    # Valve 官方原文（[库资产]）：
    #   "This image cannot include any text. At the center of the template
    #    is a 'safe area' of 860px x 380px. This area will remain uncropped
    #    across scaling and resizing of the Steam client window."
    #
    # 原来这里传了 "Yiuf Player" —— 违规。改成纯图形，关键内容
    # （播放器图标）落在居中 860×380 安全区内。
    made.append(make_library_hero(f"{out_dir}/library-hero.png"))
    # **库徽标必须输出透明背景（RGBA）。**
    #
    # Valve 库资产文档：「PNG 图片应具有透明背景」—— 它会被叠加在
    # 库主页图片之上。原来走 make_wide 生成的是不透明深色底，
    # 上传后会显示成一块突兀的深色方块。
    made.append(make_library_logo(f"{out_dir}/library-logo.png"))
    # 600×900 竖版库图
    made.append(make_capsule(600, 900, f"{out_dir}/library-capsule.png",
                             "Yiuf\nPlayer", int(900 * 0.075), int(900 * 0.34)))

    for p in made:
        im = Image.open(p)
        print(f"  {os.path.basename(p):26s} {im.size[0]}x{im.size[1]}")


if __name__ == "__main__":
    main()
