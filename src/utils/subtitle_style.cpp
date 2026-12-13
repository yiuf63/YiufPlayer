#include "utils/subtitle_style.hpp"

#include <algorithm>

#include "utils/ui_settings.hpp"
#include <cstdio>
#include <string>

namespace muvik {

namespace {
// mpv sub-color 需要 #AARRGGBB。白色不透明 = #FFFFFFFF。
const SubtitleStyle::ColorOption kColors[] = {
    {"#FFFFFFFF", "white", "白色", "White"},
    {"#FFFFD400", "yellow", "黄色", "Yellow"},
    {"#FF00E5FF", "cyan", "青色", "Cyan"},
    {"#FF7CFF5A", "green", "绿色", "Green"},
};
} // namespace

const SubtitleStyle::ColorOption* SubtitleStyle::colors(int& count) {
    count = static_cast<int>(sizeof(kColors) / sizeof(kColors[0]));
    return kColors;
}

int SubtitleStyle::computeFontSize(float logical_height, float scale) {
    // 基准：屏高 5.5%（第 28 轮定下的值，1080p 下约 40）
    // 用户倍率乘在**系数**上，不是最终像素 ——
    // 否则同一倍率在 720p 和 1080p 下的观感差异会被放大。
    const float base = (logical_height > 0.0f ? logical_height : 906.0f) * 0.055f;
    const float scaled = base * scale;
    return static_cast<int>(std::clamp(scaled, 18.0f, 96.0f));
}

float SubtitleStyle::computeBorderSize(bool enabled) {
    // mpv: sub-border-size 是相对字号的比例。0 = 无描边。
    return enabled ? 2.0f : 0.0f;
}

float SubtitleStyle::computeShadowOffset(bool enabled) {
    return enabled ? 1.5f : 0.0f;
}

float SubtitleStyle::cycleScale() {
    int n = static_cast<int>(sizeof(kScalePresets) / sizeof(kScalePresets[0]));
    int cur = 0;
    float best = 1e9f;
    for (int i = 0; i < n; ++i) {
        const float d = std::abs(kScalePresets[i] - scale_);
        if (d < best) { best = d; cur = i; }
    }
    scale_ = kScalePresets[(cur + 1) % n];
    return scale_;
}

void SubtitleStyle::cycleColor() {
    int n = 0;
    const ColorOption* c = colors(n);
    int cur = 0;
    for (int i = 0; i < n; ++i) {
        if (color_ == c[i].argb) { cur = i; break; }
    }
    color_ = c[(cur + 1) % n].argb;
}

int SubtitleStyle::colorIndex() const {
    int n = 0;
    const ColorOption* c = colors(n);
    for (int i = 0; i < n; ++i) {
        if (color_ == c[i].argb) return i;
    }
    return 0;
}

void SubtitleStyle::load() {
    auto& s = UISettings::instance();
    scale_ = s.getFloat("sub_scale", 1.0f);
    const int ci = s.getInt("sub_color", 0);
    int n = 0;
    const ColorOption* c = colors(n);
    if (ci >= 0 && ci < n) color_ = c[ci].argb;
    border_ = s.getBool("sub_border", true);
    shadow_ = s.getBool("sub_shadow", true);
}

void SubtitleStyle::save() const {
    auto& s = UISettings::instance();
    s.setFloat("sub_scale", scale_);
    s.setInt("sub_color", colorIndex());
    s.setBool("sub_border", border_);
    s.setBool("sub_shadow", shadow_);
}

std::string SubtitleStyle::colorName() const {
    int n = 0;
    const ColorOption* c = colors(n);
    const int idx = colorIndex();
    return (idx >= 0 && idx < n) ? std::string(c[idx].key) : std::string("white");
}

} // namespace muvik
