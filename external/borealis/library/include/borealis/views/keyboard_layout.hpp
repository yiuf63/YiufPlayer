// 屏幕软键盘浮层布局的纯几何计算（无 Borealis/nanoVG 依赖）。
//
// 以评审给出的 **物理像素** 目标为准（截图分辨率 1280×800 / 1920×1080 /
// 900×600），调用方按 windowScale 换算为逻辑坐标：
//   · 三层结构：背景页面（压暗）+ 悬浮输入编辑条 + 悬浮底部键盘外壳；
//   · 编辑条垂直锚定在键盘外壳上方 16px（900 级 8px），不再固定贴顶；
//   · 1280×800：编辑条 960×154、键盘外壳 1200×332（编辑条+两侧 120）、左右 40/底部 16；
//   · 1920×1080：外壳最大宽 1320（编辑条 1080+两侧 120）、键高 54、字号 23/19、外壳 366；
//   · 900×600：外壳左右 12、键高 44、字号 16/14、行距 4、编辑条 110 高；
//   · 末行 1.5｜6｜1.5｜3 列四键铺满 12 列，主按钮与网格右缘对齐。
// 12 列主网格：col = (innerW - 11*gap) / 12；跨 u 列键宽 = u*col + (u-1)*gap。
#pragma once

#include <algorithm>

namespace brls::keyboard_layout
{
inline constexpr int kColumns = 12;
inline constexpr float kBaseKeyFont = 18.0f;
inline constexpr float kBaseFuncFont = 16.0f;
inline constexpr float kPrimaryWidth = 224.0f; // 主动作固定宽（220–240）
inline constexpr float kShellSlidePx = 16.0f;  // 键盘上滑 16px
inline constexpr float kShellSlideMs = 160.0f;
inline constexpr float kEditorSlideMs = 180.0f;
inline constexpr float kEditorSlidePx = 8.0f;

enum class Density {
    Compact, // 900 级小窗
    Base,    // 1280 基准
    Large,   // 1920 大屏
};

struct Metrics {
    float phys_w = 1280.0f;
    float phys_h = 800.0f;
    Density density = Density::Base;

    // 悬浮输入编辑条（物理像素）
    float editor_w = 960.0f;
    float editor_x = 160.0f;
    float editor_y = 32.0f;
    float editor_h = 136.0f;
    float editor_radius = 16.0f;
    float editor_pad_x = 16.0f;
    float editor_pad_top = 10.0f;
    float editor_pad_bottom = 10.0f;
    float header_h = 40.0f;
    float close_size = 36.0f;
    float title_font = 20.0f;
    float input_h = 54.0f;
    float input_font = 24.0f;
    float input_pad_x = 16.0f;
    float count_w = 64.0f;
    float count_font = 14.0f;
    float status_h = 24.0f;
    float status_font = 17.0f;
    float cursor_w = 2.0f;
    float gap_header_input = 2.0f;
    float gap_input_status = 10.0f;

