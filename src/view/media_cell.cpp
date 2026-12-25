#include <string>
#include "view/media_cell.hpp"

#include <algorithm>
#include <functional>
#include <chrono>
#include <utility>

#include <borealis.hpp>
#include <borealis/core/touch/tap_gesture.hpp>
#include <borealis/views/rectangle.hpp>

#include "ui/design.hpp"

namespace muvik {

MediaCell::MediaCell(ui::Icon icon, std::string title, std::string subtitle)
    : icon_(icon), title_(std::move(title)), subtitle_(std::move(subtitle)) {
    this->setAxis(brls::Axis::COLUMN);
    this->setWidthPercentage(100.0f);
    this->setHeight(HEIGHT);
    this->setFocusable(true);
    // 焦点态由我们自己画：borealis 默认的高亮是「整块半透明底 + 边框」，
    // 在这套卡片里会盖住图标和文字，也和强调条打架。
    this->setHideHighlight(true);
    // 触摸点击：TapGestureRecognizer 会先 giveFocus 再派发 A 键动作，
    // 因此触屏点哪一项，焦点就落在哪一项（手柄与触屏状态一致）。
    this->addGestureRecognizer(new brls::TapGestureRecognizer(this));
}

void MediaCell::setTitle(std::string title) { title_ = std::move(title); }
void MediaCell::setSubtitle(std::string subtitle) { subtitle_ = std::move(subtitle); }
void MediaCell::setValue(std::string value) { value_ = std::move(value); }
void MediaCell::setBadge(std::string badge) { badge_ = std::move(badge); }
void MediaCell::setProgress(float ratio) { progress_ = ratio; }
void MediaCell::setChevron(bool show) { chevron_ = show; }
void MediaCell::setThumbnail(ui::SceneSpec spec, float w, float h) {
    has_thumb_ = true;
    thumb_ = std::move(spec);
    thumb_w_ = w;
    thumb_h_ = h;
}

void MediaCell::draw(NVGcontext* vg, float x, float y, float width, float height,
                     brls::Style style, brls::FrameContext* ctx) {
    (void)style;
    (void)ctx;
    if (width < 60.0f || height < 24.0f) return;

    const auto& pal = ui::palette();
    // P2-3 跨页面统一行状态语言：
    //   普通 #111821 / 边框 #233140；悬停 #172432；焦点 2px #62C7F5 + #20384B；
    //   激活/已选 #20384B。鼠标模式隐藏导航焦点环，只画悬停态。
    const bool focused = ui::showFocusRing(this);
    const bool hovered = ui::isMouseHovered(this);
    const bool active = focused || hovered;

    if (active != focus_last_) {
        focus_last_ = active;
        focus_from_ = focus_anim_;
        focus_dur_ = focused ? 80.0f : 100.0f;
        focus_t0_   = std::chrono::steady_clock::now();
    }
    if (focus_anim_ != (active ? 1.0f : 0.0f)) {
        const float elapsed = std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - focus_t0_).count();
        const float t = std::clamp(elapsed / std::max(1.0f, focus_dur_), 0.0f, 1.0f);
        focus_anim_ = focus_from_ + ((active ? 1.0f : 0.0f) - focus_from_) * ui::easeOut(t);
    }
    const float fa = focus_anim_;

    const float card_x = x + horizontal_inset_;
    const float card_y = y + 6.0f;
    const float card_w = width - horizontal_inset_ * 2.0f;
    const float card_h = height - 12.0f;

    const ui::Palette& p = pal;
    const bool light = p.bg.r >= 0.5f;
    const bool oled = !light && p.bg.r < 0.01f;
    const float row_r = ui::radius::md;
    const NVGcolor focus_ring = pal.accent;          // #62C7F5
    const NVGcolor idle_bg = light ? ui::hex(0xFFFFFF)
                                   : (oled ? ui::hex(0x0C1015) : ui::hex(0x111821));
    const NVGcolor hover_bg = light ? ui::mix(p.surface, p.accent, 0.06f)
                                    : ui::hex(0x172432);
    const NVGcolor active_bg = light ? ui::mix(p.surface, p.accent, 0.16f)
                                     : ui::hex(0x20384B);
    const NVGcolor border_idle = light ? p.outline
                                       : (oled ? ui::hex(0x202C38) : ui::hex(0x233140));

