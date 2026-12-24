// 屏幕软键盘底部停靠布局的纯计算函数（无 Borealis/nanoVG 依赖）。
//
// 设计约束：
//   · 键盘面板贴屏幕底部，高度约为屏高 47%（1280×800 下 376px，
//     1920×1080 逻辑高 720 下 338.4px，900×600 逻辑高 853 下 401px）；
//   · 键盘上方保留输入区，输入区与键盘之间必须有可见间隔，互不重叠；
//   · 5 行按键 + 提示栏都完整体现在面板高度内，不溢出；
//   · reduced motion 时上滑动画降级为 0ms。
#pragma once

#include <algorithm>

namespace brls::keyboard_layout
{
inline constexpr float kDockRatio       = 0.47f;
inline constexpr float kDockMin         = 300.0f;
inline constexpr float kDockMax         = 440.0f;
inline constexpr float kTopRadius       = 20.0f;
inline constexpr float kDividerHeight   = 1.0f;
inline constexpr float kKeyboardTopGap  = 8.0f;
inline constexpr float kRowGap          = 6.0f;
inline constexpr float kHintsTopGap     = 4.0f;
inline constexpr float kHintsHeight     = 36.0f;
inline constexpr float kHintsBottomPad  = 8.0f;
inline constexpr int kRowCount          = 5;
inline constexpr float kSlideMs         = 180.0f;
inline constexpr float kReducedSlideMs  = 0.0f;

inline float dockHeight(float screenH)
{
    return std::clamp(screenH * kDockRatio, kDockMin, kDockMax);
}

inline float dockTop(float screenH)
{
    return screenH - dockHeight(screenH);
}

// 5 行按键等分扣除分隔线 / 提示栏 / 行间距后的可用高度。
inline float keyRowHeight(float screenH)
{
    const float fixed = kDividerHeight + kKeyboardTopGap
                        + (kRowCount - 1) * kRowGap
                        + kHintsTopGap + kHintsHeight + kHintsBottomPad;
    const float h = (dockHeight(screenH) - fixed) / static_cast<float>(kRowCount);
    return std::max(36.0f, h);
}

inline float keyboardHeight(float screenH)
{
    return static_cast<float>(kRowCount) * keyRowHeight(screenH)
           + static_cast<float>(kRowCount - 1) * kRowGap;
}

inline float slideMs(bool reducedMotion)
{
    return reducedMotion ? kReducedSlideMs : kSlideMs;
}

inline float easeOut(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    const float inv = 1.0f - t;
    return 1.0f - inv * inv;
}

struct Rect
{
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

inline bool rectsOverlap(const Rect& a, const Rect& b)
{
    return a.x < b.x + b.w && b.x < a.x + a.w
           && a.y < b.y + b.h && b.y < a.y + a.h;
}
} // namespace brls::keyboard_layout
