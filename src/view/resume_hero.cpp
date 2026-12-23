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

    art_ = sceneSpecFor(spec_.item);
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
    constexpr float CONTENT_INSET = 48.0f;
    const float left = CONTENT_INSET + ui::space::lg;
    const float btnY = height * 0.76f;
    const float btnH = height * 0.20f;
    if (ly < btnY || ly > btnY + btnH) return false;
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
    const float target = brls::Application::getCurrentFocus() == this ? 1.0f : 0.0f;
    const float step = std::clamp(dt / kFocusMs, 0.0f, 1.0f);
    focus_anim_ = focus_anim_ + (target - focus_anim_) * ui::easeOut(step);
    if (std::abs(target - focus_anim_) < 0.004f) focus_anim_ = target;
    const float fa = focus_anim_;

    // 沉浸式：全宽时不要圆角。
    //
    // 设计稿的续播区是「剧照铺满到屏幕边缘」，圆角会在四角留出背景色，
    // 立刻读成"一个卡片"，与沉浸感冲突。
    const float r = 0.0f;

    if (has_art_) {
        // ── 有图：大卡 ──
        ui::drawScene(vg, x, y, width, height, r, r, r, r, art_);

        // ── 左侧压暗 + 文案左对齐（对齐设计稿）──
        //
        // 设计稿的续播块是「剧照铺满整块，文案与按钮压在左侧」，
        // 而不是「剧照在上、文案在底部」。差别很实际：
        //   · 剧照是横向的电影画面，底部放文字会切掉最有信息量的部分
        //   · 左侧留一条深色带之后，文字对比度稳定，不依赖画面明暗
        //
        // 渐变从左到右：左侧 0.82 → 中段 0.35 → 右侧全透明，
        // 保证左半边文字可读，右半边剧照仍能看清。
        // 左侧压暗用**两段**渐变，而不是一段从 0.82 直接到 0。
        //
        // 一段渐变的问题：文字覆盖的 x 范围（约 0~40% 宽度）里，
        // 不透明度从 0.82 线性衰减到 0.5 左右。遇到亮色画面时
        // （实测一张粉绿配色的剧照），白色标题的笔画边缘会和背景糊在一起。
        //
        // 改成「先平后降」：前 45% 保持 0.86 的实心压暗，之后才衰减到 0。
        // nanoVG 没有多色标渐变，用两段拼接实现同样的效果。
        // 一条覆盖全宽的渐变，但色标位置提前：
        // 在 45% 处就已经衰减到 0，之后保持透明。
        //
        // 这样做的原因：先写的是「实心矩形 + 渐隐段」两段拼接，
        // 两者衔接处 alpha 虽然数值相同（0.86），但实心段是单色填充、
        // 渐隐段是渐变起点，nanoVG 在边界上的抗锯齿处理不同，
        // 实测在 x≈810（42% 宽）处出现一条可见的竖直硬边。
        //
        // 单段渐变 + nvgLinearGradient 的色标控制没有这个接缝问题：
        // 用一个很短的过渡区间把 0.86 压到 0，视觉上等价于实心段。
        const float gradW = width * 0.66f;
        NVGpaint side_g = nvgLinearGradient(vg, x, y, x + gradW, y,
                                            nvgRGBAf(0, 0, 0, 0.86f),
                                            nvgRGBAf(0, 0, 0, 0.0f));
        nvgBeginPath(vg);
        nvgRect(vg, x, y, gradW, height);
        nvgFillPaint(vg, side_g);
        nvgFill(vg);
        // 前 40% 再补一层半透明压暗，把文字区的不透明度抬到 0.9 以上，
        // 同时因为它是「叠加」而不是「拼接」，不会产生接缝。
        {
            const float solidW = width * 0.40f;
            NVGpaint solid = nvgLinearGradient(vg, x, y, x + solidW, y,
                                               nvgRGBAf(0, 0, 0, 0.50f),
                                               nvgRGBAf(0, 0, 0, 0.0f));
            nvgBeginPath(vg);
            nvgRect(vg, x, y, solidW, height);
            nvgFillPaint(vg, solid);
            nvgFill(vg);
        }

        // 纵向轻压暗：底边压到接近黑，让进度条/按钮在亮画面底部也有对比。
        // 只在底部 45% 内渐隐，不与左侧横向渐变打架（旧版硬边是两段
        // 横向渐变拼接造成的，这里用单段纵向渐变不会产生竖线）。
        {
            const float bh = height * 0.55f;
            NVGpaint bot = nvgLinearGradient(vg, 0, y + height - bh, 0, y + height,
                                             nvgRGBAf(0, 0, 0, 0.0f),
                                             nvgRGBAf(0, 0, 0, 0.55f));
            nvgBeginPath(vg);
            nvgRect(vg, x, y + height - bh, width, bh);
            nvgFillPaint(vg, bot);
            nvgFill(vg);
        }

        const float pad = ui::space::lg;
        // 文案左边界。
        //
        // 续播区现在是全宽（用负边距突破了内容区的 48px 左右留白），
        // 所以绘制时的 x 可能是负值。文字若直接按 x + 内边距 定位，
        // 会被推出屏幕左缘 —— 实测 "Harbor" 显示成 "arbor"。
        // 这里把「内容安全边距」补回来，让文字与原内容区左缘对齐。
        constexpr float CONTENT_INSET = 48.0f;   // 与 CONTENT_SAFE_MARGIN 一致
        const float left = std::max(x, 0.0f) + CONTENT_INSET + pad;

        // 时间条放在左上：设计稿里它是 eyebrow（小号、弱化）
        std::string eyebrow;
        const std::string ep = resumeEpisodeLabel(spec_.season, spec_.episode);
        if (!ep.empty()) eyebrow = ep;
        if (spec_.can_resume && spec_.duration > 0) {
            if (!eyebrow.empty()) eyebrow += " · ";
            const int64_t remain = spec_.duration - spec_.position;
            eyebrow += i18n::tr("resume.remaining", "还剩 ") + resumeTimeLabel(remain > 0 ? remain : 0);
        }

        const float ratio = (spec_.duration > 0)
            ? std::clamp(static_cast<float>(spec_.position) /
                         static_cast<float>(spec_.duration), 0.0f, 1.0f)
            : 0.0f;

        // 片名：设计稿里是超大号（display 的 1.4 倍）
        const std::string title = spec_.title.empty() ? spec_.item.name : spec_.title;
        const float title_size = ui::font::display() * 1.35f;
        const float titleMaxW = width * 0.55f;
        float baseline = y + height * 0.50f;

        // 有剧照时文字压在深色渐变上，固定使用浅色；
        // 否则浅色主题的深色文字会压在深色压暗层上，难以辨认。
        ui::textClipped(vg, left, baseline, title_size, ui::hex(0xFFFFFF),
                        NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE, title, titleMaxW,
                        ui::Weight::Strong);

        // eyebrow 在片名上方
        if (!eyebrow.empty()) {
            ui::textClipped(vg, left, y + height * 0.24f, ui::font::body(),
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
            if (!meta.empty()) {
                ui::textClipped(vg, left, y + height * 0.585f,
                                ui::font::detail(),
                                ui::rgba(ui::hex(0xE6ECF2), 0.92f),
                                NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, meta,
                                width * 0.55f);
            }
        }

        // 进度条 + 百分比：设计稿是「细条 + 右端百分比」，在片名下方
        const float barW = width * 0.30f;
        const float barY = y + height * 0.68f;
        ui::fillRoundRect(vg, left, barY, barW, 5.0f, 2.5f,
                          ui::rgba(ui::hex(0xFFFFFF), 0.22f));
        if (ratio > 0.0f) {
            ui::fillRoundRect(vg, left, barY, barW * ratio, 5.0f, 2.5f, pal.accent);
        }
        {
            char pct[8];
            std::snprintf(pct, sizeof(pct), "%d%%", static_cast<int>(ratio * 100.0f));
            ui::text(vg, left + barW + 12.0f, barY + 2.5f, ui::font::detail(),
                     ui::rgba(ui::hex(0xF2F5F7), 0.95f),
                     NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, pct);
        }

        // 两个按钮：主按钮（冰蓝填充）+ 次按钮（描边）
        // 设计稿里它们并排，是续播块的主要操作面。
        {
            const float btnY = y + height * 0.76f;
            const float btnH = height * 0.20f;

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
                                    ui::rgba(ui::hex(0xFFFFFF), fa), 2.2f);
            }
            ui::text(vg, left + pw * 0.5f, btnY + btnH * 0.5f, ui::font::body(),
                     pal.accentInk, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, primary,
                     ui::Weight::Strong);

            const std::string secondary = i18n::tr("resume.info", "查看详情");
            const float sw = ui::textWidth(vg, ui::font::body(), secondary) + 40.0f;
            const float sx = left + pw + 12.0f;
            ui::fillRoundRect(vg, sx, btnY, sw, btnH, btnH * 0.5f,
                              ui::rgba(ui::hex(0x0B0E13), 0.55f));
            ui::strokeRoundRect(vg, sx, btnY, sw, btnH, btnH * 0.5f,
                                ui::rgba(pal.text, 0.42f), 1.2f);
            ui::text(vg, sx + sw * 0.5f, btnY + btnH * 0.5f, ui::font::body(),
                     ui::hex(0xFFFFFF), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, secondary);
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
        }
    }

    brls::Box::draw(vg, x, y, width, height, style, ctx);
}

} // namespace muvik