    const bool marked = selected_ || playing_;
    NVGcolor idle_fill = marked ? active_bg : idle_bg;
    NVGcolor focus_fill = focused ? active_bg : hover_bg;
    if (quiet_focus_ && focused) {
        // 设置左栏分类：焦点只提亮填充，不画整行外框。
        focus_fill = marked ? ui::mix(active_bg, pal.accent, 0.10f)
                            : ui::mix(idle_bg, hover_bg, 0.55f);
    }
    NVGcolor fill = ui::mix(idle_fill, focus_fill, fa);
    if (!focused && !hovered && marked) fill = active_bg;
    ui::fillRoundRect(vg, card_x, card_y, card_w, card_h, row_r, fill);

    // 普通状态 1px 边框；焦点额外 2px #62C7F5 外框（不叠加光晕/左侧竖条）。
    if (!(focused && quiet_focus_)) {
        const float border_a = 1.0f - fa;
        if (border_a > 0.01f) {
            ui::strokeRoundRect(vg, card_x, card_y, card_w, card_h, row_r,
                                ui::rgba(border_idle, border_a), 1.0f);
        }
    }

    float content_x = 0.0f;
    if (has_thumb_) {
        float tw, th;
        if (thumb_w_ > 0.0f && thumb_h_ > 0.0f) {
            tw = thumb_w_;
            th = thumb_h_;
        } else {
            const float th_max = std::max(24.0f, card_h - 8.0f);
            tw = std::min(112.0f, th_max * 16.0f / 9.0f);
            th = tw * 9.0f / 16.0f;
        }
        const float tx = card_x + 14.0f;
        const float ty = card_y + (card_h - th) * 0.5f;
        ui::drawScene(vg, tx, ty, tw, th, 8.0f, 8.0f, 8.0f, 8.0f, thumb_);
        content_x = tx + tw + 16.0f;
    } else {
        const float tile = icon_tile_ > 0.0f
                               ? icon_tile_
                               : std::clamp(height - 26.0f, 30.0f, 42.0f);
        const float tile_x = card_x + 16.0f;
        const float tile_y = y + height * 0.5f - tile * 0.5f;
        ui::fillRoundRect(vg, tile_x, tile_y, tile, tile, 10.0f,
                          ui::mix(ui::rgba(p.surfaceRaised, 0.95f),
                                  ui::rgba(p.accent, 0.16f), fa));
        ui::drawIcon(vg, icon_, tile_x + tile * 0.5f, tile_y + tile * 0.5f, tile * 0.48f,
                     ui::mix(ui::rgba(p.textDim, 0.95f), p.accent, fa),
                     1.8f + 0.2f * fa);
        content_x = tile_x + tile + 14.0f;
    }

    if (!leading_.empty()) {
        const float lw = 72.0f;
        ui::textClipped(vg, content_x, y + height * 0.5f, ui::font::body(),
                        ui::mix(pal.textDim, pal.text, 0.55f + 0.45f * fa),
                        NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, leading_, lw - 4.0f,
                        ui::Weight::Strong);
        content_x += lw;
    }

    const float check_w = 26.0f;
    // P2-3：行内右箭头统一 20px，距右边界 24px。
    const float right_edge = card_x + card_w - 24.0f;
    const float check_x = right_edge - check_w;
    if (check_state_ >= 0) {
        const float cy = y + height * 0.5f;
        const float box = 18.0f;
        const float bx = check_x + (check_w - box) * 0.5f;
        const float by = cy - box * 0.5f;
        if (check_state_ > 0) {
            ui::fillRoundRect(vg, bx, by, box, box, 5.0f,
                              ui::mix(pal.surfaceSunken, pal.accent, 0.35f + 0.45f * fa));
            ui::drawIcon(vg, ui::Icon::Check, bx + box * 0.5f, cy, 6.5f,
                         pal.accentInk, 2.4f);
        } else {
            ui::fillRoundRect(vg, bx, by, box, box, 5.0f,
                              ui::rgba(pal.surfaceSunken, 0.9f));
            ui::strokeRoundRect(vg, bx, by, box, box, 5.0f,
                                ui::rgba(pal.outlineStrong, 1.0f), 1.5f);
        }
    }

