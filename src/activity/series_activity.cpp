#include "activity/series_activity.hpp"
#include "view/status_strip_view.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <vector>
#include <string>
#include <thread>
#include <borealis.hpp>
#include <borealis/views/applet_frame.hpp>
#include <borealis/views/scrolling_frame.hpp>

#include "activity/player_activity.hpp"
#include "plugin/plugin_manager.hpp"
#include "plugin/js_plugin.hpp"
#include "ui/design.hpp"
#include "ui/icons.hpp"
#include "utils/i18n.hpp"
#include "utils/playback_history.hpp"
#include "utils/scanner.hpp"
#include "view/media_cell.hpp"
#include "view/now_playing_bar.hpp"
#include "view/tool_button.hpp"

namespace muvik {

SeriesActivity::SeriesActivity(SeriesGroup series)
    : series_(std::move(series)) {}

SeriesActivity::~SeriesActivity() {
    for (auto& f : alive_flags_) {
        if (f) f->store(false);
    }
    alive_flags_.clear();
}

brls::View* SeriesActivity::createContentView() {
    const auto& pal = ui::palette();

    auto* root = new brls::Box();
    root->setAxis(brls::Axis::COLUMN);
    root->setGrow(1.0f);
    root->setPadding(16.0f, 28.0f, 16.0f, 28.0f);

    // ── 顶部 Hero 区域：海报/信息、简介、快捷续播按钮 ──
    auto* hero = new brls::Box();
    hero->setAxis(brls::Axis::COLUMN);
    hero->setWidthPercentage(100.0f);
    hero->setMarginBottom(16.0f);

    // 标题行（包含可见的返回按钮与作品标题）
    auto* title_box = new brls::Box();
    title_box->setAxis(brls::Axis::ROW);
    title_box->setAlignItems(brls::AlignItems::CENTER);
    title_box->setMarginBottom(6.0f);

    auto* back_btn = new ToolButton(i18n::tr("common.back", "返回"), ui::Icon::Back, 12.0f);
    back_btn->setMarginRight(14.0f);
    back_btn->registerClickAction([](brls::View*) {
        brls::Application::popActivity();
        return true;
    });
    title_box->addView(back_btn);

    std::string full_title = series_.title;
    if (!series_.release_date.empty()) {
        full_title += " (" + series_.release_date.substr(0, 4) + ")";
    }

    auto* title_lbl = new brls::Label();
    title_lbl->setText(full_title);
    title_lbl->setFontSize(ui::font::title());
    title_lbl->setTextColor(pal.text);
    title_box->addView(title_lbl);
    hero->addView(title_box);

    // 标签与评分：流派 · ★ 评分 · 共 X 集
    std::string tag_text;
    if (!series_.genres.empty()) tag_text += series_.genres + " · ";
    if (series_.rating > 0.0) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "★ %.1f · ", series_.rating);
        tag_text += buf;
    }
    tag_text += i18n::tr("series.total_prefix", "共 ") + std::to_string(series_.episodes.size()) + i18n::tr("series.total_suffix", " 集");

    auto* tag_lbl = new brls::Label();
    tag_lbl->setText(tag_text);
    tag_lbl->setFontSize(ui::font::caption());
    tag_lbl->setTextColor(pal.accent);
    tag_lbl->setMarginBottom(8.0f);
    hero->addView(tag_lbl);

    // 剧集剧情概要
    if (!series_.overview.empty()) {
        auto* desc_lbl = new brls::Label();
        desc_lbl->setText(series_.overview);
        desc_lbl->setFontSize(ui::font::body());
        desc_lbl->setTextColor(pal.textDim);
        desc_lbl->setLineHeight(1.35f);
        desc_lbl->setMarginBottom(12.0f);
        hero->addView(desc_lbl);
    }

    // 主操作按钮：继续播放 / 从头播放
    std::string play_label;
    if (series_.last_watched_idx >= 0 && series_.last_watched_idx < (int)series_.episodes.size()) {
        // 用**真实季集号**，不是下标 +1。
        //
        // 实测（fixture: mixed-directory-with-missing-episodes）：
        // 目录里只有 S01E05 和 S01E08，上次看的是 E08。
        // E08 的下标是 1，写成「第 2 集」—— 用户会以为文件放错了。
        // 文件名里没有集号时（OP/ED、录屏）才退回下标。
        const int real_ep = series_.episodeOf(static_cast<size_t>(series_.last_watched_idx));
        const int shown_ep = (real_ep > 0) ? real_ep : (series_.last_watched_idx + 1);
        play_label = i18n::tr("series.resume_ep", "继续播放：第 ") + std::to_string(shown_ep) + i18n::tr("series.total_suffix", " 集");
        if (series_.last_watched_pos > 0) {
            play_label += " (" + MediaScanner::formatDuration(series_.last_watched_pos) + ")";
        }
    } else {
        play_label = i18n::tr("series.from_ep1", "从第 1 集开始播放");
    }

    play_btn_ = new ToolButton(play_label, ui::Icon::Play, 14.0f);
    play_btn_->setActive(true);
    play_btn_->registerClickAction([this](brls::View*) {
        int idx = (series_.last_watched_idx >= 0) ? series_.last_watched_idx : 0;
        playEpisode(static_cast<size_t>(idx));
        return true;
    });
    hero->addView(play_btn_);

    root->addView(hero);

    // ── 分隔线 ──
    auto* line = new brls::Box();
    line->setWidthPercentage(100.0f);
    line->setHeight(1.0f);
    line->setMarginBottom(12.0f);
    root->addView(line);

    // ── 选集列表区域 ──
    auto* scroller = new brls::ScrollingFrame();
    scroller->setGrow(1.0f);
    scroller->setWidthPercentage(100.0f);
    scroller->setMarginRight(20.0f);
    styleScrollingFrame(scroller);

    episode_list_ = new brls::Box();
    episode_list_->setAxis(brls::Axis::COLUMN);
    episode_list_->setWidthPercentage(100.0f);

    refreshEpisodeList();

    scroller->setContentView(episode_list_);
    root->addView(scroller);

    // 注册返回动作至容器节点
    root->registerAction(i18n::tr("common.back", "返回"), brls::ControllerButton::BUTTON_B,
                         [](brls::View*) {
                             brls::Application::popActivity();
                             return true;
                         });
    scroller->registerAction(i18n::tr("common.back", "返回"), brls::ControllerButton::BUTTON_B,
                            [](brls::View*) {
                                brls::Application::popActivity();
                                return true;
                            });

    // **给播放按钮配手柄快捷键。**
    //
    // 之前这个页面只有「返回」一个动作，底部提示栏就是孤零零的
    //「返回 / OK」。播放按钮只能用触摸点 —— 而这是掌机，用户八成
    // 在用手柄，找不到「怎么开始看」。
    //
    // 用 X 键而不是 A/START：A 要留给列表项的「打开某一集」，
    // START 在很多页是菜单键。X 在各页面里习惯作「附加动作」。
    root->registerAction(i18n::tr("series.play_from_start", "播放"),
                         brls::ControllerButton::BUTTON_X,
                         [this](brls::View*) {
                             // 与点击播放按钮完全同一条路径：
                             // 有观看记录就从上次那集继续，否则第一集。
                             const int idx = (series_.last_watched_idx >= 0)
                                                 ? series_.last_watched_idx : 0;
                             this->playEpisode(static_cast<size_t>(idx));
                             return true;
                         });

    frame_ = new brls::AppletFrame(root);
    // 顶栏补上时间 / 电量：掌机上这些信息不该因为进了二级页就消失。
    view::attachStatusStrip(frame_);
    frame_->setTitle(series_.title.empty() ? i18n::tr("media.series_detail", "剧集详情") : series_.title);
    frame_->setIcon(BRLS_ASSET("icon/icon.png"));

    NowPlayingBar::install(frame_);

    // 测试钩子：MUVIK_SERIES_PLAY=1 —— 打开后模拟按 X 键（播放）。
    //
    // 剧集页的「播放 / 继续播放」按钮此前只验证过「页面能打开、进度徽标
    // 随历史变化」，**没验证过按 X 真能进播放页**（第 231 轮）。
    // 走真实动作注册（`Application::handleAction`），不是直接调 playEpisode。
    if (std::getenv("MUVIK_SERIES_PLAY")) {
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        std::thread([this, alive]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(600));
            brls::sync([this, alive]() {
                if (!alive->load()) return;
                brls::Logger::info("自检：剧集页按 X 播放");
                brls::Application::injectButton(brls::BUTTON_X);
            });
        }).detach();
    }

    return frame_;
}

