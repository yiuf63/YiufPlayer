#include <string>
#include <vector>
#include "view/media_folder_card.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>

#include <borealis.hpp>
#include <borealis/core/touch/tap_gesture.hpp>

#include "ui/design.hpp"
#include "ui/scene_tile.hpp"
#include "view/media_thumb.hpp"
#include "ui/icons.hpp"
#include "utils/i18n.hpp"

namespace muvik {

namespace {

// 卡片内缩：左右 8、上 2、下 8。相邻两张卡各让 8，缝就是 16 ——
// 与列表卡片（MediaCell 左右各 14）同一个思路：卡片自己让边，
// 排布容器不需要知道间距。
constexpr float INSET_TOP = 2.0f;
constexpr float INSET_BOTTOM = 8.0f;

void fillRoundedVarying(NVGcontext* vg, float x, float y, float w, float h,
                        float tl, float tr, float br, float bl, NVGcolor color) {
    nvgBeginPath(vg);
    nvgRoundedRectVarying(vg, x, y, w, h, tl, tr, br, bl);
    nvgFillColor(vg, color);
    nvgFill(vg);
}

} // namespace

MediaFolderCard::MediaFolderCard(std::string name, std::string path,
                                 std::vector<MediaItem> covers,
                                 int video_count, int audio_count)
    : name_(std::move(name)), path_(std::move(path)),
      covers_(std::move(covers)), videos_(video_count), audios_(audio_count) {
    this->setFocusable(true);
    this->setHideHighlight(true);   // 焦点由我们自己画
    this->setHeight(HEIGHT);
    // 自定义点击：右上角 ··· 命中时打开选项菜单；触屏长按 450ms 也打开
    // 同一菜单；其余情况才执行 A 键动作（进入文件夹）。
    this->addGestureRecognizer(new brls::TapGestureRecognizer(
        [this](brls::TapGestureStatus status, brls::Sound* sound) {
            if (status.state == brls::GestureState::UNSURE ||
                status.state == brls::GestureState::START) {
                press_t0_ = std::chrono::steady_clock::now();
                menu_press_ = menuShown() &&
                    hitMenu(status.position.x - this->getX(),
                            status.position.y - this->getY());
                brls::Application::giveFocus(this);
                return;
            }
            if (status.state != brls::GestureState::END) return;
            const float held_ms = std::chrono::duration<float, std::milli>(
                std::chrono::steady_clock::now() - press_t0_).count();
            const bool on_menu = menu_press_ ||
                (menuShown() && hitMenu(status.position.x - this->getX(),
                                        status.position.y - this->getY()));
            if (on_menu || held_ms >= 450.0f) {
                if (on_options_) on_options_();
                if (sound) *sound = brls::SOUND_CLICK;
                return;
            }
            for (auto& action : this->getActions()) {
                if (action->getType() != brls::ACTION_GAMEPAD ||
                    action->getButton() != brls::BUTTON_A) continue;
                if (!action->isAvailable()) continue;
                if (action->getActionListener()(this) && sound)
                    *sound = action->getSound();
                return;
            }
        }));
}

bool MediaFolderCard::menuShown() {
    return this->isFocused() || ui::isMouseHovered(this);
}

bool MediaFolderCard::hitMenu(float lx, float ly) {
    const float cx = inset_left_;
    const float cw = this->getWidth() - inset_left_ - inset_right_;
    const float bx = cx + cw - 10.0f - 32.0f;
    const float by = 2.0f + 10.0f;
    // 视觉 32dp，热区 40dp（四周各外扩 4）。
    return lx >= bx - 4.0f && lx <= bx + 36.0f &&
           ly >= by - 4.0f && ly <= by + 36.0f;
}

void MediaFolderCard::draw(NVGcontext* vg, float x, float y, float width, float height,
                           brls::Style style, brls::FrameContext* ctx) {
    (void)style;
    (void)ctx;
    if (width < 96.0f || height < 96.0f) return;

    const auto& pal = ui::palette();
    const bool focused = this->isFocused();
    const bool hovered = ui::isMouseHovered(this);

    const float cx = x + inset_left_;
    const float cy = y + INSET_TOP;
    const float cw = width - inset_left_ - inset_right_;
    const float ch = height - INSET_TOP - INSET_BOTTOM;
    const float thumbH = ch;   // 整图铺满，文字叠印在上面
    const float r = ui::radius::md;

    // 底板只在没有缩略图时可见（有图时整图会盖住它）。
    // 保留是为了 n==0 的空目录仍有形体。
    ui::fillRoundRect(vg, cx, cy, cw, ch, r,
                      focused ? ui::mix(pal.surfaceRaised, pal.accent, 0.16f)
                              : (hovered ? ui::mix(pal.surfaceRaised, pal.accent, 0.06f)
                                         : pal.surface));

    const size_t n = covers_.size();
    if (n == 0) {
        // 空目录：一块凹陷底 + 一枚文件夹图标。
        // 只铺一块纯色，读起来像「缩略图没加载出来」；放图标才说明
        // 「这里本来就没有东西」。
        fillRoundedVarying(vg, cx, cy, cw, thumbH, r, r, 0.0f, 0.0f, pal.surfaceSunken);
        const float iconSize = std::min(34.0f, thumbH * 0.34f);
        ui::drawIcon(vg, ui::Icon::Folder, cx + cw * 0.5f, cy + thumbH * 0.5f, iconSize,
                     ui::rgba(pal.textMute, 0.55f), 1.7f);
    } else {
        // v4：单张主图铺满卡片（其他条目的画面不再拼成四宫格——
        // 多部片的剧照拼在一起容易变成杂乱的壁纸，主图 + 计数角标更清晰）。
        ui::drawScene(vg, cx, cy, cw, thumbH, r, r, r, r,
                      sceneSpecFor(covers_[0]));
    }

    // ── 文字叠印在图上（对齐设计稿）──
    //
    // 原来文字在独立的深色区域里（图在上、字在下）。视觉评审：
    //「设计稿是无外框感的全尺寸单张封面，文字直接叠加在图片左下方，
    //  更具流媒体质感」。
    //
    // 叠印之后必须压一层底部渐变，否则浅色画面上文字读不出来 ——
    // 这与续播区遇到的是同一类问题。
    {
        const float scrim_h = ch * 0.48f;
        NVGpaint g = nvgLinearGradient(vg, 0, cy + ch - scrim_h, 0, cy + ch,
                                       nvgRGBAf(0, 0, 0, 0.0f),
                                       nvgRGBAf(0, 0, 0, 0.88f));
        nvgBeginPath(vg);
        // 只给下方两个角倒角；整块矩形会盖住图片的圆角，露出黑色直角。
        nvgRoundedRectVarying(vg, cx, cy + ch - scrim_h, cw, scrim_h,
                              0.0f, 0.0f, r, r);
        nvgFillPaint(vg, g);
        nvgFill(vg);
    }

    const float tx = cx + 14.0f;
    const float maxW = cw - 28.0f;

    std::string sub;
    if (videos_ > 0) sub += std::to_string(videos_) + " " + i18n::tr("common.videos", "视频");
    if (audios_ > 0) {
        if (!sub.empty()) sub += " · ";
        sub += std::to_string(audios_) + " " + i18n::tr("common.audios", "音乐");
    }
    if (sub.empty()) sub = i18n::tr("common.empty", "空文件夹");

    // 副标题在下、主标题在上，都贴卡片底部
    const float sub_y = cy + ch - 16.0f;
    const float title_y = sub_y - 22.0f;

    // 叠印在图片上的副标题固定浅色，不随浅色主题反转成深字。
    ui::textClipped(vg, tx, sub_y, ui::font::caption(),
                    ui::rgba(ui::hex(0xE6ECF2), 0.92f),
                    NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, sub, maxW);

    ui::textClipped(vg, tx, title_y, ui::font::title(),
                    ui::hex(0xFFFFFF),
                    NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, name_, maxW,
                    ui::Weight::Strong);

    // 未聚焦：一圈极淡界线把卡片从页面底上托出来；聚焦：强调色描边
    // + 克制的柔光。旧版聚焦光晕过强，近看像一圈发光灯带。
    if (focused) {
        ui::drawFocusGlow(vg, cx, cy, cw, ch, r, ui::rgba(pal.accent, 0.9f));
        ui::strokeRoundRect(vg, cx, cy, cw, ch, r, ui::rgba(pal.accent, 0.95f), 2.0f);
    } else if (hovered) {
        // 鼠标悬停：1.5dp 蓝色边框（不抢导航焦点）。
        ui::strokeRoundRect(vg, cx, cy, cw, ch, r, ui::rgba(pal.accent, 0.85f), 1.5f);
    } else {
        ui::strokeRoundRect(vg, cx, cy, cw, ch, r, ui::rgba(pal.outline, 0.55f), 1.0f);
    }

    // 右上角 ··· 选项按钮：悬停或键盘/手柄聚焦时 100ms 淡入；
    // 32dp 圆形 70% 黑底 + 白色三点，不改变卡片尺寸。
    {
        const bool show_menu = focused || hovered;
        if (show_menu != menu_last_) {
            menu_last_ = show_menu;
            menu_from_ = menu_anim_;
            menu_t0_ = std::chrono::steady_clock::now();
        }
        const float target = show_menu ? 1.0f : 0.0f;
        if (menu_anim_ != target) {
            const float elapsed = std::chrono::duration<float, std::milli>(
                std::chrono::steady_clock::now() - menu_t0_).count();
            const float t = std::clamp(elapsed / 100.0f, 0.0f, 1.0f);
            menu_anim_ = menu_from_ + (target - menu_from_) * ui::easeOut(t);
        }
        if (menu_anim_ > 0.01f) {
            const float bx = cx + cw - 10.0f - 32.0f;
            const float by = cy + 10.0f;
            ui::fillRoundRect(vg, bx, by, 32.0f, 32.0f, 16.0f,
                              ui::hex(0x000000, 0.70f * menu_anim_));
            for (float dx : {-6.0f, 0.0f, 6.0f}) {
                ui::fillCircle(vg, bx + 16.0f + dx, by + 16.0f, 1.8f,
                               ui::hex(0xFFFFFF, menu_anim_));
            }
        }
    }
}

} // namespace muvik
