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
    const bool focused = this->isFocused();
    const bool hovered = ui::isMouseHovered(this);
    const bool active = focused || hovered;

    // ── 焦点过渡插值 ──
    //
    // focus_anim_ 是 0..1 的「选中程度」，所有选中态视觉都乘它，
    // 这样底色、光晕、图标颜色会一起渐变，而不是各自跳变。
    //
    // 起点重算的条件是「选中态变了」。用上一帧的 focus_last_ 比较，
    // 而不是自己存一个定时器：视图被重建时（切标签、重新扫描）会得到
    // 一个新对象，动画自然从头开始，不会残留半截状态。
    if (active != focus_last_) {
        focus_last_ = active;
        focus_from_ = focus_anim_;              // 从当前值继续，支持中途反向
        focus_t0_   = std::chrono::steady_clock::now();
    }
    if (focus_anim_ != (active ? 1.0f : 0.0f)) {
        const float elapsed = std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - focus_t0_).count();
        const float t = std::clamp(elapsed / 120.0f, 0.0f, 1.0f);
        focus_anim_ = focus_from_ + ((active ? 1.0f : 0.0f) - focus_from_) * ui::easeOut(t);
    }
    const float fa = focus_anim_;

    // 卡片：左右各留 14，上下各留 6 —— 相邻两行之间有 12px 空隙，
    // 卡片才会「浮」起来，而不是像表格一样贴在一起。
    const float card_x = x + horizontal_inset_;
    const float card_y = y + 6.0f;
    const float card_w = width - horizontal_inset_ * 2.0f;
    const float card_h = height - 12.0f;

    // 选中态背景：提亮一档并融入 8% 主题色。旧版混 16% 强调色在深色底上
    // 偏蓝发灰，选中行像一块「被染色的塑料」；新视觉靠表面明度 + 描边 +
    // 左侧短条表达焦点，强调色只做点到为止的着色。
    const ui::Palette& p = pal;
    const float row_r = ui::radius::md;
    // 选中与焦点是两套独立信息：
    //   · 选中项始终保持强调色底 + 左侧短条（焦点移到别处也不会丢）
    //   · 焦点只提亮一档 + 2px 强调色描边，不再把选中底色冲成普通行
    const NVGcolor idle_fill = playing_ ? ui::rgba(p.accent, 0.13f)
                             : selected_ ? ui::rgba(p.accent, 0.14f)
                             : ui::mix(p.surface, p.bg, 0.22f);
    const NVGcolor focus_fill = playing_ ? ui::rgba(p.accent, 0.19f)
                              : selected_ ? ui::rgba(p.accent, 0.22f)
                              : ui::mix(p.surfaceRaised, p.accent, 0.045f);
    ui::fillRoundRect(vg, card_x, card_y, card_w, card_h, row_r,
                      ui::mix(idle_fill, focus_fill, fa));

    // 普通行只留很淡的边界；选中行与聚焦行由强调色承担。
    ui::strokeRoundRect(vg, card_x, card_y, card_w, card_h, row_r,
                        ui::rgba(p.outline, 0.55f * (1.0f - fa)), 1.0f);
    if ((selected_ || playing_) && fa <= 0.01f) {
        ui::strokeRoundRect(vg, card_x, card_y, card_w, card_h, row_r,
                            ui::rgba(p.accent, playing_ ? 0.28f : 0.42f), 1.0f);
    }
    // 左侧短条只标记「选中」；焦点不再额外复制一条竖条或外发光。
    if (selected_) {
        const float bar_a = std::max(0.75f, fa);
        const float bar_h = 26.0f * bar_a;
        ui::fillRoundRect(vg, card_x + 4.0f, y + height * 0.5f - bar_h * 0.5f,
                          3.0f, bar_h, 1.5f, ui::rgba(p.accent, bar_a));
    }
    // 左侧：16:9 缩略图或类型图标块。
    // 缩略图的宽度固定 96（16:9 → 54 高），行高 76 里放得下；
    // 不用百分比 —— 列表在窄窗口下会让缩略图缩到认不出的尺寸。
    float content_x = 0.0f;
    if (has_thumb_) {
        // 16:9 缩略图按卡片可用高度自适应：行高 76 时约 100×56，
        // 剧集页等更矮的行不会把缩略图顶出卡片上下边界。
        // 显式尺寸（播放列表抽屉 80×45）优先。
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
        // 不再给缩略图单独画焦点框：外层行卡已有 2px 强调色描边，
        // 两层蓝框在历史/剧集列表里会显得像重复渲染。
        content_x = tx + tw + 16.0f;
    } else {
        // 类型图标块：随行高自适应（对话框里的行更矮，图标也要跟着收）。
        // 用「圆角方形 + 极淡表面」而不是彩色块：设置/文件页一屏十几行，
        // 每行一块彩色方块会变成糖果盒。
        const float tile = std::clamp(height - 26.0f, 30.0f, 42.0f);
        const float tile_x = card_x + 16.0f;
        const float tile_y = y + height * 0.5f - tile * 0.5f;
        ui::fillRoundRect(vg, tile_x, tile_y, tile, tile, 10.0f,
                          ui::mix(ui::rgba(p.surfaceRaised, 0.95f),
                                  ui::rgba(p.accentSoft.r > 0 ? p.accent : p.accent, 0.16f), fa));
        ui::drawIcon(vg, icon_, tile_x + tile * 0.5f, tile_y + tile * 0.5f, tile * 0.48f,
                     ui::mix(ui::rgba(p.textDim, 0.86f), p.accent, fa),
                     1.8f + 0.2f * fa);
        content_x = tile_x + tile + 14.0f;
    }

    // 固定宽度的前导字段（剧集集号等）：64dp 独立列，不随标题长度漂移。
    if (!leading_.empty()) {
        const float lw = 64.0f;
        ui::textClipped(vg, content_x, y + height * 0.5f, ui::font::detail(),
                        ui::mix(ui::rgba(pal.textDim, 0.95f), pal.accent, fa * 0.65f),
                        NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, leading_, lw - 4.0f,
                        ui::Weight::Strong);
        content_x += lw;
    }

    // 勾选框：放在最右，比角标更靠外。
    //
    // 只在多选场景显示（check_state_ >= 0）。位置固定在右端而不是紧贴标题，
    // 是因为一列里各条标题长度差别很大 —— 贴着标题会让勾选框参差不齐，
    // 扫一眼看不出哪些勾了。
    const float check_w = 26.0f;
    const float right_edge = card_x + card_w - 18.0f;
    const float check_x = right_edge - check_w;
    if (check_state_ >= 0) {
        const float cy = y + height * 0.5f;
        const float box = 18.0f;
        const float bx = check_x + (check_w - box) * 0.5f;
        const float by = cy - box * 0.5f;
        if (check_state_ > 0) {
            ui::fillRoundRect(vg, bx, by, box, box, 5.0f,
                              ui::mix(pal.surfaceSunken, pal.accent,
                                      0.35f + 0.45f * fa));
            ui::drawIcon(vg, ui::Icon::Check, bx + box * 0.5f, cy, 6.5f,
                         pal.accentInk, 2.4f);
        } else {
            // 未勾选：只画描边。用 surfaceSunken 打底与背景分离，
            // 否则纯描边在深色卡片上几乎看不见。
            ui::fillRoundRect(vg, bx, by, box, box, 5.0f,
                              ui::rgba(pal.surfaceSunken, 0.9f));
            ui::strokeRoundRect(vg, bx, by, box, box, 5.0f,
                                ui::rgba(pal.outlineStrong, 1.0f), 1.5f);
        }
    }

    // 右侧：当前播放图标 + 当前值（强调色/次级色）+ 状态 badge + 指示箭头
    const float right = card_x + card_w - 16.0f;
    float content_right = right - (chevron_ ? 22.0f : 0.0f)
                              - (check_state_ >= 0 ? check_w : 0.0f);
    if (playing_) {
        // 当前播放只留右侧 14dp 冰蓝播放图标，不再堆长文案或左侧蓝条。
        ui::drawIcon(vg, ui::Icon::Play, content_right - 7.0f,
                     y + height * 0.5f, 14.0f, pal.accent, 2.0f);
        content_right -= 14.0f + 16.0f;
    }
    if (!value_.empty()) {
        const float vw = ui::textWidth(vg, ui::font::detail(), value_);
        ui::text(vg, content_right, y + height * 0.5f, ui::font::detail(),
                 value_accent_ ? ui::rgba(p.accent, 0.95f)
                               : ui::rgba(pal.textDim, 0.95f),
                 NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, value_);
        content_right -= vw + 18.0f;
    }
    float badge_right = content_right;
    const float badge_text_w = badge_.empty()
                                   ? 0.0f
                                   : ui::textWidth(vg, ui::font::detail(), badge_);
    const float badge_w = badge_text_w + (badge_check_ ? 18.0f : 0.0f);
    if (!badge_.empty()) {
        const NVGcolor bc = badge_accent_ || badge_check_
                                ? ui::rgba(p.accent, 0.96f)
                                : ui::mix(pal.textDim, pal.text, fa * 0.30f);
        if (badge_check_) {
            ui::drawIcon(vg, ui::Icon::Check, badge_right - badge_w + 7.0f,
                         y + height * 0.5f, 12.0f, bc, 2.2f);
        }
        ui::text(vg, badge_right, y + height * 0.5f, ui::font::detail(),
                 bc, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE, badge_, ui::Weight::Strong);
        content_right -= badge_w + 20.0f;
    }
    if (chevron_) {
        ui::drawIcon(vg, ui::Icon::ChevronRight, right - 7.0f, y + height * 0.5f, 16.0f,
                     ui::mix(ui::rgba(pal.textMute, 0.8f), pal.accent, fa), 1.8f);
    }

    // 文字区
    const float text_x = content_x;
    const float text_right = content_right - 16.0f;
    const float text_max = std::max(40.0f, text_right - text_x);
    const bool has_progress = progress_ >= 0.0f;
    const bool has_subtitle = !subtitle_.empty();

    const float title_y = has_subtitle
        ? (y + height * 0.5f - (has_progress ? 12.0f : 9.0f))
        : (y + height * 0.5f);

    if (!title_.empty()) {
        ui::textClipped(vg, text_x, title_y,
                        ui::font::body(), pal.text,
                        NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE,
                        title_, text_max, ui::Weight::Strong);
    }
    if (has_subtitle) {
        ui::textClipped(vg, text_x, y + height * 0.5f + (has_progress ? 12.0f : 15.0f),
                        ui::font::caption(), ui::rgba(pal.textDim, 0.86f),
                        NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, subtitle_, text_max);
    }

    // 续播进度：贴卡片底部内侧，细到不抢文字，但一眼能看到「看了多少」
    if (has_progress) {
        const float pw = std::max(0.0f, text_right - text_x);
        // 进度条距卡片底边 9（1.5x 截图约 13.5px），不再贴边。
        const float py = card_y + card_h - 9.0f;
        ui::fillRoundRect(vg, text_x, py, pw, 3.0f, 1.5f,
                          ui::rgba(pal.text, 0.12f));
        ui::fillRoundRect(vg, text_x, py, pw * std::clamp(progress_, 0.0f, 1.0f), 3.0f,
                          1.5f, ui::rgba(pal.accent, 0.95f));
    }
    // 焦点描边最后画，保证不被缩略图/文字/进度条盖住。
    // 鼠标悬停 1.5dp 蓝色边框；键盘/手柄焦点 2dp 高亮描边。
    if (fa > 0.01f) {
        ui::strokeRoundRect(vg, card_x, card_y, card_w, card_h, row_r,
                            ui::rgba(p.accent, fa), focused ? 2.0f : 1.5f);
    }
}