    float content_right = right_edge - (chevron_ ? 28.0f : 0.0f)
                              - (check_state_ >= 0 ? check_w : 0.0f);
    if (playing_) {
        if (!playing_label_.empty()) {
            const float lw = ui::textWidth(vg, 12.0f, playing_label_);
            const float col = lw + 18.0f;
            ui::drawIcon(vg, ui::Icon::Play, content_right - col + 7.0f,
                         y + height * 0.5f, 14.0f, pal.accent, 2.0f);
            ui::text(vg, content_right, y + height * 0.5f, 12.0f, pal.accent,
                     NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, playing_label_,
                     ui::Weight::Strong);
            content_right -= col + 14.0f;
        } else {
            ui::drawIcon(vg, ui::Icon::Play, content_right - 7.0f,
                         y + height * 0.5f, 14.0f, pal.accent, 2.0f);
            content_right -= 14.0f + 16.0f;
        }
    }
    if (!value_.empty()) {
        const float vw = ui::textWidth(vg, ui::font::detail(), value_);
        // P2-3：设置项获得焦点时右侧值变 #62C7F5，未聚焦回到正文/次级文字色。
        NVGcolor vc = pal.textDim;
        if (focused) vc = pal.accent;
        else if (!value_accent_) vc = ui::rgba(pal.textMute, 0.9f);
        ui::text(vg, content_right, y + height * 0.5f, ui::font::detail(),
                 vc, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, value_);
        content_right -= vw + 18.0f;
    }
    float badge_right = content_right;
    const float badge_text_w = badge_.empty()
                                   ? 0.0f
                                   : ui::textWidth(vg, ui::font::detail(), badge_);
    float badge_w = badge_text_w + (badge_check_ ? 18.0f : 0.0f);
    if (!badge_.empty() && badge_tag_) {
        badge_w = ui::textWidth(vg, 12.0f, badge_) + 16.0f;
        const float tx = badge_right - badge_w;
        const float ty = y + height * 0.5f - 11.0f;
        ui::strokeRoundRect(vg, tx, ty, badge_w, 22.0f, 6.0f,
                            ui::rgba(pal.outline, 0.9f), 1.0f);
        ui::text(vg, tx + badge_w * 0.5f, y + height * 0.5f, 12.0f,
                 light ? pal.textDim : ui::hex(0xB4C2D0),
                 NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, badge_, ui::Weight::Strong);
        content_right -= badge_w + 16.0f;
    } else if (!badge_.empty()) {
        const float reserved = badge_check_ ? std::max(badge_w, 76.0f) : badge_w;
        const NVGcolor bc = badge_accent_
                                ? (light ? pal.accent : ui::hex(0x62C7F5))
                                : (light ? ui::mix(pal.textDim, pal.text, 0.4f)
                                         : ui::hex(0xB4C2D0));
        if (badge_check_) {
            ui::drawIcon(vg, ui::Icon::Check,
                         badge_right - badge_text_w - 18.0f + 7.0f,
                         y + height * 0.5f, 12.0f, bc, 2.2f);
        }
        ui::text(vg, badge_right, y + height * 0.5f, ui::font::detail(),
                 bc, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, badge_, ui::Weight::Strong);
        content_right -= reserved + 20.0f;
    }
    if (chevron_) {
        ui::drawIcon(vg, ui::Icon::ChevronRight, right_edge - 10.0f, y + height * 0.5f,
                     20.0f, ui::mix(pal.textMute, pal.accent, fa), 1.8f);
    }

    const float text_x = content_x;
    const float text_right = content_right - 16.0f;
    const float text_max = std::max(40.0f, text_right - text_x);
    const bool has_progress = progress_ >= 0.0f;
    const bool has_subtitle = !subtitle_.empty();
    const bool title_empty = title_.empty();
    const float centerY = y + height * 0.5f;

    const float title_fs = title_font_ > 0.0f ? title_font_ : ui::font::body();
    const float sub_fs = subtitle_font_ > 0.0f ? subtitle_font_ : ui::font::detail();
    const bool custom_text = title_font_ > 0.0f || subtitle_font_ > 0.0f;
    if (!title_empty) {
        float title_y;
        if (!has_subtitle) title_y = has_progress ? card_y + card_h * 0.42f : centerY;
        else if (has_progress) title_y = card_y + card_h * (custom_text ? 0.32f : 0.34f);
        else title_y = centerY - 10.0f;
        ui::textClipped(vg, text_x, title_y, title_fs, pal.text,
                        NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
                        title_, text_max, ui::Weight::Strong);
    }
    if (has_subtitle) {
        float sub_y;
        if (title_empty) sub_y = centerY;
        else if (has_progress) sub_y = card_y + card_h * (custom_text ? 0.57f : 0.60f);
        else sub_y = centerY + (custom_text ? 12.5f : 14.0f);
        ui::textClipped(vg, text_x, sub_y, sub_fs, pal.textDim,
                        NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, subtitle_, text_max);
    }

