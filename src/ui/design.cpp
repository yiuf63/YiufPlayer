#include <string>
#include "ui/design.hpp"
#include "utils/resource_locator.hpp"

#include <filesystem>

#include <algorithm>
#include <cmath>
#include <vector>

#ifndef TESTING_WITHOUT_BOREALIS
#include <borealis/core/application.hpp>
#endif

#include "theme/muvik_theme.hpp"

namespace muvik::ui {

namespace {

// NVGcolor 的四个分量都是 0..1 的 float，不能直接塞 0..255 的整数，
// 否则 0x18 会变成 18.0f（远超 1.0），颜色全部溢出成纯白。
constexpr NVGcolor c8(unsigned r, unsigned g, unsigned b, float a = 1.0f) {
    return NVGcolor{{{r / 255.0f, g / 255.0f, b / 255.0f, a}}};
}

// 标准深色：中性偏冷的三级表面。
// 之前用的是 #14161A 背景 + #1D1F26 侧栏，两者只差 3 个灰阶，
// 在掌机小屏上几乎看不出分层，于是整页像「一片黑 + 一堆文字」。
// 「影院蓝」色板 —— 取自设计交接稿
// docs/handoff/2026-11-27-handheld-library/reference/cinema-blue.html
//
// 之前的调色板是中性的（#0F1114 / #181B20 …），蓝-红通道差只有约 0.6，
// 实拍统计下来基本等于灰。设计稿是明确的深蓝：同名槽位的 b-r 差在 22~51。
// 两者不是「同一套色微调」，是两套东西 —— 换成这组之后才有影院感。
//
// 设计稿的变量与这里的对应：
//   --bg      #152431  → surface
//   --panel   #223545  → surfaceRaised
//   --raised  #2b4153  → surfaceSunken
//   --line    #405668  → outlineStrong
//   --muted   #b5c9d8  → textDim
//   --ink     #f1f6fa  → text
//   --ice     #8bdcff  → accent（设计稿里用于焦点描边、主按钮底、进度条）
//
// bg 比 --bg 再深一档：设计稿的页面底靠径向渐变叠出来，本项目是纯色平铺，
// 直接取 #152431 会让整屏偏亮、卡片贴不住底。取 #0c1a27（同一色阶的下两档）。
// 影院深蓝 v2 —— 对齐设计稿的「深底 + 高对比悬浮卡片」。
//
// 与 v1 的差异：整体下压一档（bg #0C1A27 → #090F1B），
// 使卡片与背景的分离靠**亮度差**而不是靠描边，观感更「沉」。
// 这一点在设计稿上很明显：它的背景几乎接近黑，卡片才是可见的形体，
// 而 v1 是背景和卡片都浮在中间灰调上，层次不清。
constexpr Palette kDark = {
    /* bg            */ c8(0x09, 0x0F, 0x1B),
    /* surface       */ c8(0x11, 0x1D, 0x2D),
    /* surfaceRaised */ c8(0x1B, 0x2C, 0x40),
    /* surfaceSunken */ c8(0x24, 0x39, 0x51),
    /* outline       */ c8(0x28, 0x3C, 0x52),
    /* outlineStrong */ c8(0x3A, 0x55, 0x72),
    /* text          */ c8(0xF1, 0xF6, 0xFA),
    /* textDim       */ c8(0xB5, 0xC9, 0xD8),
    /* textMute      */ c8(0x69, 0x87, 0x9C),
    /* accent        */ c8(0x8B, 0xDC, 0xFF),
    /* accentInk     */ c8(0x12, 0x24, 0x2F),   // 设计稿 primary 按钮的文字色
    /* accentSoft    */ c8(0x8B, 0xDC, 0xFF, 0.16f),
    /* danger        */ c8(0xFF, 0x8A, 0x8A),
    /* scrim         */ c8(0x04, 0x0C, 0x14),
    /* scrimAlpha    */ 0.62f,
};

// OLED 真黑：纯黑背景，表面只提 2-3 个灰阶。
// A 屏上「发光像素 / 熄灭像素」的对比远比 LCD 强烈，
// 步进过大反而会把纯黑变成灰底，失去 A 屏黑的意义。
// OLED 真黑：保留纯黑底（A 屏省电 + 真黑语义），
// 但色阶与强调色跟影院蓝同一体系 —— 否则切到 OLED 主题后
// 强调色又变回旧蓝，两套主题的观感会割裂。
constexpr Palette kOled = {
    /* bg            */ c8(0x00, 0x00, 0x00),
    /* surface       */ c8(0x08, 0x0C, 0x10),
    /* surfaceRaised */ c8(0x12, 0x17, 0x1E),
    /* surfaceSunken */ c8(0x1B, 0x22, 0x2B),
    /* outline       */ c8(0x1B, 0x22, 0x2B),
    /* outlineStrong */ c8(0x2A, 0x33, 0x3F),
    /* text          */ c8(0xF1, 0xF6, 0xFA),
    /* textDim       */ c8(0xA7, 0xB2, 0xBE),
    /* textMute      */ c8(0x5C, 0x66, 0x72),
    /* accent        */ c8(0x8B, 0xDC, 0xFF),
    /* accentInk     */ c8(0x12, 0x24, 0x2F),
    /* accentSoft    */ c8(0x8B, 0xDC, 0xFF, 0.16f),
    /* danger        */ c8(0xFF, 0x8A, 0x8A),
    /* scrim         */ c8(0x00, 0x00, 0x00),
    /* scrimAlpha    */ 0.62f,
};

// 浅色：暖白纸感底，色值取自 web/ui-review 原型 [data-theme="light"]。
// 浅色下的「压暗」变成「蒙白」——浮层遮罩用暖白低透明度盖一层，
// 让背后的内容退后，而不是深色主题那种盖黑。
constexpr Palette kLight = {
    /* bg            */ c8(0xF2, 0xF1, 0xED),
    /* surface       */ c8(0xFF, 0xFF, 0xFF),
    /* surfaceRaised */ c8(0xFF, 0xFF, 0xFF),
    /* surfaceSunken */ c8(0xE9, 0xE7, 0xE2),
    /* outline       */ c8(0xDF, 0xDC, 0xD5),
    /* outlineStrong */ c8(0xC6, 0xC2, 0xBA),
    /* text          */ c8(0x1B, 0x1A, 0x18),
    /* textDim       */ c8(0x5F, 0x5C, 0x56),
    /* textMute      */ c8(0x6E, 0x6A, 0x63),
    /* accent        */ c8(0x0E, 0x73, 0xB9),
    /* accentInk     */ c8(0xFF, 0xFF, 0xFF),
    /* accentSoft    */ c8(0x0E, 0x73, 0xB9, 0.14f),
    /* danger        */ c8(0xC0, 0x39, 0x2B),
    /* scrim         */ c8(0xE2, 0xDF, 0xD9),
    /* scrimAlpha    */ 0.68f,
};

int fontId(NVGcontext* vg) {
    (void)vg;
#ifndef TESTING_WITHOUT_BOREALIS
    return brls::Application::getDefaultFont();
#else
    return 0;
#endif
}

// 加粗字体的 handle；0 = 未加载。
//
// 为什么是第二个字体文件而不是继续用 nvgFontDilate：
//   dilate 作用在字体图集位图上，膨胀量固定（整数迭代），与字号无关 ——
//   大标题的加粗观感因此明显弱于小字，且超过 1 层就粘连。
//   真字重没有这两个问题。
//
// 该字体是 Noto Sans SC Bold 的 GB2312 子集（OFL 1.1），
// 见 resources/font/LICENSE-NOTO.txt。
static int g_boldFontId = 0;
static bool g_boldTried = false;

int boldFontId(NVGcontext* vg) {
#ifndef TESTING_WITHOUT_BOREALIS
    if (!g_boldTried) {
        g_boldTried = true;   // 失败也只试一次，避免每帧重试
        const std::string path = ResourceLocator::resourceDir() + "/font/font-bold.ttf";
        std::error_code ec;
        if (std::filesystem::exists(path, ec)) {
            g_boldFontId = nvgCreateFont(vg, "ui-bold", path.c_str());
            if (g_boldFontId < 0) g_boldFontId = 0;
        }
    }
#else
    (void)vg;
#endif
    return g_boldFontId;
}

} // namespace

static Palette g_currentPalette = kDark;
static bool g_paletteInitialized = false;

// 字号缩放存储。见 design.hpp 的说明。
//
// 上下限收紧到 0.85~1.30：再小则 caption（12.5 × 0.85 ≈ 10.6）在
// 640×360 下糊成一团；再大则一行放不下两个中文词，卡片全部截断。
static float g_fontScale = 1.0f;

const Palette& getBuiltinDarkPalette() { return kDark; }
const Palette& getBuiltinOledPalette() { return kOled; }
const Palette& getBuiltinLightPalette() { return kLight; }

void setPalette(const Palette& p) {
    g_currentPalette = p;
    g_paletteInitialized = true;
}

void resetPalette() {
    g_paletteInitialized = false;
}

const Palette& palette() {
    if (!g_paletteInitialized) {
        switch (resolveThemeKind()) {
            case ThemeKind::Oled:  g_currentPalette = kOled; break;
            case ThemeKind::Light: g_currentPalette = kLight; break;
            default:               g_currentPalette = kDark; break;
        }
        g_paletteInitialized = true;
    }
    return g_currentPalette;
}

inline NVGcolor cfloat(float r, float g, float b, float a = 1.0f) {
    return NVGcolor{{{r, g, b, a}}};
}

NVGcolor rgba(NVGcolor c, float alpha) {
    c.a = std::clamp(alpha, 0.0f, 1.0f);
    return c;
}

NVGcolor mix(NVGcolor a, NVGcolor b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return cfloat(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t,
                  a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t);
}

float easeOut(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    // 二次缓出：y = 1 - (1-t)^2
    //   t=0.0 → 0.00   起步斜率 2.0（立刻有响应）
    //   t=0.5 → 0.75   中点已走完 3/4 路程
    //   t=1.0 → 1.00   收尾斜率为 0，停得稳
    // 用二次而非三次：120ms 里三次缓出的「快段」太短，肉眼几乎看不出差别，
    // 反而在低帧率设备上更容易显出跳帧。
    return 1.0f - (1.0f - t) * (1.0f - t);
}

NVGcolor hex(unsigned int rgb, float alpha) {
    return c8((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF,
              std::clamp(alpha, 0.0f, 1.0f));
}

NVGcolor hex(const std::string& hexStr, float defaultAlpha) {
    std::string s = hexStr;
    if (!s.empty() && s[0] == '#') s = s.substr(1);
    if (s.size() == 3) {
        std::string exp;
        for (char c : s) { exp += c; exp += c; }
        s = exp;
    }
    if (s.size() == 6) {
        try {
            unsigned int v = std::stoul(s, nullptr, 16);
            return hex(v, defaultAlpha);
        } catch (...) {}
    } else if (s.size() == 8) {
        try {
            unsigned long v = std::stoul(s, nullptr, 16);
            unsigned char r = (v >> 24) & 0xFF;
            unsigned char g = (v >> 16) & 0xFF;
            unsigned char b = (v >> 8) & 0xFF;
            unsigned char a = v & 0xFF;
            return c8(r, g, b, a / 255.0f);
        } catch (...) {}
    }
    return hex(0xFFFFFF, defaultAlpha);
}

#ifndef TESTING_WITHOUT_BOREALIS
void fillRoundRect(NVGcontext* vg, float x, float y, float w, float h,
                   float r, NVGcolor color) {
    if (w <= 0.0f || h <= 0.0f) return;
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, w, h, std::min(r, std::min(w, h) * 0.5f));
    nvgFillColor(vg, color);
    nvgFill(vg);
}

void strokeRoundRect(NVGcontext* vg, float x, float y, float w, float h,
                     float r, NVGcolor color, float width) {
    if (w <= 0.0f || h <= 0.0f) return;
    nvgBeginPath(vg);
    // 描边居中，向内收半线宽，避免 1px 描边被父容器裁掉一半。
    const float i = width * 0.5f;
    nvgRoundedRect(vg, x + i, y + i, w - width, h - width,
                   std::max(0.0f, std::min(r, std::min(w, h) * 0.5f) - i));
    nvgStrokeColor(vg, color);
    nvgStrokeWidth(vg, width);
    nvgStroke(vg);
}

void fillCircle(NVGcontext* vg, float cx, float cy, float r, NVGcolor color) {
    if (r <= 0.0f) return;
    nvgBeginPath(vg);
    nvgCircle(vg, cx, cy, r);
    nvgFillColor(vg, color);
    nvgFill(vg);
}

void strokeCircle(NVGcontext* vg, float cx, float cy, float r, NVGcolor color,
                  float width) {
    if (r <= 0.0f) return;
    nvgBeginPath(vg);
    nvgCircle(vg, cx, cy, r);
    nvgStrokeColor(vg, color);
    nvgStrokeWidth(vg, width);
    nvgStroke(vg);
}

void scrimTop(NVGcontext* vg, float x, float y, float w, float h, float alpha) {
    if (alpha <= 0.0f || h <= 0.0f) return;
    // 分三段：顶部实、中段过渡、下段收干。两段渐变的「折线」在纯黑视频上
    // 会看出一条明显的横向接缝，三段后 CW 值过渡肉眼不可辨。
    const float stops[] = {0.55f, 0.85f, 1.0f};
    const float alphas[] = {0.80f, 0.42f, 0.0f};
    float prev_y = y;
    float prev_a = alpha * alphas[0];
    for (int i = 0; i < 3; ++i) {
        const float seg_y = y + h * stops[i];
        NVGpaint p = nvgLinearGradient(vg, x, prev_y, x, seg_y,
                                       rgba(nvgRGBA(0, 0, 0, 255), prev_a),
                                       rgba(nvgRGBA(0, 0, 0, 255), alpha * alphas[i]));
        nvgBeginPath(vg);
        nvgRect(vg, x, prev_y, w, seg_y - prev_y);
        nvgFillPaint(vg, p);
        nvgFill(vg);
        prev_y = seg_y;
        prev_a = alpha * alphas[i];
    }
    (void)prev_a;
    (void)prev_y;
}

void scrimBottom(NVGcontext* vg, float x, float y, float w, float h, float alpha) {
    if (alpha <= 0.0f || h <= 0.0f) return;
    const float stops[] = {0.26f, 0.60f, 1.0f};
    const float alphas[] = {0.06f, 0.60f, 0.94f};
    float prev_y = y;
    float prev_a = alpha * alphas[0];
    for (int i = 0; i < 3; ++i) {
        const float seg_y = y + h * stops[i];
        NVGpaint p = nvgLinearGradient(vg, x, prev_y, x, seg_y,
                                       rgba(nvgRGBA(0, 0, 0, 255), prev_a),
                                       rgba(nvgRGBA(0, 0, 0, 255), alpha * alphas[i]));
        nvgBeginPath(vg);
        nvgRect(vg, x, prev_y, w, seg_y - prev_y);
        nvgFillPaint(vg, p);
        nvgFill(vg);
        prev_y = seg_y;
        prev_a = alpha * alphas[i];
    }
    (void)prev_a;
    (void)prev_y;
}

float textWidth(NVGcontext* vg, float size, const std::string& s) {
    if (s.empty()) return 0.0f;
    nvgFontFaceId(vg, fontId(vg));
    nvgFontSize(vg, size);
    float bounds[4];
    nvgTextBounds(vg, 0, 0, s.c_str(), nullptr, bounds);
    return bounds[2] - bounds[0];
}

void text(NVGcontext* vg, float x, float y, float size, NVGcolor color,
          int align, const std::string& s, Weight weight) {
    if (s.empty()) return;
    // 真字重优先。加载不到（如未打包该字体）时才退回模拟加粗 ——
    // 两条路都留着，因为 Android/iOS 走 romfs，路径解析方式不同，
    // 任何一个平台拿不到就退化成膨胀，不会变成「标题没加粗」。
    const int bold = (weight == Weight::Strong) ? boldFontId(vg) : 0;
    const bool use_bold = bold > 0;
    nvgFontFaceId(vg, use_bold ? bold : fontId(vg));
    nvgFontSize(vg, size);
    nvgTextAlign(vg, align);
    nvgFillColor(vg, color);
    // dilate 的单位是**整数迭代次数**，不是浮点量。
    //
    // fontstash 里是 `for (iter = 0; iter < dilate; iter++)` 反复做行列膨胀，
    // 而 nvg 传给它是 `(short)state->dilate` —— 浮点会被截断。
    // 我最初写 `size * 0.035f`：26px 时是 0.91，截断成 0，**完全没效果**；
    // 改成 0.06（1.56）后截断成 1，才勉强有一层。
    //
    // 1 层，实测定标（不是猜的）。
    //
    // 判据不能只看「亮像素增加」—— 那会鼓励把值调大，而中文小字号
    // 一糊就完全不能读。改为看**每行亮像素的段数**（笔画分得开不开）：
    //
    //   dilate=0  18.8 段/行   正常
    //   dilate=1  14.1 段/行   轻微合并，可读
    //   dilate=2   4.3 段/行   笔画已粘连
    //   dilate=3   2.1 段/行   糊成一片
    //
    // 亮度占比同期是 493 → 1431 → 2537（17px 的卡片标题），
    // 即 1 层已经是 2.9 倍墨量，视觉上足够「比正文重」。
    //
    // 它也**不随字号缩放**：膨胀作用在字体图集位图上，与字号无关。
    // 所以大标题的加粗观感会比小字弱 —— 这是这套机制的固有限制，
    // 想真正解决需要第二个字重文件。
    // 只有拿不到真字重时才用膨胀模拟
    nvgFontDilate(vg, (!use_bold && weight == Weight::Strong) ? 1.0f : 0.0f);
    nvgText(vg, x, y, s.c_str(), nullptr);
    nvgFontDilate(vg, 0.0f);   // 复位：nanoVG 的状态是粘性的，
                               // 不复位会让后面所有文字都变粗
}

std::string ellipsize(NVGcontext* vg, float size, const std::string& s, float maxW) {
    if (s.empty() || maxW <= 0.0f) return std::string();
    if (textWidth(vg, size, s) <= maxW) return s;

    static const std::string dots = "\xE2\x80\xA6"; // …
    std::string out = s;
    // 按 UTF-8 码点从尾部裁剪：先退到上一个非续字节（0b10xxxxxx）
    while (!out.empty()) {
        size_t cut = out.size() - 1;
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;
        out.erase(cut);
        // 末尾的空白和标点一并去掉，避免出现「…,」这种组合
        while (!out.empty() &&
               (out.back() == ' ' || out.back() == '-' || out.back() == '_' ||
                out.back() == '.' || out.back() == '|'))
            out.pop_back();
        if (textWidth(vg, size, out + dots) <= maxW) return out + dots;
    }
    return dots;
}

float textClipped(NVGcontext* vg, float x, float y, float size, NVGcolor color,
                  int align, const std::string& s, float maxW, Weight weight) {
    std::string shown = ellipsize(vg, size, s, maxW);
    text(vg, x, y, size, color, align, shown, weight);
    return textWidth(vg, size, shown);
}

float drawPill(NVGcontext* vg, float x, float y, const std::string& label,
               float fontSize, NVGcolor bg, NVGcolor fg, float padX,
               float height) {
    const float w = textWidth(vg, fontSize, label) + padX * 2.0f;
    fillRoundRect(vg, x, y, w, height, height * 0.5f, bg);
    text(vg, x + w * 0.5f, y + height * 0.5f + 0.5f, fontSize, fg,
         NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, label);
    return w;
}

void drawFocusGlow(NVGcontext* vg, float x, float y, float w, float h, float r,
                   NVGcolor accent, float strength) {
    if (w <= 0.0f || h <= 0.0f || strength <= 0.0f) return;
    // 外层环境柔光晕染（Apple TV / OLED 硬件级悬浮质感）
    fillRoundRect(vg, x - 5.0f, y - 5.0f, w + 10.0f, h + 10.0f, r + 5.0f,
                  rgba(accent, 0.08f * strength));
    // 中层柔光光环
    strokeRoundRect(vg, x - 2.5f, y - 2.5f, w + 5.0f, h + 5.0f, r + 2.5f,
                    rgba(accent, 0.28f * strength), 4.0f);
    // 内层高亮定边
    strokeRoundRect(vg, x, y, w, h, r, accent, 2.2f);
}

float tabularTextWidth(NVGcontext* vg, float size, const std::string& s) {
    if (s.empty()) return 0.0f;
    float max_d = 0.0f;
    for (char c = '0'; c <= '9'; ++c) {
        max_d = std::max(max_d, textWidth(vg, size, std::string(1, c)));
    }
    const float colon_w = textWidth(vg, size, ":");
    const float slash_w = textWidth(vg, size, "/");
    const float dot_w   = textWidth(vg, size, ".");
    const float space_w = textWidth(vg, size, " ");

    float total = 0.0f;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c >= '0' && c <= '9') total += max_d;
        else if (c == ':') total += colon_w;
        else if (c == '/') total += slash_w;
        else if (c == '.') total += dot_w;
        else if (c == ' ') total += space_w;
        else total += textWidth(vg, size, std::string(1, c));
    }
    return total;
}

