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

// 深色主色板：中性偏冷的炭黑底 + 低饱和石板卡片 + 天蓝强调色。
//
// 为什么不再用旧「影院蓝」高饱和蓝底（#090F1B / #111D2D）：
//   · 整屏蓝底 + 蓝色描边会把所有控件染成同一种「机顶盒」色，
//     卡片层级只能靠描边区分，信息密度一高就糊成一片；
//   · 新版把层级做在**表面明度**（bg < surface < raised < sunken）上，
//     描边只做细小结界；强调色从青蓝收敛到更中性的天蓝，只给主操作、
//     焦点环、进度条使用；
//   · 保留轻微冷调（bg 的 B 通道略高于 R），暗场仍有影音软件的沉浸感，
//     但不再整屏发蓝。
// v4「放映室」色板：冷调炭黑底 + 抬升石板表面 + 冰蓝强调色 + 暖色提示。
// 与 web/ui-prototype-v4/styles.css 的 Dark / Light / OLED 三套变量对齐；
// 旧色板偏蓝灰、层级差更小，首页内容多时卡片与页面容易糊成一片。
constexpr Palette kDark = {
    /* bg            */ c8(0x09, 0x0C, 0x11),
    /* surface       */ c8(0x14, 0x1B, 0x24),
    /* surfaceRaised */ c8(0x1A, 0x24, 0x30),
    /* surfaceSunken */ c8(0x20, 0x2C, 0x39),
    /* outline       */ c8(0x2A, 0x37, 0x46),
    /* outlineStrong */ c8(0x3A, 0x4D, 0x63),
    /* text          */ c8(0xF2, 0xF5, 0xF7),
    /* textDim       */ c8(0xAA, 0xB8, 0xC6),
    /* textMute      */ c8(0x94, 0xA4, 0xB5),
    /* accent        */ c8(0x78, 0xCD, 0xFB),
    /* accentInk     */ c8(0x07, 0x16, 0x21),
    /* accentSoft    */ c8(0x78, 0xCD, 0xFB, 0.14f),
    /* danger        */ c8(0xEF, 0x7B, 0x77),
    /* warm          */ c8(0xF1, 0xBA, 0x57),
    /* scrim         */ c8(0x05, 0x08, 0x0D),
    /* scrimAlpha    */ 0.68f,
};

// OLED 真黑：纯黑背景，表面只提 2-3 个灰阶。
constexpr Palette kOled = {
    /* bg            */ c8(0x00, 0x00, 0x00),
    /* surface       */ c8(0x0A, 0x0A, 0x0A),
    /* surfaceRaised */ c8(0x11, 0x11, 0x11),
    /* surfaceSunken */ c8(0x17, 0x17, 0x17),
    /* outline       */ c8(0x28, 0x28, 0x28),
    /* outlineStrong */ c8(0x3A, 0x3A, 0x3A),
    /* text          */ c8(0xF2, 0xF5, 0xF7),
    /* textDim       */ c8(0xAA, 0xB8, 0xC6),
    /* textMute      */ c8(0x94, 0xA4, 0xB5),
    /* accent        */ c8(0x78, 0xCD, 0xFB),
    /* accentInk     */ c8(0x07, 0x16, 0x21),
    /* accentSoft    */ c8(0x78, 0xCD, 0xFB, 0.14f),
    /* danger        */ c8(0xEF, 0x7B, 0x77),
    /* warm          */ c8(0xF1, 0xBA, 0x57),
    /* scrim         */ c8(0x00, 0x00, 0x00),
    /* scrimAlpha    */ 0.68f,
};

// 浅色：冷白纸感底，对应 v4 原型的 light 变量。
constexpr Palette kLight = {
    /* bg            */ c8(0xF3, 0xF5, 0xF7),
    /* surface       */ c8(0xFF, 0xFF, 0xFF),
    /* surfaceRaised */ c8(0xFF, 0xFF, 0xFF),
    /* surfaceSunken */ c8(0xE9, 0xEE, 0xF3),
    /* outline       */ c8(0xCB, 0xD5, 0xDF),
    /* outlineStrong */ c8(0x9F, 0xB0, 0xC0),
    /* text          */ c8(0x15, 0x23, 0x31),
    /* textDim       */ c8(0x56, 0x68, 0x79),
    /* textMute      */ c8(0x7A, 0x89, 0x96),
    /* accent        */ c8(0x0D, 0x7D, 0xB8),
    /* accentInk     */ c8(0xFF, 0xFF, 0xFF),
    /* accentSoft    */ c8(0x0D, 0x7D, 0xB8, 0.12f),
    /* danger        */ c8(0xC0, 0x39, 0x2B),
    /* warm          */ c8(0xB9, 0x79, 0x1A),
    /* scrim         */ c8(0xE2, 0xDF, 0xD9),
    /* scrimAlpha    */ 0.70f,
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
            // 粗体是 GB2312 子集，缺少「·」「—」「–」等标点（getmask
            // 高度为 0，整段加粗标题里会莫名其妙少一个分隔点）。
            // 把常规字体挂成粗体的 fallback，缺字时逐字回退。
            const int regular = fontId(vg);
            if (g_boldFontId > 0 && regular >= 0) {
                nvgAddFallbackFontId(vg, g_boldFontId, regular);
            }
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

bool showFocusRing(brls::View* view) {
#ifndef TESTING_WITHOUT_BOREALIS
    if (!view || !view->isFocused()) return false;
    return brls::Application::getInputType() != brls::InputType::MOUSE;
#else
    (void)view;
    return false;
#endif
}

bool isMouseHovered(const brls::View* view) {
#ifndef TESTING_WITHOUT_BOREALIS
    if (!view) return false;
    if (brls::Application::getInputType() != brls::InputType::MOUSE) return false;
    return brls::Application::getHoveredView() == view;
#else
    (void)view;
    return false;
#endif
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
    // 外层环境柔光晕染：克制（旧版 0.08 扩散 5px + 4px 中层光环在掌机
    // 近距离下像发光的机顶盒选中框）。现在焦点靠「提亮底色 + 清晰描边 +
    // 左侧短条」表达，光晕只做一层极淡的过渡。
    fillRoundRect(vg, x - 3.0f, y - 3.0f, w + 6.0f, h + 6.0f, r + 3.0f,
                  rgba(accent, 0.05f * strength));
    strokeRoundRect(vg, x - 1.0f, y - 1.0f, w + 2.0f, h + 2.0f, r + 1.0f,
                    rgba(accent, 0.20f * strength), 2.6f);
    // 内层高亮定边：1.8px 干净的线，不是发光圈
    strokeRoundRect(vg, x, y, w, h, r, accent, 1.8f);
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