    // 键盘外壳（物理像素）
    float shell_w = 1232.0f;
    float shell_x = 24.0f;
    float shell_bottom = 16.0f;
    float shell_y = 452.0f;
    float shell_h = 332.0f;
    float keyboard_h = 264.0f;
    float radius_top = 20.0f;
    float radius_bottom = 16.0f;
    float pad_x = 24.0f;
    float pad_top = 20.0f;
    float pad_bottom = 8.0f;
    float key_h = 48.0f;
    float key_gap = 8.0f;
    float row_gap = 6.0f;
    float key_radius = 9.0f;
    float key_font = 20.0f;
    float func_font = 17.0f;
    float primary_font = 19.0f;
    float hints_gap = 12.0f;
    float hints_h = 28.0f;
    float hint_font = 16.0f;
    float hint_icon = 22.0f;
    float hint_gap = 20.0f;
    float slide_ms = kShellSlideMs;
    float editor_slide_ms = kEditorSlideMs;
};

inline Density densityFor(float physW)
{
    if (physW <= 1000.0f)
        return Density::Compact;
    if (physW >= 1600.0f)
        return Density::Large;
    return Density::Base;
}

// statusVisible 为 false 时编辑条收缩（WebDAV 等无结果状态不留空白区）。
inline Metrics metricsFor(float physW, float physH, bool statusVisible, bool reducedMotion)
{
    Metrics m;
    m.phys_w = std::max(320.0f, physW);
    m.phys_h = std::max(240.0f, physH);
    m.density = densityFor(m.phys_w);

    switch (m.density)
    {
        case Density::Compact:
            m.editor_w = std::max(320.0f, m.phys_w - 32.0f);
            m.editor_x = 16.0f;
            m.editor_y = 16.0f;
            m.editor_pad_x = 12.0f;
            m.editor_pad_top = 6.0f;
            m.editor_pad_bottom = 6.0f;
            m.header_h = 32.0f;
            m.close_size = 30.0f;
            m.title_font = 16.0f;
            m.input_h = 42.0f;
            m.input_font = 20.0f;
            m.input_pad_x = 12.0f;
            m.count_w = 60.0f;
            m.count_font = 12.0f;
            m.status_h = 20.0f;
            m.status_font = 14.0f;
            m.gap_header_input = 2.0f;
            m.gap_input_status = 2.0f;
            m.editor_h = m.editor_pad_top + m.header_h + m.gap_header_input
                         + m.input_h
                         + (statusVisible ? m.gap_input_status + m.status_h : 0.0f)
                         + m.editor_pad_bottom;

            m.shell_w = m.phys_w - 24.0f;
            m.shell_bottom = 12.0f;
            m.pad_x = 12.0f;
            m.pad_top = 12.0f;
            m.pad_bottom = 8.0f;
            m.key_h = 44.0f;
            m.key_gap = 4.0f;
            m.row_gap = 4.0f;
            m.key_radius = 8.0f;
            m.key_font = 16.0f;
            m.func_font = 14.0f;
            m.primary_font = 15.0f;
            m.hints_gap = 8.0f;
            m.hints_h = 28.0f;
            m.hint_font = 16.0f;
            m.hint_icon = 22.0f;
            m.hint_gap = 16.0f;
            break;

        case Density::Large:
            m.editor_w = std::min(1080.0f, m.phys_w - 32.0f);
            m.editor_x = (m.phys_w - m.editor_w) * 0.5f;
            m.editor_y = 32.0f;
            m.editor_pad_x = 16.0f;
            m.editor_pad_top = 10.0f;
            m.editor_pad_bottom = 14.0f;
            m.header_h = 40.0f;
            m.close_size = 36.0f;
            m.title_font = 20.0f;
            m.input_h = 54.0f;
            m.input_font = 24.0f;
            m.input_pad_x = 16.0f;
            m.count_w = 72.0f;
            m.count_font = 14.0f;
            m.status_h = 24.0f;
            m.status_font = 17.0f;
            m.gap_input_status = 10.0f;
            m.editor_h = m.editor_pad_top + m.header_h + m.gap_header_input
                         + m.input_h
                         + (statusVisible ? m.gap_input_status + m.status_h : 0.0f)
                         + m.editor_pad_bottom;

            m.shell_w = std::min(m.phys_w - 48.0f, m.editor_w + 240.0f);
            m.shell_bottom = 20.0f;
            m.pad_x = 24.0f;
            m.pad_top = 20.0f;
            m.pad_bottom = 8.0f;
            m.key_h = 54.0f; // 52–56
            m.key_gap = 8.0f;
            m.row_gap = 7.0f;
            m.key_radius = 9.0f;
            m.key_font = 23.0f;
            m.func_font = 19.0f;
            m.primary_font = 21.0f;
            m.hints_gap = 12.0f;
            m.hints_h = 28.0f;
            break;

        case Density::Base:
        default:
            m.editor_w = std::min(960.0f, m.phys_w - 32.0f);
            m.editor_x = (m.phys_w - m.editor_w) * 0.5f;
            m.editor_y = 32.0f;
            m.editor_pad_x = 16.0f;
            m.editor_pad_top = 10.0f;
            m.editor_pad_bottom = 14.0f;
            m.header_h = 40.0f;
            m.close_size = 36.0f;
            m.title_font = 20.0f;
            m.input_h = 54.0f;
            m.input_font = 24.0f;
            m.input_pad_x = 16.0f;
            m.count_w = 64.0f;
            m.count_font = 14.0f;
            m.status_h = 24.0f;
            m.status_font = 17.0f;
            m.gap_input_status = 10.0f;
            m.editor_h = m.editor_pad_top + m.header_h + m.gap_header_input
                         + m.input_h
                         + (statusVisible ? m.gap_input_status + m.status_h : 0.0f)
                         + m.editor_pad_bottom;

            m.shell_w = std::min(m.phys_w - 48.0f, m.editor_w + 240.0f);
            m.shell_bottom = 16.0f;
            m.pad_x = 24.0f;
            m.pad_top = 20.0f;
            m.pad_bottom = 8.0f;
            m.key_h = 48.0f;
            m.key_gap = 8.0f;
            m.row_gap = 6.0f;
            m.key_radius = 9.0f;
            m.key_font = 20.0f;
            m.func_font = 17.0f;
            m.primary_font = 19.0f;
            m.hints_gap = 12.0f;
            m.hints_h = 28.0f;
            break;
    }

    m.shell_x = (m.phys_w - m.shell_w) * 0.5f;
    m.keyboard_h = 5.0f * m.key_h + 4.0f * m.row_gap;
    m.shell_h = m.pad_top + m.keyboard_h + m.hints_gap + m.hints_h + m.pad_bottom;
    m.shell_y = m.phys_h - m.shell_bottom - m.shell_h;

    // 编辑条垂直锚定在键盘外壳上方 16px（900 级 8px），
    // 不再固定在屏幕顶部，避免视线跨越半屏。
    const float editor_gap = (m.density == Density::Compact) ? 8.0f : 16.0f;
    m.editor_y = std::max(8.0f, m.shell_y - m.editor_h - editor_gap);

    m.slide_ms = reducedMotion ? 0.0f : kShellSlideMs;
    m.editor_slide_ms = reducedMotion ? 0.0f : kEditorSlideMs;
    return m;
}

inline float keyboardInnerWidth(const Metrics& m)
{
    return std::max(120.0f, m.shell_w - 2.0f * m.pad_x);
}

inline float keyColumnWidth(const Metrics& m)
{
    return (keyboardInnerWidth(m) - static_cast<float>(kColumns - 1) * m.key_gap)
           / static_cast<float>(kColumns);
}

// 跨 units 列的键宽：units*col + (units-1)*gap。
inline float spanWidth(const Metrics& m, float units)
{
    return units * keyColumnWidth(m) + (units - 1.0f) * m.key_gap;
}

inline float primaryWidth(const Metrics& m)
{
    // 末行 1.5｜6｜1.5｜3 列：主按钮占 3 列，与 12 列网格右缘严格对齐。
    // 旧的固定 224px 会在清空与提交之间留出两个键宽的空洞，且右缘缩进 8px。
    return spanWidth(m, 3.0f);
}

inline float shellTop(const Metrics& m)
{
    return m.shell_y;
}

inline float editorBottom(const Metrics& m)
{
    return m.editor_y + m.editor_h;
}

inline float slideMs(bool reducedMotion)
{
    return reducedMotion ? 0.0f : kShellSlideMs;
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

inline bool rectInside(const Rect& inner, const Rect& outer)
{
    return inner.x >= outer.x - 0.5f && inner.y >= outer.y - 0.5f
           && inner.x + inner.w <= outer.x + outer.w + 0.5f
           && inner.y + inner.h <= outer.y + outer.h + 0.5f;
}
} // namespace brls::keyboard_layout
