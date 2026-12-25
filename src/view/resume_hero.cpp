// 首页「继续观看」主视觉。
//
// 视觉：一张横向宽图（16:9 裁切），左下压片名与集号，右下给进度与时长。
// 无缩略图时收成一条紧凑行 —— 这不是降级方案，是为 thin 包做的**第一等状态**。

#include "view/resume_hero.hpp"
#include <borealis/core/touch/tap_gesture.hpp>

#include <algorithm>

#include "utils/i18n.hpp"
#include <chrono>
#include <cmath>
#include <string>
#include <cinttypes>
#include <cstdio>

#include "ui/design.hpp"
#include "ui/icons.hpp"
#include "view/media_thumb.hpp"
#include "utils/resume_labels.hpp"
#include "utils/scanner.hpp"

namespace muvik {

namespace {

// 焦点过渡时长，与 MediaCell 一致（120ms）。
constexpr float kFocusMs = 120.0f;

} // namespace

ResumeHero::ResumeHero(ResumeHeroSpec spec) : spec_(std::move(spec)) {
    // 关掉 borealis 的默认焦点高亮框。
    //
    // 设计稿的焦点应该落在「继续播放」按钮上，而不是整块续播区。
    // 但 borealis 会在 View 层给可聚焦控件套一圈整块描边 —— 实测
    // 它在 x=0 处画出一条 ice 蓝色竖条，看起来像布局错位而不是焦点。
    //
    // 这和 AGENTS.md 陷阱 17 是同一个解法：自绘焦点态时必须先关掉
    // 框架的默认高亮。
    this->setHideHighlight(true);

    art_ = sceneSpecFor(spec_.item, /*backdrop=*/true);
    // 用「文件是否存在」判断，不能用 sceneImageReady ——
    // 后者查的是 nanoVG 句柄，而句柄要到 drawScene() 才懒加载，
    // 这里必然还没加载过，会永远判成无图（实测踩过）。
    has_art_ = ui::sceneImageFileExists(art_.thumb_path);

    setFocusable(true);
    // 触屏也要能点这张「继续观看」卡。
    // `registerClickAction`（调用点在 file_browser_activity）只挂
    // BUTTON_A 手柄动作；没有 TapGestureRecognizer 的话，手指点上去
    // 不触发（第 189 轮核对）。
    // 触屏分区域命中：
    //   · 主按钮区域 → 继续播放
    //   · 次按钮区域 → 查看详情 / 影片信息
    //   · 其他区域视为整卡（继续播放），避免"点了没反应"
    // 旧实现整卡只有一个点击回调，导致视觉上的「影片信息」按钮实际也触发播放。
    this->addGestureRecognizer(new brls::TapGestureRecognizer(
        [this](brls::TapGestureStatus status, brls::Sound* sound) {
            if (sound) *sound = brls::SOUND_CLICK;
            if (status.state != brls::GestureState::END) return;
            const float lx = status.position.x - this->getX();
            const float ly = status.position.y - this->getY();
            if (inInfoButton(lx, ly, this->getWidth(), this->getHeight())) {
                if (on_info_cb_) on_info_cb_();
                else if (on_play_cb_) on_play_cb_();
                return;
            }
            if (on_play_cb_) on_play_cb_();
        }));
    setHeight(has_art_ ? HEIGHT : COMPACT_H);
}

void ResumeHero::refreshArt() {
    const ui::SceneSpec na = sceneSpecFor(spec_.item, /*backdrop=*/true);
    if (na.thumb_path.empty() || na.thumb_path == art_.thumb_path) return;
    if (!ui::sceneImageFileExists(na.thumb_path)) return;
    prev_art_ = art_;
    art_ = na;
    has_art_ = true;
    art_fading_ = true;
    art_fade_t0_ = std::chrono::steady_clock::now();
}

void ResumeHero::setFocused(bool focused) {
    if (focused_ == focused) return;
    focused_ = focused;
    focus_t0_ = std::chrono::steady_clock::now();
}

// 判断触屏坐标是否落在「查看详情 / 影片信息」次按钮上。
// 几何与 draw() 的按钮绘制保持一致（同一套文字宽度实测）。
bool ResumeHero::inInfoButton(float lx, float ly, float width, float height) const {
    NVGcontext* vg = brls::Application::getNVGContext();
    if (!vg) return false;
    const std::string secondary = i18n::tr("resume.info", "查看详情");
    if (!has_art_) {
        // 无图紧凑行：右侧保留独立的「查看详情」按钮，命中区与绘制一致。
        const float sw = ui::textWidth(vg, ui::font::detail(), secondary) + 36.0f;
        const float sx = width - 16.0f - sw;
        const float sy = height * 0.5f - 18.0f;
        return lx >= sx && lx <= sx + sw && ly >= sy && ly <= sy + 36.0f;
    }
    const float left = 24.0f;
    // 视觉高 34dp，触控热区 40dp（上下各外扩 3dp）；两按钮之间留 12dp，
    // 热区不相交。
    const float btnH = 34.0f;
    const float btnY = height - 14.0f - btnH;
    const float hitTop = btnY - 3.0f;
    const float hitH = 40.0f;
    if (ly < hitTop || ly > hitTop + hitH) return false;
    const std::string primary = spec_.can_resume
        ? i18n::tr("resume.play", "继续播放") : i18n::tr("resume.play", "播放");
    const float pw = ui::textWidth(vg, ui::font::body(), primary) + 44.0f;
    const float sw = ui::textWidth(vg, ui::font::body(), secondary) + 40.0f;
    const float sx = left + pw + 12.0f;
    return lx >= sx && lx <= sx + sw;
}

void ResumeHero::draw(NVGcontext* vg, float x, float y, float width, float height,
                      brls::Style style, brls::FrameContext* ctx) {
    (void)style;
    (void)ctx;

    const auto& pal = ui::palette();

    // ── 焦点插值 ──
    const float dt = std::chrono::duration<float, std::milli>(
        std::chrono::steady_clock::now() - focus_t0_).count();
    const float target = ui::showFocusRing(this) ? 1.0f : 0.0f;
    const float step = std::clamp(dt / kFocusMs, 0.0f, 1.0f);
    focus_anim_ = focus_anim_ + (target - focus_anim_) * ui::easeOut(step);
    if (std::abs(target - focus_anim_) < 0.004f) focus_anim_ = target;
    const float fa = focus_anim_;
    const bool hovered = ui::isMouseHovered(this);

    // 与下方媒体卡一致：18px 内的圆角卡片（v4 卡片体系 radius::md=14）。
    // 四周与页面内容保持 48px 安全边距，不再贴屏幕边缘铺满。
    const float r = ui::radius::md;

    if (has_art_) {
        // ── 有图：大卡（宽图未就绪用缩略图兜底，就绪后 160ms 淡入）──
        auto drawArt = [&](const ui::SceneSpec& sp, float alpha) {
            if (alpha >= 0.999f) {
                ui::drawScene(vg, x, y, width, height, r, r, r, r, sp);
            } else {
                nvgSave(vg);
                nvgGlobalAlpha(vg, std::clamp(alpha, 0.0f, 1.0f));
                ui::drawScene(vg, x, y, width, height, r, r, r, r, sp);
                nvgRestore(vg);
            }
        };
        if (art_fading_) {
            const float elapsed = std::chrono::duration<float, std::milli>(
                std::chrono::steady_clock::now() - art_fade_t0_).count();
            const float alpha = std::clamp(elapsed / 160.0f, 0.0f, 1.0f);
            if (!prev_art_.thumb_path.empty() &&
                ui::sceneImageFileExists(prev_art_.thumb_path)) {
                drawArt(prev_art_, 1.0f);
            }
            drawArt(art_, alpha);
            if (alpha >= 1.0f) {
                art_fading_ = false;
                prev_art_ = ui::SceneSpec{};
            }
        } else {
            drawArt(art_, 1.0f);
        }

        // ── 左侧压暗：0% / 30% / 65% / 100% 位置分别 88% / 68% / 24% / 12% ──
        // nanoVG 没有多色标渐变，用三段分段线性渐变拼接（段间 alpha 连续）。
        auto seg = [&](float f0, float f1, float a0, float a1,
                       float tl, float tr, float br, float bl) {
            const float x0 = x + width * f0;
            const float wseg = width * (f1 - f0);
            NVGpaint g = nvgLinearGradient(vg, x0, y, x0 + wseg, y,
                                           nvgRGBAf(0, 0, 0, a0),
                                           nvgRGBAf(0, 0, 0, a1));
            nvgBeginPath(vg);
            nvgRoundedRectVarying(vg, x0, y, wseg, height, tl, tr, br, bl);
            nvgFillPaint(vg, g);
            nvgFill(vg);
        };
        // 左侧固定宽 620dp（不足则铺满）从 92% 黑平滑过渡到透明，
        // 保证亮/暗剧照下标题区对比度一致。
        const float gf = std::min(1.0f, 620.0f / std::max(1.0f, width));
        if (gf < 0.999f) {
            seg(0.00f, gf * 0.55f, 0.92f, 0.62f, r, 0.0f, 0.0f, r);
            seg(gf * 0.55f, gf, 0.62f, 0.02f, 0.0f, 0.0f, 0.0f, 0.0f);
        } else {
            seg(0.00f, 0.55f, 0.92f, 0.62f, r, 0.0f, 0.0f, r);
            seg(0.55f, 1.00f, 0.62f, 0.02f, 0.0f, r, r, 0.0f);
        }

        // 纵向轻压暗：底边压到接近黑，让进度条/按钮在亮画面底部也有对比。
        {
            const float bh = height * 0.50f;
            NVGpaint bot = nvgLinearGradient(vg, 0, y + height - bh, 0, y + height,
                                             nvgRGBAf(0, 0, 0, 0.0f),
                                             nvgRGBAf(0, 0, 0, 0.48f));
            nvgBeginPath(vg);
            nvgRoundedRect(vg, x, y, width, height, r);
            nvgFillPaint(vg, bot);
            nvgFill(vg);
        }
        ui::strokeRoundRect(vg, x, y, width, height, r,
                            ui::rgba(pal.outline, 0.55f), 1.0f);

        const float pad = 24.0f;
        // 续播卡与内容区同宽，文案按卡内 24 内边距定位。
        // 自下而上排布，保证：底部 14 / 按钮 34 / 按钮焦点环 2 /
        // 进度条与焦点环净距 10 / 进度条 5 / 元信息距进度条 8 /
        // 标题距元信息 6，整块相比旧版上移约 8dp。
        const float left = x + pad;
        const float bottomPad = 14.0f;
        const float btnH = 34.0f;
        const float btnY = y + height - bottomPad - btnH;
        const float barY = y + height - bottomPad - btnH - 2.0f - 10.0f - 4.0f;
        const float metaY = barY - 8.0f - 10.0f;
        const float titleBase = metaY - 22.0f;

        // eyebrow 只保留季集号；剩余时间合并进下方元信息行，避免独占一行。
        std::string eyebrow;
        const std::string ep = resumeEpisodeLabel(spec_.season, spec_.episode);
        if (!ep.empty()) eyebrow = ep;

        const float ratio = (spec_.duration > 0)
            ? std::clamp(static_cast<float>(spec_.position) /
                         static_cast<float>(spec_.duration), 0.0f, 1.0f)
            : 0.0f;

        // 片名：设计稿里是超大号（display 的 1.4 倍）
        const std::string title = spec_.title.empty() ? spec_.item.name : spec_.title;
        const float title_size = 28.0f * ui::font::scale();
        const float titleMaxW = width * 0.55f;

        // 有剧照时文字压在深色渐变上，固定使用浅色；
        // 否则浅色主题的深色文字会压在深色压暗层上，难以辨认。
        ui::textClipped(vg, left, titleBase, title_size, ui::hex(0xFFFFFF),
                        NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, title, titleMaxW,
                        ui::Weight::Strong);

        // eyebrow 在片名上方
        if (!eyebrow.empty()) {
            ui::textClipped(vg, left, y + 18.0f, ui::font::body(),
                            ui::rgba(ui::hex(0xE6ECF2), 0.95f),
                            NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, eyebrow, titleMaxW);
        }

        // ── 元信息（纯文字，不再用一排胶囊）──
        //
        // v4 设计约束：技术元数据用纯文字；首页只告诉用户「看什么、看到哪、
        // 怎么继续看」。分辨率 / 编码移到详情页，剩余时间只在 eyebrow 出现
        // 一次（旧实现 eyebrow 与 chip 各写一次「还剩」，信息重复）。
        {
            std::string meta;
            auto add = [&](const std::string& part) {
                if (part.empty()) return;
                if (!meta.empty()) meta += "  ·  ";
                meta += part;
            };
            if (!spec_.series_title.empty()) add(spec_.series_title);
            if (!spec_.resolution_label.empty()) add(spec_.resolution_label);
            if (spec_.duration > 0) {
                add(MediaScanner::formatDuration(spec_.duration));
            }
            if (spec_.can_resume && spec_.duration > 0) {
                const int64_t remain = spec_.duration - spec_.position;
                add(i18n::tr("resume.remaining", "还剩 ") + resumeTimeLabel(remain > 0 ? remain : 0));
            }
            if (!meta.empty()) {
                ui::textClipped(vg, left, metaY,
                                ui::font::detail(),
                                ui::hex(0xC6D3DF),
                                NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, meta,
                                width * 0.55f);
            }
        }

        // 进度条 + 百分比：设计稿是「细条 + 右端百分比」，在片名下方
        const float barW = width * 0.30f;
        // P1-1：轨道 #536170、进度 #62C7F5；百分比与进度条垂直居中 16px/600。
        ui::fillRoundRect(vg, left, barY, barW, 4.0f, 2.0f, ui::hex(0x536170));
        if (ratio > 0.0f) {
            ui::fillRoundRect(vg, left, barY, barW * ratio, 4.0f, 2.0f,
                              ui::hex(0x62C7F5));
        }
        {
            char pct[8];
            std::snprintf(pct, sizeof(pct), "%d%%", static_cast<int>(ratio * 100.0f));
            ui::text(vg, left + barW + 12.0f, barY + 2.0f,
                     16.0f * ui::font::scale(), ui::hex(0xE8F5FC),
                     NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, pct, ui::Weight::Strong);
        }

        // 两个按钮：主按钮（冰蓝填充）+ 次按钮（描边）
        // 设计稿里它们并排，是续播块的主要操作面。
        {
            const std::string primary = spec_.can_resume
                ? i18n::tr("resume.play", "继续播放") : i18n::tr("resume.play", "播放");
            const float pw = ui::textWidth(vg, ui::font::body(), primary) + 44.0f;
            // 焦点落在主按钮上，而不是整块区域。
            //
            // 设计稿的意图：手柄用户看"现在能按什么"应该指向按钮。
            // 整卡套描边会让焦点含义模糊（整块区域？还是里面某个操作？）。
            // 焦点效果收敛为单圈清晰描边（旧版三层光圈像手柄测试工具）。
            ui::fillRoundRect(vg, left, btnY, pw, btnH, btnH * 0.5f, pal.accent);
            if (fa > 0.01f) {
                ui::strokeRoundRect(vg, left - 2.0f, btnY - 2.0f, pw + 4.0f,
                                    btnH + 4.0f, btnH * 0.5f + 2.0f,
                                    ui::rgba(pal.accent, fa), 2.0f);
            }
            ui::drawIcon(vg, ui::Icon::Play, left + 19.0f, btnY + btnH * 0.5f,
                         13.0f, pal.accentInk, 2.0f);
            ui::text(vg, left + 34.0f, btnY + btnH * 0.5f, ui::font::body(),
                     pal.accentInk, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, primary,
                     ui::Weight::Strong);

            const std::string secondary = i18n::tr("resume.info", "查看详情");
            const float sw = ui::textWidth(vg, ui::font::body(), secondary) + 40.0f;
            const float sx = left + pw + 10.0f;
            ui::fillRoundRect(vg, sx, btnY, sw, btnH, btnH * 0.5f,
                              ui::rgba(ui::hex(0x0B0E13), 0.48f));
            ui::strokeRoundRect(vg, sx, btnY, sw, btnH, btnH * 0.5f,
                                ui::rgba(ui::hex(0xFFFFFF), 0.40f), 1.2f);
            ui::text(vg, sx + sw * 0.5f, btnY + btnH * 0.5f, ui::font::body(),
                     ui::hex(0xFFFFFF), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, secondary);
        }
        if (hovered && fa < 0.5f) {
            // 悬停只提升亮度，不增加描边厚度/边框。
            ui::fillRoundRect(vg, x, y, width, height, r, ui::hex(0xFFFFFF, 0.06f));
        }
        // 焦点不画在整卡上 —— 见下面主按钮的处理。
    } else {
        // ── 无图：紧凑行 ──
        //
        // thin 包（SteamOS / TrimUI）默认关闭抽帧，这是它们的**正常状态**。
        // 这里不画占位色块：一条干净的深色行 + 完整片名，比"一张假封面"
        // 更容易读，也不会让人以为图加载失败。
        ui::fillRoundRect(vg, x, y, width, height, ui::radius::md,
                          ui::mix(ui::rgba(pal.surface, 1.0f),
                                  ui::rgba(pal.accent, 0.6f),
                                  fa * 0.22f));

        const float pad = ui::space::lg;
        const float iconR = 22.0f;
        const float cx = x + pad + iconR;
        const float cy = y + height * 0.5f;
        ui::fillCircle(vg, cx, cy, iconR,
                       ui::rgba(pal.accent, 0.14f + 0.10f * fa));
        ui::drawIcon(vg, ui::Icon::Play, cx, cy, 13.0f + fa, pal.accent, 2.1f);

        const std::string secondary = i18n::tr("resume.info", "查看详情");
        const float sw = ui::textWidth(vg, ui::font::detail(), secondary) + 36.0f;
        const float sbx = x + width - 16.0f - sw;
        const float sby = y + height * 0.5f - 18.0f;
        ui::fillRoundRect(vg, sbx, sby, sw, 36.0f, 18.0f,
                          ui::rgba(ui::hex(0x0B0E13), 0.55f));
        ui::strokeRoundRect(vg, sbx, sby, sw, 36.0f, 18.0f,
                            ui::rgba(pal.text, 0.38f), 1.0f);
        ui::text(vg, sbx + sw * 0.5f, sby + 18.0f, ui::font::detail(), ui::hex(0xFFFFFF),
                 NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, secondary);

        const float tx = cx + iconR + ui::space::lg;
        const float tw = width - (tx - x) - pad - sw - 12.0f;

        const std::string title = spec_.title.empty() ? spec_.item.name : spec_.title;
        ui::textClipped(vg, tx, y + height * 0.5f - 4.0f, ui::font::title(),
                        pal.text, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, title, tw,
                        ui::Weight::Strong);

        std::string sub;
        const std::string ep = resumeEpisodeLabel(spec_.season, spec_.episode);
        if (!ep.empty()) sub += ep;
        if (spec_.can_resume) {
            if (!sub.empty()) sub += " · ";
            sub += i18n::tr("resume.watched", "已看 ") + resumeTimeLabel(spec_.position) + " / " + resumeTimeLabel(spec_.duration);
        } else {
            if (!sub.empty()) sub += " · ";
            sub += i18n::tr("resume.from_start", "从头播放");
        }
        ui::textClipped(vg, tx, y + height * 0.5f + 20.0f, ui::font::detail(),
                        pal.textDim, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, sub, tw);

        // 进度条贴着行的底部
        if (spec_.can_resume && spec_.duration > 0) {
            const float ratio = std::clamp(
                static_cast<float>(spec_.position) / static_cast<float>(spec_.duration),
                0.0f, 1.0f);
            ui::fillRoundRect(vg, x, y + height - 3.0f, width, 3.0f, 0.0f,
                              ui::rgba(pal.text, 0.10f));
            ui::fillRoundRect(vg, x, y + height - 3.0f, width * ratio, 3.0f, 0.0f,
                              pal.accent);
        }

        if (fa > 0.01f) {
            ui::strokeRoundRect(vg, x, y, width, height, ui::radius::md,
                                ui::rgba(pal.accent, fa), 2.0f);
        } else if (hovered) {
            ui::strokeRoundRect(vg, x, y, width, height, ui::radius::md,
                                ui::hex(0x4E829D), 1.0f);
        }
    }

    brls::Box::draw(vg, x, y, width, height, style, ctx);
}

} // namespace muvik