// ─────────────────────────────────────────────────────────────────────────

void styleScrollingFrame(brls::ScrollingFrame* scroller) {
    if (!scroller) return;
    // 指示器是 ScrollingFrame 在构造时加进去的唯一一个 Rectangle 子视图。
    for (auto* child : scroller->getChildren()) {
        if (auto* rect = dynamic_cast<brls::Rectangle*>(child)) {
            rect->setColor(nvgRGBA(255, 255, 255, 24));
        }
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
    const NVGcolor title_color = light_bg ? ui::hex(0x526477) : ui::hex(0xACBDCC);
    const float baseline = y + height - 12.0f;
    // 装饰线与内容区左边缘对齐，标题相对装饰线缩进 10dp。
    ui::fillRoundRect(vg, x, baseline - 7.0f, 3.5f, 14.0f, 1.75f,
                      ui::rgba(pal.accent, 0.9f));
    nvgFontFaceId(vg, brls::Application::getDefaultFont());
    nvgTextLetterSpacing(vg, 0.4f);
    ui::textClipped(vg, x + 10.0f, baseline, 15.0f, title_color,
                    NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, title_,
                    std::max(40.0f, width - 40.0f));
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
            ui::drawFocusGlow(vg, bx, by, bw, bh, bh * 0.5f, ui::rgba(pal.accent, 0.9f));
            ui::strokeRoundRect(vg, bx - 2.0f, by - 2.0f, bw + 4.0f, bh + 4.0f,
                                bh * 0.5f + 2.0f, pal.text, 2.0f);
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
