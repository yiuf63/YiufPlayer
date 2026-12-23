#include <algorithm>
#include <functional>
#include <string>
#include <vector>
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
#include <cctype>

namespace muvik {

namespace {

// 对话框里的一行 = 卡片行（比主界面矮一档，这样 6~7 条能一屏看完）。
constexpr float kDialogRowHeight = 64.0f;

MediaCell* addRow(brls::Box* list, ui::Icon icon, const std::string& title,
                  const std::string& subtitle, const std::string& badge,
                  std::function<void()> on_click) {
    auto* cell = new MediaCell(icon, title, subtitle);
    cell->setHeight(kDialogRowHeight);
    if (!badge.empty()) cell->setBadge(badge);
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

// 音轨/字幕弹层的统一头部：标题在左、关闭 × 在右，不再用横跨整宽的底部返回按钮。
brls::Box* makeDialogHeader(brls::Dialog* dialog, const std::string& title) {
    const auto& pal = ui::palette();
    auto* head = new brls::Box();
    head->setAxis(brls::Axis::ROW);
    head->setAlignItems(brls::AlignItems::CENTER);
    head->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    head->setWidthPercentage(100.0f);
    head->setMarginBottom(8.0f);
    head->setPadding(0.0f, 14.0f, 0.0f, 14.0f);

    auto* label = new brls::Label();
    label->setText(title);
    label->setFontSize(ui::font::title());
    label->setTextColor(pal.text);
    head->addView(label);

    auto* close = new ToolButton("", ui::Icon::Close, 14.0f);
    close->setCompact(true);
    close->registerClickAction([dialog](brls::View*) {
        dialog->close();
        return true;
    });
    head->addView(close);
    return head;
}

} // namespace

// 把内容高度算出来，让对话框只占需要的空间。
// 固定 420 高度时，3 条字幕会留下一大片空白黑块，观感像「面板坏了」。
float contentHeight(brls::Box* list, float max_h) {
    float h = 0.0f;
    for (auto* child : list->getChildren()) h += child->getHeight();
    return std::min(max_h, h + 24.0f);
}

// **对话框里滚动区的可用高度。**
//
// 实测（第 147 轮）：字幕设置面板有 4 个分组标题 + 5 行（关闭/轨道/外挂/
// 加载外部/提前/延后，约 520px），而 `scroller` 高度写死 `contentHeight(list, 420)` ——
// 取 min(420, 实际)，结果：
//   · 「整体提前 0.5 秒」只剩标题，说明文字被「返回」按钮切掉
//   · 「整体延后 0.5 秒」完全看不见
// 商店截图 11 也拍进了这个缺陷。
//
// 上限改成「窗口逻辑高度减去对话框自身的固定开销」：
// 这样 800 高的 Deck 屏能放下全部内容，1080 屏更宽松；
// 内容真的超长时（比如字幕轨很多）仍会被限制并可以滚动。
float dialogScrollMax() {
    const float win_h = brls::Application::contentHeight > 0.0f
                            ? brls::Application::contentHeight
                            : 720.0f;
    // **上限直接按内容需求定。**
    //
    // 实测（第 147 轮，1280x800 / 1280x720 / 1920x1080 三种窗口）：
    //   字幕面板内容 = 4 个分组标题(46) + 5 行(64) ≈ 528 逻辑像素
    //   800p 窗口：对话框可用滚动区 536 → 放得下
    //   1080p 窗口：逻辑高只有 720，滚动区仅 451 → 放不下
    //     （1920x1080 是 1.5 倍缩放，逻辑尺寸与 720p 相同）
    //
    // 要「在任何窗口下都能看全」，上限就得 ≥ 528；同时保证
    // 「上限 + 按钮/边距(约 75)」不超过逻辑屏高（720 时 605 < 720）。
    // 取 530：刚好覆盖全部内容，并留 2px 余量。
    //
    // 内容真的超长时（字幕轨很多）仍是滚动——ScrollingFrame 会处理。
    (void)win_h;
    return 530.0f;
}

void TrackSelectionDialog::showSubtitleDialog(
    const std::vector<TrackInfo>& sub_tracks,
    float current_delay,
    std::function<void(int track_id)> on_select_track,
    std::function<void(float delay)> on_adjust_delay,
    std::function<void()> on_load_external
) {
    brls::Box* container = new brls::Box();
    container->setAxis(brls::Axis::COLUMN);
    container->setWidth(620);

    brls::ScrollingFrame* scroller = new brls::ScrollingFrame();
    scroller->setHeight(dialogScrollMax());
    styleScrollingFrame(scroller);

    brls::Box* list = new brls::Box();
    list->setAxis(brls::Axis::COLUMN);
    list->setPaddingBottom(20.0f);

    brls::Dialog* dialog = new brls::Dialog(container);

    // v4 渐进式展示：没有任何字幕轨时不再显示「关闭字幕 / 整体提前延后」
    // 等无意义的操作，只留空状态与「加载外部字幕文件」主操作。
    if (sub_tracks.empty()) {
        std::string empty_hint = i18n::tr(
            "player.no_subtitles_desc", "该文件没有内嵌字幕，也不存在同名外挂字幕");
        auto* empty = new EmptyState(ui::Icon::Subtitles,
                                     i18n::tr("player.no_subtitles", "没有找到字幕轨道"),
                                     empty_hint);
        if (on_load_external) {
            empty->setAction(i18n::tr("player.load_external_sub", "加载外部字幕文件"),
                             [dialog, on_load_external]() {
                                 dialog->close();
                                 if (on_load_external) on_load_external();
                             },
                             ui::Icon::Plus);
        }
        list->addView(empty);
        scroller->setContentView(list);
        scroller->setHeight(contentHeight(list, dialogScrollMax()));
        container->addView(scroller);
        dialog->addButton(i18n::tr("common.back", "返回"), []() {});
        dialog->open();
        brls::Logger::info("字幕面板: 无可用轨道，仅显示空状态与加载外部字幕");
        return;
    }

    list->addView(new SectionHeader(i18n::tr("player.sub_track", "字幕") + " · " +
                                    std::to_string(sub_tracks.size()) + " " + i18n::tr("player.tracks_count", "条轨道")));

    // 1. 关闭字幕
    addRow(list, ui::Icon::SubtitlesOff, i18n::tr("player.sub_off", "关闭字幕"), i18n::tr("player.sub_off_desc", "不显示任何字幕轨道"), i18n::tr("common.close", "关闭"),
           [dialog, on_select_track]() {
               if (on_select_track) on_select_track(0);
               dialog->close();
           });

    // 2. 按「内嵌 / 外挂」分组列出
    auto build_group = [&](const std::string& group_title,
                           const std::vector<const TrackInfo*>& group) {
        if (group.empty()) return;
        list->addView(new SectionHeader(
            group_title + " · " + std::to_string(group.size())));

        for (const TrackInfo* t : group) {
            // 详情：格式 + 是否位图 + 当前状态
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
            addRow(list, t->is_bitmap() ? ui::Icon::Video : ui::Icon::Subtitles,
                   t->displayName(), detail, t->selected ? i18n::tr("player.in_use", "使用中") : "",
                   [dialog, on_select_track, tid]() {
                       if (on_select_track) on_select_track(tid);
                       dialog->close();
                   });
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
        list->addView(new SectionHeader(i18n::tr("player.other", "其他")));
        addRow(list, ui::Icon::Plus, i18n::tr("player.load_external_sub", "加载外部字幕文件"),
               i18n::tr("player.load_external_sub_desc", "支持 .srt / .ass / .vtt / .sup 等格式"), "",
               [dialog, on_load_external]() {
                   dialog->close();
                   if (on_load_external) on_load_external();
               });
    }

    // 4. 字幕延时微调
    list->addView(new SectionHeader(i18n::tr("player.timeline_adjust", "时间轴微调")));
    const std::string delay_desc =
        i18n::tr("player.current_offset", "当前偏移 ") + std::to_string((int)(current_delay * 1000)) + " ms";
    addRow(list, ui::Icon::SeekBack, i18n::tr("player.sub_advance_half_sec", "整体提前 0.5 秒"), delay_desc, "",
           [current_delay, on_adjust_delay]() {
               if (on_adjust_delay) on_adjust_delay(current_delay - 0.5f);
               brls::Application::notify(i18n::tr("player.sub_advanced", "字幕已提前 0.5 秒"));
           });
    addRow(list, ui::Icon::SeekForward, i18n::tr("player.sub_delay_half_sec", "整体延后 0.5 秒"), delay_desc, "",
           [current_delay, on_adjust_delay]() {
               if (on_adjust_delay) on_adjust_delay(current_delay + 0.5f);
               brls::Application::notify(i18n::tr("player.sub_delayed", "字幕已延后 0.5 秒"));
           });

    scroller->setContentView(list);
    scroller->setHeight(contentHeight(list, dialogScrollMax()));
    container->addView(scroller);

    dialog->addButton(i18n::tr("common.back", "返回"), []() {});
    dialog->open();
}

void TrackSelectionDialog::showAudioDialog(
    const std::vector<TrackInfo>& audio_tracks,
    std::function<void(int track_id)> on_select_track
) {
    brls::Box* container = new brls::Box();
    container->setAxis(brls::Axis::COLUMN);
    container->setWidthPercentage(100.0f);
    container->setAlignItems(brls::AlignItems::STRETCH);

    brls::ScrollingFrame* scroller = new brls::ScrollingFrame();
    scroller->setWidthPercentage(100.0f);
    styleScrollingFrame(scroller);

    brls::Box* list = new brls::Box();
    list->setAxis(brls::Axis::COLUMN);
    list->setWidthPercentage(100.0f);
    list->setPaddingBottom(8.0f);

    brls::Dialog* dialog = new brls::Dialog(container);
    // 短列表不需要 720 逻辑宽的大面板；收成 600 宽让两条轨道更紧凑。
    dialog->getAppletFrame()->setWidth(600.0f);
    container->addView(makeDialogHeader(
        dialog, i18n::tr("player.audio_track", "音轨") + " · " +
                    std::to_string(audio_tracks.size()) + " " +
                    i18n::tr("player.tracks_count", "条轨道")));

    MediaCell* focus_cell = nullptr;
    if (audio_tracks.empty()) {
        focus_cell = addRow(list, ui::Icon::Info,
                            i18n::tr("player.no_audio_tracks", "没有可切换的音轨"),
                            i18n::tr("player.no_audio_tracks_desc", "当前文件只包含一条音频或不含音频"),
                            "", nullptr);
    } else {
        for (const auto& track : audio_tracks) {
            std::string title = track.title;
            if (title.empty()) title = audioLangLabel(track.lang);
            if (title.empty()) {
                title = i18n::tr("player.audio_track_label", "音频轨道") + " #" +
                        std::to_string(track.id);
            }
            std::string detail;
            if (!track.codec.empty()) detail = upperCodec(track.codec);
            if (!track.title.empty() && !track.lang.empty()) {
                const std::string lang = audioLangLabel(track.lang);
                if (!lang.empty()) {
                    if (!detail.empty()) detail += " · ";
                    detail += lang;
                }
            }
            if (detail.empty()) detail = i18n::tr("player.audio_track_label", "音频轨道");

            const int tid = track.id;
            MediaCell* cell = addRow(
                list, ui::Icon::Audio, title, detail,
                track.selected ? i18n::tr("player.in_use", "使用中") : "",
                [dialog, on_select_track, tid]() {
                    if (on_select_track) on_select_track(tid);
                    dialog->close();
                });
            if (!focus_cell || track.selected) focus_cell = cell;
        }
    }

    scroller->setContentView(list);
    scroller->setHeight(contentHeight(list, dialogScrollMax()));
    container->addView(scroller);
    dialog->open();
    // 焦点默认落在当前使用中的音轨，用户按 A 即可确认，不必先跳过「返回」按钮。
    brls::sync([focus_cell]() {
        if (focus_cell && !brls::Application::isViewDead(focus_cell))
            brls::Application::giveFocus(focus_cell);
    });
}

} // namespace muvik
