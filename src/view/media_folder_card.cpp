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
constexpr float INSET_X = 8.0f;
constexpr float INSET_TOP = 2.0f;
constexpr float INSET_BOTTOM = 8.0f;
constexpr float GAP = 2.0f;          // 四宫格的缝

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
    this->addGestureRecognizer(new brls::TapGestureRecognizer(this));
}

void MediaFolderCard::draw(NVGcontext* vg, float x, float y, float width, float height,
                           brls::Style style, brls::FrameContext* ctx) {
    (void)style;
    (void)ctx;
    if (width < 96.0f || height < 96.0f) return;

    const auto& pal = ui::palette();
    const bool focused = this->isFocused();

    const float cx = x + INSET_X;
    const float cy = y + INSET_TOP;
    const float cw = width - INSET_X * 2.0f;
    const float ch = height - INSET_TOP - INSET_BOTTOM;
    const float thumbH = ch;   // 整图铺满，文字叠印在上面
    const float r = ui::radius::lg;

    // 底板只在没有缩略图时可见（有图时整图会盖住它）。
    // 保留是为了 n==0 的空目录仍有形体。
    ui::fillRoundRect(vg, cx, cy, cw, ch, r,
                      focused ? ui::mix(pal.surfaceRaised, pal.accent, 0.16f) : pal.surface);

    const size_t n = covers_.size();
    if (n == 0) {
        // 空目录：一块凹陷底 + 一枚文件夹图标。
        // 只铺一块纯色，读起来像「缩略图没加载出来」；放图标才说明
        // 「这里本来就没有东西」。
        fillRoundedVarying(vg, cx, cy, cw, thumbH, r, r, 0.0f, 0.0f, pal.surfaceSunken);
        const float iconSize = std::min(34.0f, thumbH * 0.34f);
        ui::drawIcon(vg, ui::Icon::Folder, cx + cw * 0.5f, cy + thumbH * 0.5f, iconSize,
                     ui::rgba(pal.textMute, 0.55f), 1.7f);
    } else if (n == 1) {
        // 只有一项：整张给它，不切成四格 —— 切了会读成「还有四部」
        ui::drawScene(vg, cx, cy, cw, thumbH, r, r, 0.0f, 0.0f, sceneSpecFor(covers_[0]));
    } else if (n < 4) {
        // 2–3 项：等分竖条。
        // 保留四宫格的空位会被读成「这里有东西没加载出来」—— 空格子比
        // 少一格更像故障。宁可换成另一种排布，也不留洞。
        const float tw = (cw - GAP * static_cast<float>(n - 1)) / static_cast<float>(n);
        for (size_t i = 0; i < n; ++i) {
            const float tx = cx + static_cast<float>(i) * (tw + GAP);
            ui::drawScene(vg, tx, cy, tw, thumbH,
                          i == 0 ? r : 0.0f, i + 1 == n ? r : 0.0f, 0.0f, 0.0f,
                          sceneSpecFor(covers_[i]));
        }
    } else {
        const float hw = (cw - GAP) * 0.5f;
        const float hh = (thumbH - GAP) * 0.5f;
        const float xs[2] = {cx, cx + hw + GAP};
        const float ys[2] = {cy, cy + hh + GAP};
        // 只有贴在卡片顶角的格子需要圆角
        const float tls[4] = {r, 0.0f, 0.0f, 0.0f};
        const float trs[4] = {0.0f, r, 0.0f, 0.0f};
        for (int i = 0; i < 4; ++i) {
            const MediaItem& item = covers_[static_cast<size_t>(i)];
            ui::drawScene(vg, xs[i % 2], ys[i / 2], hw, hh, tls[i], trs[i], 0.0f, 0.0f,
                          sceneSpecFor(item));
        }
    }

    // 计数角标：数字是这一屏最有信息量的东西（「这个桶里有多少」）。
    // 0 不画 —— 空卡片上挂个「0」，像在提醒用户这里出了问题。
    if (videos_ + audios_ > 0) {
        char buf[24];
        std::snprintf(buf, sizeof(buf), "%d", videos_ + audios_);
        const std::string count = buf;
        const float bw = std::max(24.0f, ui::textWidth(vg, ui::font::caption(), count) + 14.0f);
        const float bx = cx + cw - 10.0f - bw;
        const float by = cy + 10.0f;
        ui::fillRoundRect(vg, bx, by, bw, 22.0f, 11.0f, ui::hex(0x000000, 0.58f));
        ui::strokeRoundRect(vg, bx, by, bw, 22.0f, 11.0f, ui::rgba(pal.text, 0.16f), 1.0f);
        ui::text(vg, bx + bw * 0.5f, by + 11.0f, ui::font::caption(), pal.text,
                 NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, count, ui::Weight::Strong);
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
        const float scrim_h = ch * 0.52f;
        NVGpaint g = nvgLinearGradient(vg, 0, cy + ch - scrim_h, 0, cy + ch,
                                       nvgRGBAf(0, 0, 0, 0.0f),
                                       nvgRGBAf(0, 0, 0, 0.88f));
        nvgBeginPath(vg);
        nvgRect(vg, cx, cy + ch - scrim_h, cw, scrim_h);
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

    ui::textClipped(vg, tx, sub_y, ui::font::caption(),
                    ui::rgba(pal.textDim, 0.95f),
                    NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, sub, maxW);

    ui::textClipped(vg, tx, title_y, ui::font::title(),
                    ui::hex(0xFFFFFF),
                    NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, name_, maxW,
                    ui::Weight::Strong);

    // 未聚焦：一圈极淡界线把卡片从页面底上托出来；聚焦：强调色描边
    // + 克制的柔光。旧版聚焦光晕过强，近看像一圈发光灯带。
    if (focused) {
        ui::drawFocusGlow(vg, cx, cy, cw, ch, r, ui::rgba(pal.accent, 0.9f));
    } else {
        ui::strokeRoundRect(vg, cx, cy, cw, ch, r, ui::rgba(pal.outline, 0.55f), 1.0f);
    }
}

} // namespace muvik