void SeriesActivity::onContentAvailable() {
    Activity::onContentAvailable();

    // 确保无论焦点在何处，手柄或快捷键按 B 均能安全退出当前剧集详情页面
    this->registerAction(i18n::tr("common.back", "返回"), brls::ControllerButton::BUTTON_B,
                         [](brls::View*) {
                             brls::Application::popActivity();
                             return true;
                         });

    if (play_btn_) {
        brls::Application::giveFocus(play_btn_);
    }
}

void SeriesActivity::refreshEpisodeList() {
    if (!episode_list_) return;
    episode_list_->clearViews();

    if (series_.episodes.empty()) {
        episode_list_->addView(new EmptyState(
            ui::Icon::Video, i18n::tr("series.no_eps", "暂无剧集分集"),
            i18n::tr("series.no_eps_desc", "未能检索到可播放的媒体分集文件")));
        return;
    }

    auto& hist = PlaybackHistory::getInstance();

    for (size_t i = 0; i < series_.episodes.size(); ++i) {
        const auto& item = series_.episodes[i];

        std::string detail = MediaScanner::formatFileSize(item.size);
        if (!item.matched_subtitles.empty()) {
            detail += i18n::tr("series.has_sub", " · 含字幕");
        }

        auto* cell = new MediaCell(ui::Icon::Video, item.name, detail);
        cell->setHeight(64.0f);

        HistoryRecord rec;
        if (hist.getRecord(item.path, rec)) {
            if (rec.completed) {
                cell->setBadge(i18n::tr("common.played", "已看完"));
                cell->setProgress(1.0f);
            } else if (rec.duration > 0 && rec.position > 10) {
                float ratio = static_cast<float>((double)rec.position / rec.duration);
                cell->setProgress(ratio);
                std::string badge_str = i18n::tr("series.watched_prefix", "看到 ") + MediaScanner::formatDuration(rec.position);
                if (static_cast<int>(i) == series_.last_watched_idx) {
                    badge_str += i18n::tr("series.continue_suffix", " · 续播");
                }
                cell->setBadge(badge_str);
            }
        }

        cell->registerClickAction([this, i](brls::View*) {
            playEpisode(i);
            return true;
        });

        episode_list_->addView(cell);
    }
}

