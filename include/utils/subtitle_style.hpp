#pragma once

#include <cstdint>
#include <string>

namespace muvik {

// 字幕样式设置（nPlayer / MX Player 的常见能力）。
//
// ## 为什么抽成纯逻辑
//
// 样式的计算有几个不能靠感觉的地方：
//   1. 字号必须继续按屏高比例算（第 28 轮修过：写死 28px 的边距
//      在 1080p 下把字幕压在暂停按钮上）。用户倍率要乘在**系数**上，
//      不是乘在最终像素值上 —— 后者在不同分辨率下观感不一致。
//   2. 描边/阴影是「有没有」的问题，不是数值 ——
//      mpv 的 sub-border-size=0 是关，>0 才是开。
//   3. 颜色必须带 alpha，mpv 要 #AARRGGBB 而不是 #RRGGBB。
class SubtitleStyle {
public:
    // 字号倍率档位。1.0 是设计基准（屏高 5.5%）。
    static constexpr float kScalePresets[] = {0.75f, 0.9f, 1.0f, 1.25f, 1.5f, 1.8f};

    // 预设颜色（ARGB，与 mpv 的 sub-color 格式一致）。
    struct ColorOption {
        const char* argb;
        const char* key;     // i18n key 后缀
        const char* zh;      // 中文名
        const char* en;      // 英文名
    };
    static const ColorOption* colors(int& count);

    // 计算 mpv 的 sub-font-size 值。
    // logical_height: 逻辑像素高度；scale: 用户倍率。
    // 基准是屏高 5.5%，下限 18、上限 96（与第 28 轮的约束一致）。
    static int computeFontSize(float logical_height, float scale);

    // 生成 mpv 用的描边档位：关闭时为 0，开启为 2（相对字号的比例）。
    static float computeBorderSize(bool enabled);

    // 生成 mpv 用的阴影偏移：关闭为 0。
    static float computeShadowOffset(bool enabled);

    float scale() const { return scale_; }
    void setScale(float s) { scale_ = s; }
    // 循环到下一个字号倍率，返回新值。
    float cycleScale();

    const std::string& color() const { return color_; }
    void cycleColor();

    bool border() const { return border_; }
    void toggleBorder() { border_ = !border_; }

    bool shadow() const { return shadow_; }
    void toggleShadow() { shadow_ = !shadow_; }

    // 给界面显示的名字（中文/英文由调用方用 i18n 取）。
    std::string colorName() const;
    // 序号，便于持久化时不用字符串。
    int colorIndex() const;

    // 持久化到 ui_settings.dat（经统一 KV 存储，不会与其它设置互相覆盖）
    void load();
    void save() const;

private:
    float scale_ = 1.0f;
    std::string color_ = "#FFFFFFFF";
    bool border_ = true;
    bool shadow_ = true;
};

} // namespace muvik