void tabularText(NVGcontext* vg, float x, float y, float size, NVGcolor color,
                 int align, const std::string& s) {
    if (s.empty()) return;
    const float total_w = tabularTextWidth(vg, size, s);
    float cur_x = x;
    if (align & NVG_ALIGN_RIGHT) {
        cur_x -= total_w;
    } else if (align & NVG_ALIGN_CENTER) {
        cur_x -= total_w * 0.5f;
    }

    const int vert_align = align & (NVG_ALIGN_TOP | NVG_ALIGN_MIDDLE | NVG_ALIGN_BOTTOM | NVG_ALIGN_BASELINE);

    float max_d = 0.0f;
    for (char c = '0'; c <= '9'; ++c) {
        max_d = std::max(max_d, textWidth(vg, size, std::string(1, c)));
    }
    const float colon_w = textWidth(vg, size, ":");
    const float slash_w = textWidth(vg, size, "/");
    const float dot_w   = textWidth(vg, size, ".");
    const float space_w = textWidth(vg, size, " ");

    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        float slot_w = 0.0f;
        if (c >= '0' && c <= '9') slot_w = max_d;
        else if (c == ':') slot_w = colon_w;
        else if (c == '/') slot_w = slash_w;
        else if (c == '.') slot_w = dot_w;
        else if (c == ' ') slot_w = space_w;
        else slot_w = textWidth(vg, size, std::string(1, c));

        text(vg, cur_x + slot_w * 0.5f, y, size, color,
             NVG_ALIGN_CENTER | vert_align, std::string(1, c));
        cur_x += slot_w;
    }
}
#endif

namespace font {

float& scaleRef() { return g_fontScale; }

void setScale(float s) {
    if (s < 0.85f) s = 0.85f;
    if (s > 1.30f) s = 1.30f;
    g_fontScale = s;
}

} // namespace font

} // namespace muvik::ui
