#include <string>
#include "view/tool_button.hpp"

#include <chrono>
#include <algorithm>

#include <borealis.hpp>
#include <borealis/core/theme.hpp>

#include "ui/design.hpp"

namespace muvik {

namespace {

float padXOf(bool compact) { return compact ? 12.0f : 14.0f; }
float iconSizeOf(bool compact) { return compact ? 13.0f : 15.0f; }

// 用 nanoVG 实测文字宽度。
//
// 之前用「中文 1 字宽、ASCII 0.56」粗估，实际字体（STHeiti）的全角
// advance 略大于字号，估出来的宽度永远差半个字 —— 菜单里所有胶囊
// 统一截成「按文…」「全部…」，一排按钮没有一个是全的。
// 构造按钮时 Application::init 已完成，NVG 上下文可用，直接量。
// 量不准的兜底（上下文为空）退回粗估 + 15% 余量。
float measureWidth(float size, const std::string& s) {
    NVGcontext* vg = brls::Application::getNVGContext();
    if (!vg) return s.size() * size * 0.75f * 1.15f;
    const float w = ui::textWidth(vg, size, s);
    // 余量 2px 太紧，实测踩坑：
    //   1280 宽时实测文字 106px，按钮内可用 108px，刚好放下；
    //   640  宽时同一串文字实测变成 110px（同一逻辑字号，但整屏等比
    //   缩放后 nanoVG 的亚像素栅格化结果不同），超出 2px 被截成「按文件夹 · …」。
    // 留 8px 让这类抖动不影响可读性 —— 按钮总宽增加 6px，观感无感。
    return w > 0.0f ? w + 8.0f : s.size() * size * 0.75f;
}

} // namespace

float ToolButton::widthFor(const std::string& text, ui::Icon icon, bool chevron,
                           bool compact, float fontSize) {
    const float pw = padXOf(compact);
    float w = pw * 2.0f;
    if (icon != ui::Icon::None) w += iconSizeOf(compact) + 7.0f;
    w += measureWidth(fontSize, text);
    if (chevron) w += 6.0f + 11.0f;
    return w;
}


ToolButton::ToolButton(std::string text, ui::Icon icon, float fontSize)
    : text_(std::move(text)), icon_(icon), font_size_(fontSize), base_font_size_(fontSize) {
    this->setFocusable(true);
    this->setHideHighlight(true);   // 焦点由我们自己画
    this->setHeight(HEIGHT);
    this->setWidth(widthFor(text_, icon_, false, false, fontSize));
    // **触屏也要能点。**
    //
    // 工具行里的「搜索」「视图与排序」、视图菜单里的选项 chip 都是
    // ToolButton。它们只调了 `registerClickAction`（那只挂 BUTTON_A
    // 手柄动作），**没有 TapGestureRecognizer** —— 手指点上去不会触发。
    //
    // `MediaCell` / `MediaGridCard` 都装了它（见各自构造函数），
    // 所以列表能点、工具按钮不能点，是个盲区。
    // UI-DESIGN 硬性规则 2：任何操作都必须有触屏路径。
    this->addGestureRecognizer(new brls::TapGestureRecognizer(this));
}

brls::View* ToolButton::hitTest(brls::Point point) {
    if (this->getAlpha() == 0.0f ||
        this->getVisibility() != brls::Visibility::VISIBLE)
        return nullptr;
    brls::Rect f = this->getFrame();
    f.origin.y -= 3.0f;       // 上下各外扩 3dp：34/36 视觉高 → ≥40 命中高
    f.size.height += 6.0f;
    return f.pointInside(point) ? this : nullptr;
}

void ToolButton::setText(std::string text) {
    text_ = std::move(text);
    this->setWidth(widthFor(text_, icon_, chevron_, compact_, font_size_));
}

void ToolButton::setIcon(ui::Icon icon) {
    icon_ = icon;
    this->setWidth(widthFor(text_, icon_, chevron_, compact_, font_size_));
}

void ToolButton::setActive(bool active) { active_ = active; }

void ToolButton::setChevron(bool show) {
    chevron_ = show;
    this->setWidth(widthFor(text_, icon_, chevron_, compact_, font_size_));
}

void ToolButton::setCompact(bool compact) {
    compact_ = compact;
    font_size_ = compact ? 13.0f : base_font_size_;
    this->setHeight(compact ? 34.0f : HEIGHT);
    this->setWidth(widthFor(text_, icon_, chevron_, compact));
}

void ToolButton::setFontSize(float fontSize) {
    base_font_size_ = fontSize;
    font_size_ = fontSize;
    const float pw = padXOf(compact_);
    float w = pw * 2.0f;
    if (icon_ != ui::Icon::None) w += iconSizeOf(compact_) + 7.0f;
    w += measureWidth(font_size_, text_);
    if (chevron_) w += 6.0f + 11.0f;
    this->setWidth(w);
}

void ToolButton::draw(NVGcontext* vg, float x, float y, float width, float height,
                      brls::Style style, brls::FrameContext* ctx) {
    (void)style;
    (void)ctx;
    if (width < 8.0f || height < 8.0f) return;

    const auto& pal = ui::palette();
    const bool focused = ui::showFocusRing(this);
    const bool hovered = ui::isMouseHovered(this);
    const float r = height * 0.5f;
    const NVGcolor focus_ring = pal.accent;
    const NVGcolor hover_ring = ui::hex(0x4E829D);

    const bool dark = pal.bg.r < 0.5f;
    // P1-1 未选控件：文字 #AAB9C7、边框 #273543；悬停/聚焦文字 #E8F5FC。
    const NVGcolor idle_fg = dark ? ui::hex(0xAAB9C7) : pal.textDim;
    const NVGcolor idle_border = dark ? ui::hex(0x273543) : ui::rgba(pal.outline, 0.85f);
    const NVGcolor hot_fg = dark ? ui::hex(0xE8F5FC) : pal.text;
    NVGcolor bg = active_ ? ui::rgba(pal.accent, 0.16f) : ui::rgba(pal.surfaceRaised, 0.9f);
    NVGcolor fg = active_ ? pal.accent : idle_fg;
    if (chip_mode_) {
        // 选项 chip 统一规则（P1-1）：已选 = 实心选中底 + 强调色字；
        // 深色/OLED #1D4A65 + #62C7F2，浅色 #D7EEF9 + #087EB5；
        // 未选 = 透明底 + 1px 描边。
        bg = active_ ? (dark ? ui::hex(0x1D4A65) : ui::hex(0xD7EEF9))
                     : ui::rgba(pal.surfaceRaised, 0.0f);
        fg = active_ ? (dark ? ui::hex(0x62C7F2) : ui::hex(0x087EB5)) : idle_fg;
    }
    if (!enabled_) {
        ui::strokeRoundRect(vg, x, y, width, height, r, ui::rgba(pal.outline, 0.45f), 1.0f);
    } else if (focused) {
        if (active_ && !chip_mode_) {
            // 主操作按钮：强调色实心 + 白色 2dp 外环（唯一例外）。
            bg = pal.accent;
            fg = pal.accentInk;
        } else if (active_) {
            if (!chip_mode_) {
                bg = ui::rgba(pal.accent, 0.20f);
                fg = pal.accent;
            }
        } else if (!chip_mode_) {
            bg = ui::mix(pal.surfaceRaised, pal.accent, 0.10f);
            fg = hot_fg;
        } else {
            fg = hot_fg;
        }
    } else if (hovered) {
        if (chip_mode_) {
            if (!active_) bg = ui::rgba(pal.surfaceRaised, 0.35f);
            fg = active_ ? (dark ? ui::hex(0x62C7F2) : ui::hex(0x087EB5)) : hot_fg;
        } else {
            bg = ui::mix(active_ ? ui::rgba(pal.accent, 0.16f)
                                 : ui::rgba(pal.surfaceRaised, 0.9f),
                         ui::hex(0xFFFFFF), 0.05f);
            fg = active_ ? pal.accent : hot_fg;
        }
    }
    if (!enabled_) {
        bg = ui::rgba(pal.surfaceRaised, 0.45f);
        fg = pal.textDisabled;
    }
    ui::fillRoundRect(vg, x, y, width, height, r, bg);

    if (!enabled_) {
        ui::strokeRoundRect(vg, x, y, width, height, r, idle_border, 1.0f);
    } else if (focused) {
        ui::strokeRoundRect(vg, x - 2.0f, y - 2.0f, width + 4.0f, height + 4.0f,
                            r + 2.0f, focus_ring, 2.0f);
    } else if (hovered) {
        // 鼠标悬停：1dp #4E829D 描边 + 5% 提亮；不抢焦点。
        ui::strokeRoundRect(vg, x, y, width, height, r, hover_ring, 1.0f);
    } else if (!active_ || chip_mode_) {
        ui::strokeRoundRect(vg, x, y, width, height, r, idle_border, 1.0f);
    }

    const float cy = y + height * 0.5f;
    float cx = x + padXOf(compact_);

    if (icon_ != ui::Icon::None) {
        const float is = iconSizeOf(compact_);
        const bool icon_only = text_.empty();
        const float ix = icon_only ? x + width * 0.5f : cx + is * 0.5f;
        ui::drawIcon(vg, icon_, ix, cy, is, fg, 2.0f);
        if (!icon_only) cx += is + 7.0f;
    }

    // 右侧留给箭头，中间文字按可用宽度截断 —— 摘要文字（按文件夹 · 最近添加）
    // 会随选项变化，不截断就会顶到箭头外面
    const float tail = chevron_ ? (6.0f + 11.0f + padXOf(compact_)) : padXOf(compact_);
    const float textMax = width - (cx - x) - tail;
    ui::textClipped(vg, cx, cy, font_size_, fg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
                    text_, textMax, active_ ? ui::Weight::Strong : ui::Weight::Regular);

    if (chevron_) {
        ui::drawIcon(vg, ui::Icon::ChevronRight, x + width - padXOf(compact_) - 5.5f, cy,
                     11.0f, ui::rgba(fg, 0.85f), 2.2f);
    }

    // 鼠标悬停 300ms 显示工具提示（键盘/手柄焦点不弹悬浮层）。
    if (hovered && !focused && !tooltip_.empty()) {
        const auto now = std::chrono::steady_clock::now();
        if (!hover_active_) { hover_active_ = true; hover_t0_ = now; }
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - hover_t0_).count() >= 300) {
            const float fs = 13.0f;
            const float tw = ui::textWidth(vg, fs, tooltip_);
            const float bw = tw + 20.0f;
            const float bh = 26.0f;
            const float bx = x + (width - bw) * 0.5f;
            const float by = y - bh - 8.0f;
            ui::fillRoundRect(vg, bx, by, bw, bh, 6.0f, ui::hex(0x101923, 0.90f));
            ui::text(vg, bx + bw * 0.5f, by + bh * 0.5f + 0.5f, fs,
                     ui::hex(0xF2F5F7),
                     NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, tooltip_);
        }
    } else {
        hover_active_ = false;
    }
}

} // namespace muvik