    if (has_progress) {
        const float pw = std::max(0.0f, text_right - text_x);
        const float bar_h = progress_thickness_ > 0.0f ? progress_thickness_ : 4.0f;
        const float py = card_y + card_h - progress_bottom_inset_ - bar_h;
        const NVGcolor track = light ? ui::rgba(pal.outlineStrong, 0.55f)
                                     : ui::hex(0x536170);
        const NVGcolor played = light ? pal.accent : ui::hex(0x62C7F5);
        ui::fillRoundRect(vg, text_x, py, pw, bar_h, bar_h * 0.5f, track);
        ui::fillRoundRect(vg, text_x, py, pw * std::clamp(progress_, 0.0f, 1.0f),
                          bar_h, bar_h * 0.5f, played);
    }

    if (focused && !quiet_focus_) {
        ui::strokeRoundRect(vg, card_x - 1.0f, card_y - 1.0f, card_w + 2.0f,
                            card_h + 2.0f, row_r + 1.0f, focus_ring, 2.0f);
    }
}

// ─────────────────────────────────────────────────────────────────────────

void styleScrollingFrame(brls::ScrollingFrame* scroller, bool bottom_fade) {
    if (!scroller) return;
    // 指示器是 ScrollingFrame 在构造时加进去的唯一一个 Rectangle 子视图。
    // 颜色保持纯白，透明度由 ScrollingFrame 自己按 18%/42% 控制。
    const auto& pal = ui::palette();
    const NVGcolor indicator = pal.bg.r < 0.5f ? nvgRGBA(255, 255, 255, 255)
                                               : ui::hex(0x526477, 1.0f);
    for (auto* child : scroller->getChildren()) {
        if (auto* rect = dynamic_cast<brls::Rectangle*>(child)) {
            rect->setColor(indicator);
        }
    }
    if (bottom_fade) {
        scroller->setBottomFade(true, ui::palette().bg);
    }
}

SectionHeader::SectionHeader(std::string title) : title_(std::move(title)) {
    this->setAxis(brls::Axis::ROW);
    this->setWidthPercentage(100.0f);
    this->setHeight(HEIGHT);
    this->setFocusable(false);
}

void SectionHeader::draw(NVGcontext* vg, float x, float y, float width, float height,
                         brls::Style style, brls::FrameContext* ctx) {
    (void)style;
    (void)ctx;
    const auto& pal = ui::palette();
    // 分组标题在掌机距离下也要清楚：15px 字（1.5x 截图约 23px）+ 提亮的
    // 次级文字色；浅色主题用深蓝灰而不是淡灰，避免像禁用状态。
    const bool light_bg = pal.bg.r > 0.5f;
    // P1-1 文字角色：分组标题用正文色（深 #B4C2D0 / 浅 #53687A）。
    const NVGcolor title_color = light_bg ? ui::hex(0x53687A) : ui::hex(0xB4C2D0);
    const float baseline = y + height - 10.0f;
    // 装饰线与内容区左边缘对齐，标题相对装饰线缩进 10dp。
    ui::fillRoundRect(vg, x, baseline - 7.0f, 3.5f, 14.0f, 1.75f,
                      ui::rgba(pal.accent, 0.9f));
    nvgFontFaceId(vg, brls::Application::getDefaultFont());
    nvgTextLetterSpacing(vg, 0.4f);
    ui::textClipped(vg, x + 10.0f, baseline, 16.0f, title_color,
                    NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, title_,
                    std::max(40.0f, width - 40.0f), ui::Weight::Strong);
    nvgTextLetterSpacing(vg, 0.0f);
}

// ─────────────────────────────────────────────────────────────────────────

EmptyState::EmptyState(ui::Icon icon, std::string title, std::string hint)
    : icon_(icon), title_(std::move(title)), hint_(std::move(hint)) {
    this->setAxis(brls::Axis::COLUMN);
    this->setWidthPercentage(100.0f);
    this->setHeight(260.0f);
    this->setFocusable(false);
    this->setHideHighlight(true);
}

void EmptyState::setAction(std::string label, std::function<void()> on_action, ui::Icon icon) {
    action_label_ = std::move(label);
    action_cb_ = std::move(on_action);
    action_icon_ = icon;
    action_enabled_ = true;
    if (!action_focusable_) {
        action_focusable_ = true;
        this->setFocusable(true);
        this->addGestureRecognizer(new brls::TapGestureRecognizer(
            [this](brls::TapGestureStatus status, brls::Sound* sound) {
                if (sound) *sound = brls::SOUND_CLICK;
                if (status.state != brls::GestureState::END) return;
                const float lx = status.position.x - this->getX();
                const float ly = status.position.y - this->getY();
                if (!inActionButton(lx, ly, this->getWidth(), this->getHeight())) return;
                if (action_cb_) action_cb_();
            }));
        this->registerClickAction([this](brls::View*) {
            if (action_cb_) action_cb_();
            return true;
        });
    }
}

