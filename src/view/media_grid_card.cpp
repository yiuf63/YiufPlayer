#include <string>
#include "view/media_grid_card.hpp"

#include <chrono>
#include <algorithm>

#include <borealis.hpp>
#include <borealis/core/touch/tap_gesture.hpp>

#include "ui/design.hpp"
#include "ui/scene_tile.hpp"
#include "view/media_thumb.hpp"

namespace muvik {

namespace {

constexpr float INSET_TOP = 2.0f;
constexpr float INSET_BOTTOM = 8.0f;

} // namespace

MediaGridCard::MediaGridCard(MediaItem item, std::string title, std::string subtitle,
                             float progress)
    : item_(std::move(item)), title_(std::move(title)), subtitle_(std::move(subtitle)),
      progress_(progress) {
    this->setFocusable(true);
    this->setHideHighlight(true);
    this->setHeight(HEIGHT);
    this->addGestureRecognizer(new brls::TapGestureRecognizer(this));
}

void MediaGridCard::setTitle(std::string title) { title_ = std::move(title); }
void MediaGridCard::setSubtitle(std::string subtitle) { subtitle_ = std::move(subtitle); }

void MediaGridCard::draw(NVGcontext* vg, float x, float y, float width, float height,
                         brls::Style style, brls::FrameContext* ctx) {
    (void)style;
    (void)ctx;
    if (width < 80.0f || height < 80.0f) return;

    const auto& pal = ui::palette();
    const bool focused = ui::showFocusRing(this);
    const bool hovered = ui::isMouseHovered(this);
    const float r = ui::radius::md;

    const float cx = x + inset_left_;
    const float cy = y + INSET_TOP;
    const float cw = width - inset_left_ - inset_right_;
    const float ch = height - INSET_TOP - INSET_BOTTOM;

    // 整张缩略图铺满卡片，片名/副标题压在底部 scrim 上（Apple TV / Infuse
    // 的流媒体卡片语言）。旧版「图在上 + 52px 独立文字栏」会把 16:9 画面
    // 压成 16:11，且一屏两套排版（卡片有栏、目录卡叠印）显得拼装。
    ui::fillRoundRect(vg, cx, cy, cw, ch, r,
                      focused ? ui::mix(pal.surfaceRaised, pal.accent, 0.10f)
                              : (hovered ? ui::mix(pal.surface, ui::hex(0xFFFFFF), 0.05f)
                                         : pal.surface));

    ui::drawScene(vg, cx, cy, cw, ch, r, r, r, r, sceneSpecFor(item_));

    // 底部固定渐变：从底部 rgba(0,0,0,0.86) 向上 120px 过渡到透明，
    // 不依赖图片自身暗部（P2-2）。
    {
        const float scrim_h = std::min(120.0f, ch * 0.85f);
        NVGpaint fade = nvgLinearGradient(vg, cx, cy + ch - scrim_h, cx, cy + ch,
                                          ui::rgba(ui::hex(0x000000), 0.0f),
                                          ui::rgba(ui::hex(0x000000), 0.86f));
        nvgBeginPath(vg);
        nvgRoundedRectVarying(vg, cx, cy + ch - scrim_h, cw, scrim_h,
                              0.0f, 0.0f, r, r);
        nvgFillPaint(vg, fade);
        nvgFill(vg);
    }

    // 顶部轻压暗：让右上角徽标在亮画面上也有底
    {
        const float top_h = 44.0f;
        NVGpaint top = nvgLinearGradient(vg, cx, cy, cx, cy + top_h,
                                         ui::rgba(ui::hex(0x000000), 0.36f),
                                         ui::rgba(ui::hex(0x000000), 0.0f));
        nvgBeginPath(vg);
        nvgRoundedRectVarying(vg, cx, cy, cw, top_h, r, r, 0.0f, 0.0f);
        nvgFillPaint(vg, top);
        nvgFill(vg);
    }

    // 续播进度：贴缩略图底边
    if (progress_ >= 0.0f) {
        const float ph = 3.0f;
        ui::fillRoundRect(vg, cx, cy + ch - ph, cw, ph, 0.0f,
                          ui::rgba(ui::hex(0xFFFFFF), 0.22f));
        const float w = std::max(2.0f, cw * std::min(1.0f, progress_));
        ui::fillRoundRect(vg, cx, cy + ch - ph, w, ph, 0.0f, pal.accent);
    }

    // 右上角短标签
    if (!badge_.empty() && cw > 90.0f) {
        const float bw = ui::textWidth(vg, ui::font::caption(), badge_) + 16.0f;
        const float bx = cx + cw - 10.0f - bw;
        const float by = cy + 10.0f;
        ui::fillRoundRect(vg, bx, by, bw, 22.0f, 11.0f, ui::hex(0x000000, 0.62f));
        ui::strokeRoundRect(vg, bx, by, bw, 22.0f, 11.0f,
                            ui::rgba(ui::hex(0xFFFFFF), 0.18f), 1.0f);
        ui::text(vg, bx + bw * 0.5f, by + 11.0f, ui::font::caption(), ui::hex(0xFFFFFF),
                 NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, badge_, ui::Weight::Strong);
    }

    // 叠印文字（P2-2）：左右 24 / 底部 20；标题 24/600、副信息 16/400、间距 6。
    const float tx = cx + 24.0f;
    const float maxW = cw - 48.0f;
    const bool has_sub = !subtitle_.empty();
    const float title_fs = 24.0f * ui::font::scale();
    const float sub_fs = 16.0f * ui::font::scale();
    const float sub_y = cy + ch - 20.0f - sub_fs * 0.5f;
    const float title_y = has_sub ? (sub_y - sub_fs * 0.5f - 6.0f - title_fs * 0.5f)
                                  : (cy + ch - 20.0f - title_fs * 0.5f);

    const std::string shown_title = ui::ellipsize(vg, title_fs, title_, maxW);
    ui::text(vg, tx, title_y, title_fs, ui::hex(0xFFFFFF),
             NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, shown_title, ui::Weight::Strong);
    if (has_sub) {
        ui::textClipped(vg, tx, sub_y, sub_fs, ui::hex(0xE6ECF2, 0.92f),
                        NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, subtitle_, maxW);
    }

    // 悬停仅提升亮度 6%，不改变描边粗细/卡片尺寸（P2-2）。
    if (hovered && !focused) {
        ui::fillRoundRect(vg, cx, cy, cw, ch, r, ui::hex(0xFFFFFF, 0.06f));
    }
    if (focused) {
        // 选中卡片：2px #62C7F5 外框，无额外发光。
        ui::strokeRoundRect(vg, cx, cy, cw, ch, r, pal.accent, 2.0f);
    } else {
        ui::strokeRoundRect(vg, cx, cy, cw, ch, r, ui::rgba(pal.outline, 0.55f), 1.0f);
    }

    // 鼠标悬停 500ms 显示完整标题 tooltip（手柄焦点不弹悬浮层）。
    if (hovered && !focused && shown_title != title_) {
        const auto now = std::chrono::steady_clock::now();
        if (!hover_active_) { hover_active_ = true; hover_t0_ = now; }
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - hover_t0_).count() >= 500) {
            const float tw = ui::textWidth(vg, ui::font::detail(), title_);
            const float bw = std::min(maxW, tw + 20.0f);
            const float bh = 28.0f;
            const float bx = std::clamp(tx, cx + 8.0f, cx + cw - bw - 8.0f);
            const float by = std::max(cy + 8.0f, title_y - title_fs * 0.5f - bh - 8.0f);
            ui::fillRoundRect(vg, bx, by, bw, bh, 6.0f, ui::hex(0x101923, 0.90f));
            ui::textClipped(vg, bx + 10.0f, by + bh * 0.5f, ui::font::detail(),
                            ui::hex(0xF2F5F7),
                            NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, title_, bw - 20.0f);
        }
    } else {
        hover_active_ = false;
    }
}

} // namespace muvik