void SeriesActivity::playEpisode(size_t index) {
    if (index >= series_.episodes.size()) return;

    // 检查是否为流媒体插件剧集（Kazumi 模型），调用 loadLinks 解析真实播放直链与 Headers
    auto js_plug = PluginManager::getInstance().getJSPlugin(series_.folder_path);
    if (js_plug && js_plug->hasMediaStream()) {
        const auto& ep = series_.episodes[index];
        brls::Application::notify(i18n::tr("series.resolving", "正在解析剧集播放直链…"));
        std::string folder_path = series_.folder_path;
        auto episodes = series_.episodes;
        std::string ep_path = ep.path;
        std::thread([folder_path, episodes, index, ep_path]() {
            PlayLinksResult links;
            bool ok = PluginManager::getInstance().loadStreamLinks(folder_path, ep_path, links);
            brls::sync([episodes, index, ok, links]() {
                if (ok && !links.streams.empty()) {
                    std::vector<MediaItem> resolved_episodes = episodes;
                    resolved_episodes[index].path = links.streams[0].url;
                    auto* player = new PlayerActivity(resolved_episodes, index);
                    if (!links.streams[0].headers.empty()) {
                        player->setStreamHeaders(links.streams[0].headers);
                    }
                    brls::Application::pushActivity(player);
                } else {
                    brls::Application::pushActivity(new PlayerActivity(episodes, index));
                }
            });
        }).detach();
        return;
    }

    brls::Application::pushActivity(new PlayerActivity(series_.episodes, index));
}

} // namespace muvik