bool EmptyState::inActionButton(float lx, float ly, float width, float height) const {
    if (!action_enabled_ || !action_cb_ || action_label_.empty()) return false;
    NVGcontext* vg = brls::Application::getNVGContext();
    if (!vg) return false;
    const float tw = ui::textWidth(vg, ui::font::detail(), action_label_);
    const float bw = std::clamp(tw + 64.0f, 180.0f, std::max(180.0f, width - 80.0f));
    const float bx = width * 0.5f - bw * 0.5f;
    const float by = height - 64.0f;
    return lx >= bx && lx <= bx + bw && ly >= by && ly <= by + 44.0f;
}

void EmptyState::draw(NVGcontext* vg, float x, float y, float width, float height,
                      brls::Style style, brls::FrameContext* ctx) {
    const auto& pal = ui::palette();
    const float cx = x + width * 0.5f;
    const bool has_btn = action_enabled_ && action_cb_ && !action_label_.empty();
    const float cy = y + height * 0.5f - (has_btn ? 42.0f : 24.0f);

    // 空态容器：低对比虚线框 + 微弱表面（与列表卡片区分，读起来是「这里还没有内容」）
    if (width > 120.0f && height > 120.0f) {
        ui::fillRoundRect(vg, x + 16.0f, y + 10.0f, width - 32.0f, height - 20.0f,
                          ui::radius::lg, ui::rgba(pal.surface, 0.38f));
        ui::strokeRoundRect(vg, x + 16.0f, y + 10.0f, width - 32.0f, height - 20.0f,
                            ui::radius::lg, ui::rgba(pal.outline, 0.55f), 1.0f);
    }
    ui::fillCircle(vg, cx, cy - 34.0f, 38.0f, ui::rgba(pal.surfaceRaised, 0.95f));
    ui::strokeCircle(vg, cx, cy - 34.0f, 38.0f, ui::rgba(pal.outline, 0.9f), 1.0f);
    ui::drawIcon(vg, icon_, cx, cy - 34.0f, 32.0f, ui::rgba(pal.accent, 0.9f), 1.8f);

    ui::textClipped(vg, cx, cy + 22.0f, ui::font::title(), pal.text,
                    NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, title_,
                    std::max(60.0f, width - 40.0f));

    // 说明文字允许用 \n 手动断行：中文没有空格，自动折行容易断在
    // 半个词上；这里由调用方控制断点更可靠。
    float line_y = cy + 52.0f;
    size_t start = 0;
    while (start <= hint_.size()) {
        const size_t nl = hint_.find('\n', start);
        const std::string line = hint_.substr(start, nl == std::string::npos
                                                        ? std::string::npos
                                                        : nl - start);
        if (!line.empty())
            ui::text(vg, cx, line_y, ui::font::caption(),
                     ui::rgba(pal.textDim, 0.85f),
                     NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, line);
        line_y += 20.0f;
        if (nl == std::string::npos) break;
        start = nl + 1;
    }

    if (has_btn) {
        const float tw = ui::textWidth(vg, ui::font::detail(), action_label_);
        const float bw = std::clamp(tw + 64.0f, 180.0f, std::max(180.0f, width - 80.0f));
        const float bh = 44.0f;
        const float bx = cx - bw * 0.5f;
        const float by = y + height - 58.0f;
        const bool focused = this->isFocused();
        ui::fillRoundRect(vg, bx, by, bw, bh, bh * 0.5f, pal.accent);
        if (focused) {
            ui::strokeRoundRect(vg, bx - 2.0f, by - 2.0f, bw + 4.0f, bh + 4.0f,
                                bh * 0.5f + 2.0f, pal.accent, 2.0f);
        }
        const float is = 15.0f;
        const float text_w = tw;
        const float total_w = is + 7.0f + text_w;
        float tx = cx - total_w * 0.5f;
        if (action_icon_ != ui::Icon::None) {
            ui::drawIcon(vg, action_icon_, tx + is * 0.5f, by + bh * 0.5f, is,
                         pal.accentInk, 2.0f);
            tx += is + 7.0f;
        }
        ui::text(vg, tx, by + bh * 0.5f, ui::font::detail(), pal.accentInk,
                 NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, action_label_, ui::Weight::Strong);
    }
    brls::Box::draw(vg, x, y, width, height, style, ctx);
}

} // namespace muvik
