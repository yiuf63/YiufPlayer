#include <string>
#include "view/media_grid_card.hpp"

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

    // 底部压暗：从 55% 高度起渐变到 92% 黑，保证任何画面上的白字都可读
    {
        const float scrim_h = ch * 0.58f;
        NVGpaint fade = nvgLinearGradient(vg, cx, cy + ch - scrim_h, cx, cy + ch,
                                          ui::rgba(ui::hex(0x000000), 0.0f),
                                          ui::rgba(ui::hex(0x05080D), 0.92f));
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

    // 叠印文字：主标题 + 副标题（副标题空则主标题独占底边）
    const float tx = cx + 14.0f;
    const float maxW = cw - 28.0f;
    const bool has_sub = !subtitle_.empty();
    const float title_y = cy + ch - (has_sub ? 41.0f : 24.0f);
    const float sub_y = cy + ch - 18.0f;

    ui::textClipped(vg, tx, title_y, ui::font::body(), ui::hex(0xFFFFFF),
                    NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, title_, maxW,
                    ui::Weight::Strong);
    if (has_sub) {
        ui::textClipped(vg, tx, sub_y, ui::font::detail(),
                        ui::hex(0xE6ECF2, 0.92f),
                        NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, subtitle_, maxW);
    }

    if (focused) {
        ui::drawFocusGlow(vg, cx, cy, cw, ch, r, ui::rgba(pal.accent, 0.9f));
        ui::strokeRoundRect(vg, cx, cy, cw, ch, r, ui::hex(0x73CEFA), 2.0f);
    } else if (hovered) {
        // 鼠标悬停：1dp #4E829D 描边（不抢焦点）。
        ui::strokeRoundRect(vg, cx, cy, cw, ch, r, ui::hex(0x4E829D), 1.0f);
    } else {
        ui::strokeRoundRect(vg, cx, cy, cw, ch, r, ui::rgba(pal.outline, 0.55f), 1.0f);
    }
}

} // namespace muvik
