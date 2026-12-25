#include <functional>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <memory>
#include <string>
#include <vector>
#include <unordered_map>
#include "view/track_menu.hpp"
#include "view/media_cell.hpp"
#include "view/tool_button.hpp"
#include "ui/design.hpp"
#include "ui/icons.hpp"
#include "utils/i18n.hpp"
#include <borealis/core/application.hpp>
#include <borealis/views/dialog.hpp>
#include <borealis/views/label.hpp>
#include <borealis/views/scrolling_frame.hpp>

namespace muvik {

namespace {

// 对话框里的一行 = 卡片行（比主界面矮一档，这样 6~7 条能一屏看完）。
constexpr float kDialogRowHeight = 72.0f;   // 卡片净高 60dp，双行文字留白 ≥12px
// 音轨 / 字幕选择弹窗共用外壳规格：左右/上下 24px 物理（16 逻辑）、
// 标题区 56px 物理（38 逻辑）、标题到列表 16px 物理（10 逻辑）、行高 88px 物理（60 逻辑）。
constexpr float kAudioDialogW = 600.0f;
constexpr float kSubtitleDialogW = 660.0f;
constexpr float kDialogHeaderH = 38.0f;
constexpr float kDialogPadX = 16.0f;
constexpr float kDialogPadY = 16.0f;
constexpr float kDialogHeaderGap = 10.0f;

MediaCell* addRow(brls::Box* list, ui::Icon icon, const std::string& title,
                  const std::string& subtitle, const std::string& badge,
                  std::function<void()> on_click,
                  bool badge_accent = false, bool badge_check = false) {
    auto* cell = new MediaCell(icon, title, subtitle);
    cell->setHeight(kDialogRowHeight);
    cell->setHorizontalInset(0.0f);   // 列表宽度 = 容器可用宽度 100%
    cell->setIconSize(34.0f);
    cell->setFontSizes(16.0f, 13.0f);
    if (!badge.empty()) {
        cell->setBadge(badge);
        cell->setBadgeAccent(badge_accent);
        cell->setBadgeCheck(badge_check);
    }
    cell->registerClickAction([on_click](brls::View*) {
        if (on_click) on_click();
        return true;
    });
    list->addView(cell);
    return cell;
}

// 常见语言代码 → 可读名称（避免列表里出现 chi / eng / aac · chi 这种元数据串）。
std::string audioLangLabel(const std::string& lang) {
    std::string l;
    for (char c : lang) l.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    if (l == "chi" || l == "zho" || l == "zh") return i18n::tr("player.lang_zh", "中文");
    if (l == "eng" || l == "en") return i18n::tr("player.lang_en", "英语");
    if (l == "jpn" || l == "ja") return i18n::tr("player.lang_ja", "日语");
    if (l == "kor" || l == "ko") return i18n::tr("player.lang_ko", "韩语");
    if (l == "spa" || l == "es") return i18n::tr("player.lang_es", "西班牙语");
    if (l == "fra" || l == "fre" || l == "fr") return i18n::tr("player.lang_fr", "法语");
    if (l == "deu" || l == "ger" || l == "de") return i18n::tr("player.lang_de", "德语");
    if (l == "rus" || l == "ru") return i18n::tr("player.lang_ru", "俄语");
    if (l == "ita" || l == "it") return i18n::tr("player.lang_it", "意大利语");
    if (l == "por" || l == "pt") return i18n::tr("player.lang_pt", "葡萄牙语");
    if (l == "und") return {};
    return lang;
}

std::string upperCodec(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

float logicalContentWidth() {
    return brls::Application::contentWidth > 0.0f
               ? static_cast<float>(brls::Application::contentWidth)
               : 1280.0f;
}

float logicalContentHeight() {
    return brls::Application::contentHeight > 0.0f
               ? static_cast<float>(brls::Application::contentHeight)
               : 720.0f;
}

// 弹窗最大高度为视口的 82%，超出时仅内容区纵向滚动、标题栏固定。
float dialogScrollMax() {
    const float max_h = logicalContentHeight() * 0.70f;
    return std::max(200.0f, max_h - kDialogHeaderH - 2.0f * kDialogPadY - kDialogHeaderGap);
}

float dialogWidth(float preferred) {
    return std::min(preferred, logicalContentWidth() * 0.90f);
}

// 音轨 / 字幕共用外壳：标题栏固定 52dp + 右上角 40×40 关闭按钮；
// 左右内边距统一 16dp；容器宽度 = 弹窗宽度，列表 100% 铺满。
// 不再使用横跨整宽的底部「返回」按钮。
struct TrackDialogShell {
    brls::Dialog* dialog = nullptr;
    brls::Box* container = nullptr;
    brls::Box* list = nullptr;
    brls::ScrollingFrame* scroller = nullptr;
    brls::View* close_btn = nullptr;
    brls::Box* footer = nullptr;   // 固定在底部的工具栏（字幕偏移）
};

brls::Box* makeDialogHeader(brls::Dialog* dialog, const std::string& title,
                            TrackDialogShell* shell) {
    const auto& pal = ui::palette();
    auto* head = new brls::Box();
    head->setAxis(brls::Axis::ROW);
    head->setAlignItems(brls::AlignItems::CENTER);
    head->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    head->setWidthPercentage(100.0f);
    head->setHeight(kDialogHeaderH);
    head->setMarginBottom(kDialogHeaderGap);
    head->setFocusable(false);

    auto* label = new brls::Label();
    label->setText(title);
    label->setFontSize(19.0f);
    label->setTextColor(pal.text);
    label->setSingleLine(true);
    head->addView(label);

    auto* close = new ToolButton("", ui::Icon::Close, 14.0f);
    close->setCompact(true);
    close->setWidth(35.0f);
    close->setHeight(35.0f);
    close->registerClickAction([dialog](brls::View*) {
        dialog->close();
        return true;
    });
    head->addView(close);
    if (shell) shell->close_btn = close;
    return head;
}

TrackDialogShell makeShell(const std::string& title, float preferred_width) {
    TrackDialogShell shell;
    shell.container = new brls::Box();
    shell.container->setAxis(brls::Axis::COLUMN);
    shell.container->setWidthPercentage(100.0f);
    shell.container->setAlignItems(brls::AlignItems::STRETCH);
    shell.container->setPadding(kDialogPadY, kDialogPadX, 20.0f, kDialogPadX);

    shell.scroller = new brls::ScrollingFrame();
    shell.scroller->setWidthPercentage(100.0f);
    styleScrollingFrame(shell.scroller);

    shell.list = new brls::Box();
    shell.list->setAxis(brls::Axis::COLUMN);
    shell.list->setWidthPercentage(100.0f);
    shell.list->setPaddingBottom(0.0f);

    shell.dialog = new brls::Dialog(shell.container);
    shell.dialog->getAppletFrame()->setWidth(dialogWidth(preferred_width));
    shell.container->addView(makeDialogHeader(shell.dialog, title, &shell));
    return shell;
}

void finishShell(TrackDialogShell& shell) {
    float content_h = 0.0f;
    for (auto* child : shell.list->getChildren()) content_h += child->getHeight();
    // 字幕弹窗底部工具栏上方列表保留 16px 内边距（P1-4）。
    const float list_pad_bottom = shell.footer ? 16.0f : 0.0f;
    if (shell.footer) shell.list->setPaddingBottom(list_pad_bottom);
    // 内容区可滚动上限 = 视口 70% 减去固定标题栏与上下内边距。
    const float list_h = std::min(content_h + list_pad_bottom + 2.0f, dialogScrollMax());
    brls::Logger::info("选择弹窗: 内容高={:.0f} 滚动高={:.0f} 视口高={:.0f}",
                       content_h, list_h, logicalContentHeight());
    shell.scroller->setContentView(shell.list);
    const float footer_h = shell.footer
        ? (shell.footer->getHeight() > 0.0f ? shell.footer->getHeight() : 68.0f)
        : 0.0f;
    if (shell.footer)
        shell.scroller->setHeight(std::min(list_h, std::max(80.0f, dialogScrollMax() - footer_h)));
    else
        shell.scroller->setHeight(list_h);
    shell.container->addView(shell.scroller);
    if (shell.footer) {
        // 工具栏贴到弹窗左右/底部边缘（内容自身保留 16px 内边距）。
        shell.container->setPaddingBottom(0.0f);
        shell.footer->setMarginLeft(-kDialogPadX);
        shell.footer->setMarginRight(-kDialogPadX);
        shell.container->addView(shell.footer);
    }
    if (shell.footer) {
        brls::Logger::info(
            "[sub-toolbar] 固定底部 80px 提前/延后 144x44 当前值 88px/18 重置 72px 范围 -99..+99 步进 0.5");
    }
    shell.dialog->open();
}

// 字幕偏移固定工具栏（P1-4）：高 80、顶部 1px #304455、背景 #111A24。
// 布局：字幕偏移 → 提前 0.5 秒 → 当前值 → 延后 0.5 秒 → 重置；间距 12。
constexpr float kDelayMin = -99.0f;
constexpr float kDelayMax = 99.0f;
constexpr float kDelayStep = 0.5f;

class DelayValueView : public brls::Box {
public:
    DelayValueView() {
        this->setWidth(88.0f);
        this->setHeight(44.0f);
        this->setFocusable(false);
    }
    void setValueText(std::string t) { text_ = std::move(t); }
    void setDim(bool dim) { dim_ = dim; }
    void triggerShake() { shake_t0_ = std::chrono::steady_clock::now(); shake_on_ = true; }
    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override {
        const auto& pal = ui::palette();
        float dx = 0.0f;
        if (shake_on_) {
            const float elapsed = std::chrono::duration<float, std::milli>(
                std::chrono::steady_clock::now() - shake_t0_).count();
            if (elapsed >= 120.0f) {
                shake_on_ = false;
            } else {
                dx = std::sin(elapsed / 120.0f * 6.28318f * 3.0f) * 3.0f * (1.0f - elapsed / 120.0f);
            }
        }
        ui::text(vg, x + width * 0.5f + dx, y + height * 0.5f, 18.0f,
                 dim_ ? pal.textDisabled : ui::hex(0x62C7F5),
                 NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, text_, ui::Weight::Strong);
        brls::Box::draw(vg, x, y, width, height, style, ctx);
    }
private:
    std::string text_;
    bool dim_ = false;
    bool shake_on_ = false;
    std::chrono::steady_clock::time_point shake_t0_{};
};

class DelayRow : public brls::Box {
public:
    DelayRow(float current_delay,
             std::function<void(float)> on_adjust_delay,
             bool subtitles_enabled,
             std::function<brls::View*()> back_target)
        : delay_(std::make_shared<float>(current_delay)),
          on_adjust_(std::move(on_adjust_delay)),
          back_target_(std::move(back_target)),
          row_enabled_(subtitles_enabled) {
        this->setAxis(brls::Axis::ROW);
        this->setAlignItems(brls::AlignItems::CENTER);
        this->setWidthPercentage(100.0f);
        this->setHeight(80.0f);
        this->setPadding(0.0f, 16.0f, 0.0f, 16.0f);
        this->setFocusable(false);
        const auto& pal = ui::palette();

        auto* name = new brls::Label();
        name->setText(i18n::tr("player.sub_offset", "字幕偏移"));
        name->setFontSize(14.0f);
        name->setTextColor(pal.textDim);
        name->setSingleLine(true);
        name->setHorizontalAlign(brls::HorizontalAlign::LEFT);
        this->addView(name);

        auto* spacer = new brls::Box();
        spacer->setGrow(1.0f);
        spacer->setFocusable(false);
        this->addView(spacer);

        minus_ = new ToolButton(i18n::tr("player.sub_advance_btn", "提前 0.5 秒"),
                                ui::Icon::None, 14.0f);
        minus_->setWidth(144.0f);
        minus_->setHeight(44.0f);
        minus_->setTooltip(i18n::tr("player.sub_advance_btn", "提前 0.5 秒"));
        minus_->registerClickAction([this](brls::View*) {
            applyDelta(-kDelayStep);
            return true;
        });
        this->addView(minus_);

        value_ = new DelayValueView();
        value_->setValueText(delayText());
        value_->setMarginLeft(12.0f);
        value_->setMarginRight(12.0f);
        this->addView(value_);

        plus_ = new ToolButton(i18n::tr("player.sub_delay_btn", "延后 0.5 秒"),
                               ui::Icon::None, 14.0f);
        plus_->setWidth(144.0f);
        plus_->setHeight(44.0f);
        plus_->setTooltip(i18n::tr("player.sub_delay_btn", "延后 0.5 秒"));
        plus_->setMarginRight(12.0f);
        plus_->registerClickAction([this](brls::View*) {
            applyDelta(kDelayStep);
            return true;
        });
        this->addView(plus_);

        reset_ = new ToolButton(i18n::tr("player.sub_reset", "重置"),
                                ui::Icon::None, 14.0f);
        reset_->setWidth(72.0f);
        reset_->setHeight(44.0f);
        reset_->registerClickAction([this](brls::View*) {
            if (!row_enabled_ || std::fabs(*delay_) < 0.001f) return true;
            *delay_ = 0.0f;
            refreshValue();
            if (on_adjust_) on_adjust_(0.0f);
            return true;
        });
        this->addView(reset_);

        // 工具栏内左右键直接调数值、B 返回字幕列表（P1-4）。
        this->registerAction("", brls::ControllerButton::BUTTON_LEFT, [this](brls::View*) {
            applyDelta(-kDelayStep);
            return true;
        }, true);
        this->registerAction("", brls::ControllerButton::BUTTON_RIGHT, [this](brls::View*) {
            applyDelta(kDelayStep);
            return true;
        }, true);
        this->registerAction(i18n::tr("common.back", "返回"),
                             brls::ControllerButton::BUTTON_B, [this](brls::View*) {
            if (back_target_) {
                if (brls::View* target = back_target_()) {
                    if (!brls::Application::isViewDead(target)) {
                        brls::Application::giveFocus(target);
                        return true;
                    }
                }
            }
            return false;
        }, false, false, brls::SOUND_BACK);
        refreshValue();
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override {
        // 固定底部区域：背景 #111A24 + 顶部 1px #304455（暗色主题）。
        const auto& p = ui::palette();
        const bool dark = p.bg.r < 0.5f;
        // 底部两个角与对话框外壳圆角一致，避免方形底盖住圆角。
        nvgBeginPath(vg);
        nvgRoundedRectVarying(vg, x, y, width, height, 0.0f, 0.0f, 20.0f, 20.0f);
        nvgFillColor(vg, dark ? ui::hex(0x111A24) : ui::rgba(p.surface, 0.98f));
        nvgFill(vg);
        ui::fillRoundRect(vg, x, y, width, 1.0f, 0.0f,
                          dark ? ui::hex(0x304455) : ui::rgba(p.outline, 0.9f));
        brls::Box::draw(vg, x, y, width, height, style, ctx);
    }

    void applyDelta(float d) {
        if (!row_enabled_) return;
        float next = *delay_ + d;
        next = std::round(next / kDelayStep) * kDelayStep;
        if (next < kDelayMin - 0.001f || next > kDelayMax + 0.001f) {
            if (value_) value_->triggerShake();
            brls::Logger::info("[sub-delay] 已到边界 {:.1f} 秒", *delay_);
            return;
        }
        *delay_ = std::clamp(next, kDelayMin, kDelayMax);
        refreshValue();
        if (on_adjust_) on_adjust_(*delay_);
    }

private:
    std::string delayText() const {
        const float d = *delay_;
        const std::string unit = i18n::tr("player.sub_seconds_unit", " 秒");
        char buf[32];
        if (std::fabs(d) < 0.05f) {
            std::snprintf(buf, sizeof(buf), "0.0");
        } else if (d > 0.0f) {
            std::snprintf(buf, sizeof(buf), "+%.1f", d);
        } else {
            std::snprintf(buf, sizeof(buf), "\xE2\x88\x92%.1f", -d);
        }
        return std::string(buf) + unit;
    }
    void refreshValue() {
        if (value_) value_->setValueText(delayText());
        const bool can_reset = row_enabled_ && std::fabs(*delay_) >= 0.001f;
        if (minus_) minus_->setEnabled(row_enabled_ && *delay_ > kDelayMin + 0.001f);
        if (plus_) plus_->setEnabled(row_enabled_ && *delay_ < kDelayMax - 0.001f);
        if (reset_) reset_->setEnabled(can_reset);
        if (value_) value_->setDim(!row_enabled_);
    }

    std::shared_ptr<float> delay_;
    std::function<void(float)> on_adjust_;
    std::function<brls::View*()> back_target_;
    bool row_enabled_ = true;
    ToolButton* minus_ = nullptr;
    ToolButton* plus_ = nullptr;
    ToolButton* reset_ = nullptr;
    DelayValueView* value_ = nullptr;
};

} // namespace

void TrackSelectionDialog::showSubtitleDialog(
    const std::vector<TrackInfo>& sub_tracks,
    float current_delay,
    std::function<void(int track_id)> on_select_track,
    std::function<void(float delay)> on_adjust_delay,
    std::function<void()> on_load_external
) {
    const std::string title = i18n::tr("player.sub_track", "字幕") + " · " +
                              std::to_string(sub_tracks.size());
    TrackDialogShell shell = makeShell(title, kSubtitleDialogW);

    // v4 渐进式展示：没有任何字幕轨时不再显示「关闭字幕 / 整体提前延后」
    // 等无意义的操作，只留空状态与「加载外部字幕文件」主操作。
    if (sub_tracks.empty()) {
        std::string empty_hint = i18n::tr(
            "player.no_subtitles_desc", "该文件没有内嵌字幕，也不存在同名外挂字幕");
        auto* empty = new EmptyState(ui::Icon::Subtitles,
                                     i18n::tr("player.no_subtitles", "没有找到字幕轨道"),
                                     empty_hint);
        brls::View* focus_view = shell.close_btn;
        if (on_load_external) {
            empty->setAction(i18n::tr("player.load_external_sub", "加载外部字幕文件"),
                             [dialog = shell.dialog, on_load_external]() {
                                 dialog->close();
                                 if (on_load_external) on_load_external();
                             },
                             ui::Icon::Plus);
            focus_view = empty;
        }
        shell.list->addView(empty);
        finishShell(shell);
        brls::sync([focus_view]() {
            if (focus_view && !brls::Application::isViewDead(focus_view))
                brls::Application::giveFocus(focus_view);
        });
        brls::Logger::info("字幕面板: 无可用轨道，仅显示空状态与加载外部字幕");
        return;
    }

    // 顶部标题栏已经给出「字幕 · N 条轨道」，列表内不再重复同名分组标题。

    // 1. 关闭字幕（右侧不再重复写「关闭」徽标）
    addRow(shell.list, ui::Icon::SubtitlesOff,
           i18n::tr("player.sub_off", "关闭字幕"),
           i18n::tr("player.sub_off_desc", "不显示任何字幕轨道"), "",
           [dialog = shell.dialog, on_select_track]() {
               if (on_select_track) on_select_track(0);
               dialog->close();
           });

    brls::View* focus_cell = nullptr;

    // 2. 按「内嵌 / 外挂」分组列出
    auto build_group = [&](const std::string& group_title,
                           const std::vector<const TrackInfo*>& group) {
        if (group.empty()) return;
        shell.list->addView(new SectionHeader(
            group_title + " · " + std::to_string(group.size())));

        for (const TrackInfo* t : group) {
            std::string detail;
            if (t->codec == "hdmv_pgs_subtitle" || t->codec == "dvd_subtitle") {
                detail = i18n::tr("player.sub_image", "图形字幕 · 保持原画质");
            } else if (t->codec == "ass" || t->codec == "ssa") {
                detail = i18n::tr("player.sub_ass", "ASS 特效字幕 · 原生渲染");
            } else if (!t->codec.empty()) {
                detail = t->codec + " " + i18n::tr("player.sub_text", "纯文本字幕");
            }
            if (!t->lang.empty()) {
                if (!detail.empty()) detail += " · ";
                detail += t->lang;
            }

            const int tid = t->id;
            MediaCell* cell = addRow(
                shell.list, t->is_bitmap() ? ui::Icon::Video : ui::Icon::Subtitles,
                t->displayName(), detail,
                t->selected ? i18n::tr("player.in_use", "使用中") : "",
                [dialog = shell.dialog, on_select_track, tid]() {
                    if (on_select_track) on_select_track(tid);
                    dialog->close();
                },
                /*badge_accent=*/t->selected, /*badge_check=*/t->selected);
            if (t->selected) focus_cell = cell;
        }
    };

    std::vector<const TrackInfo*> embedded, external;
    for (const auto& t : sub_tracks) {
        if (t.external) external.push_back(&t);
        else embedded.push_back(&t);
    }

    build_group(i18n::tr("player.embedded_subtitles", "内嵌字幕"), embedded);
    build_group(i18n::tr("player.external_subtitles", "外挂字幕"), external);

    // 3. 加载外部字幕文件
    if (on_load_external) {
        shell.list->addView(new SectionHeader(i18n::tr("player.other", "其他")));
        addRow(shell.list, ui::Icon::Plus,
               i18n::tr("player.load_external_sub", "加载外部字幕文件"),
               i18n::tr("player.load_external_sub_desc",
                        "支持 .srt / .ass / .vtt / .sup 等格式"), "",
               [dialog = shell.dialog, on_load_external]() {
                   dialog->close();
                   if (on_load_external) on_load_external();
               });
    }

    // 4. 字幕偏移：固定底部工具栏（高 80、顶部 1px #304455、背景 #111A24）。
    bool subs_enabled = false;
    for (const auto& t : sub_tracks) {
        if (t.selected) { subs_enabled = true; break; }
    }
    if (!focus_cell) {
        for (auto* child : shell.list->getChildren()) {
            if (dynamic_cast<MediaCell*>(child)) { focus_cell = child; break; }
        }
    }
    {
        auto* foot = new DelayRow(current_delay, on_adjust_delay, subs_enabled,
            [focus_cell]() -> brls::View* {
                if (focus_cell && !brls::Application::isViewDead(focus_cell))
                    return focus_cell;
                return nullptr;
            });
        shell.footer = foot;
    }

    finishShell(shell);
    if (!focus_cell) {
        // 没有标记使用中的轨道时，默认焦点给第一条轨道而不是关闭按钮。
        for (auto* child : shell.list->getChildren()) {
            if (dynamic_cast<MediaCell*>(child)) { focus_cell = child; break; }
        }
    }
    brls::View* default_focus = focus_cell ? focus_cell : shell.close_btn;
    brls::sync([default_focus]() {
        if (default_focus && !brls::Application::isViewDead(default_focus))
            brls::Application::giveFocus(default_focus);
    });
}

void TrackSelectionDialog::showAudioDialog(
    const std::vector<TrackInfo>& audio_tracks,
    std::function<void(int track_id)> on_select_track
) {
    const std::string title = i18n::tr("player.audio_track", "音轨") + " · " +
                              std::to_string(audio_tracks.size());
    TrackDialogShell shell = makeShell(title, kAudioDialogW);

    MediaCell* focus_cell = nullptr;
    if (audio_tracks.empty()) {
        focus_cell = addRow(shell.list, ui::Icon::Info,
                            i18n::tr("player.no_audio_tracks", "没有可切换的音轨"),
                            i18n::tr("player.no_audio_tracks_desc",
                                     "当前文件只包含一条音频或不含音频"),
                            "", nullptr);
    } else {
        auto titleFor = [](const TrackInfo& t) {
            std::string s = t.title;
            if (s.empty()) s = audioLangLabel(t.lang);
            if (s.empty())
                s = i18n::tr("player.audio_track_label", "音频轨道");
            return s;
        };
        std::unordered_map<std::string, int> title_counts;
        for (const auto& t : audio_tracks) ++title_counts[titleFor(t)];

        for (const auto& track : audio_tracks) {
            std::string title_text = titleFor(track);
            if (title_counts[title_text] > 1) {
                title_text += " #" + std::to_string(track.id);
            }
            std::string detail;
            auto add_part = [&detail](const std::string& part) {
                if (part.empty()) return;
                if (!detail.empty()) detail += " · ";
                detail += part;
            };
            if (!track.codec.empty()) add_part(upperCodec(track.codec));
            if (track.channels == 1) add_part(i18n::tr("player.mono", "单声道"));
            else if (track.channels == 2) add_part(i18n::tr("player.stereo", "立体声"));
            else if (track.channels > 2)
                add_part(std::to_string(track.channels) + " " + i18n::tr("player.channels", "声道"));
            if (track.sample_rate > 0) {
                const int khz = static_cast<int>(std::lround(track.sample_rate / 1000.0));
                add_part(std::to_string(khz) + " kHz");
            }
            const std::string lang = audioLangLabel(track.lang);
            if (!lang.empty() && lang != title_text) add_part(lang);
            if (detail.empty()) detail = i18n::tr("player.audio_track_label", "音频轨道");

            const int tid = track.id;
            MediaCell* cell = addRow(
                shell.list, ui::Icon::Audio, title_text, detail,
                track.selected ? i18n::tr("player.in_use", "使用中") : "",
                [dialog = shell.dialog, on_select_track, tid]() {
                    if (on_select_track) on_select_track(tid);
                    dialog->close();
                },
                /*badge_accent=*/track.selected, /*badge_check=*/track.selected);
            if (!focus_cell || track.selected) focus_cell = cell;
        }
    }

    finishShell(shell);
    brls::sync([focus_cell]() {
        if (focus_cell && !brls::Application::isViewDead(focus_cell))
            brls::Application::giveFocus(focus_cell);
    });
}

} // namespace muvik
