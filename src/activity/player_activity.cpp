#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "utils/sleep_timer.hpp"
#include "view/track_menu.hpp"
#include "activity/player_activity.hpp"
#include "activity/player_drawer_activity.hpp"
#include "model/series_detector.hpp"
#include "playback/audio_player.hpp"
#include "utils/playback_history.hpp"
#include "utils/video_probe.hpp"
#include "utils/scanner.hpp"
#include "utils/i18n.hpp"
#include "view/media_cell.hpp"
#include "view/media_thumb.hpp"
#include "ui/icons.hpp"
#include <borealis/views/dialog.hpp>
#include <borealis/views/header.hpp>
#include <borealis/views/cells/cell_detail.hpp>
#include <borealis/views/scrolling_frame.hpp>
#include <filesystem>
#include <regex>
#include <thread>
#include <atomic>
#include <memory>
#include <cstdio>

namespace muvik {

PlayerActivity::PlayerActivity(const std::vector<MediaItem>& playlist, size_t initial_index)
    : playlist_(playlist), current_index_(initial_index) {}

PlayerActivity::~PlayerActivity() {
    // 离开视频播放页：若进入时暂停了后台音乐且曲目未变，恢复播放。
    // 只在确实由本页面暂停过时恢复，避免干扰用户手动暂停。
    if (paused_audio_by_video_) {
        auto& audio = AudioPlayer::getInstance();
        auto st = audio.getState();
        if (audio.isActive() && !st.playing && st.path == paused_audio_path_) {
            audio.resume();
            brls::Logger::info("离开视频播放页，恢复后台音乐: {}", st.title);
        }
        paused_audio_by_video_ = false;
    }
    for (auto& f : alive_flags_) {
        if (f) f->store(false);
    }
    alive_flags_.clear();
}

brls::View* PlayerActivity::createContentView() {
    player_view_ = new MPVPlayerView();
    player_view_->setGrow(1.0f);
    return player_view_;
}

void PlayerActivity::onContentAvailable() {
    Activity::onContentAvailable();

    // 播完自动切下一集
    player_view_->setOnFinishCallback([this]() {
        brls::Logger::info("播放结束: 当前第 {}/{} 集",
                           current_index_ + 1, playlist_.size());
        if (current_index_ + 1 < playlist_.size()) {
            current_index_++;
            brls::Logger::info("自动切换下一集 -> 第 {} 集", current_index_ + 1);
            playCurrentIndex();
        } else {
            // 已经是最后一集，退出播放器（回到文件浏览器）
            brls::Application::popActivity();
        }
    });

    // 手柄上一集/下一集切换
    player_view_->setOnPrevNextCallback([this](bool is_next) {
        if (is_next) {
            if (current_index_ + 1 < playlist_.size()) {
                current_index_++;
                playCurrentIndex();
            } else {
                brls::Application::notify(i18n::tr("player.last_episode", "已经是最后一集了"));
            }
        } else {
            if (current_index_ > 0) {
                current_index_--;
                playCurrentIndex();
            } else {
                brls::Application::notify(i18n::tr("player.first_episode", "已经是第一集了"));
            }
        }
    });

    // 播放列表（按 ↑ 打开）与「更多」抽屉
    player_view_->setOnShowPlaylistCallback([this]() { showPlaylistDialog(); });
    player_view_->setOnShowMoreCallback([this]() { showPlayerMoreDialog(); });

    brls::Logger::info("播放列表按键: ↑ (BUTTON_UP)");

    // 测试用：启动后自动打开播放列表，便于自动化验证对话框内容
    if (std::getenv("MUVIK_OPEN_PLAYLIST")) {
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        const CancellationToken cancel = tasks_.token();
        std::thread([this, alive, cancel]() {
            if (cancel.waitFor(150)) return;
            brls::sync([this, alive, cancel]() {
                if (cancel.cancelled() || !alive->load()) return;
                showPlaylistDialog();
            });
        }).detach();
    }

    // 测试钩子：打开「更多」抽屉（低频设置）
    if (std::getenv("MUVIK_OPEN_MORE")) {
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        const CancellationToken cancel = tasks_.token();
        std::thread([this, alive, cancel]() {
            if (cancel.waitFor(700)) return;
            brls::sync([this, alive, cancel]() {
                if (cancel.cancelled() || !alive->load()) return;
                showPlayerMoreDialog();
            });
        }).detach();
    }

    // 测试/截图用：自动打开音轨或字幕对话框。
    //
    // 这两个界面是播放器的核心交互（多音轨、字幕延时、外挂字幕），
    // 但原来只能靠按 X / Y 触发 —— 自动化截图拿不到。
    // 加了钩子后商店截图能覆盖到，冒烟测试也能断言对话框内容。
    // 测试钩子：MUVIK_NEXT_EP_AT_MS=<毫秒> 到点后切到下一集。
    //
    // 用于验证「换文件时哪些状态必须重置」。A-B 循环曾经就是漏掉的那个：
    // 区间是本文件的两个时间点，换剧集后毫无意义。
    if (const char* env = std::getenv("MUVIK_NEXT_EP_AT_MS")) {
        const int delay = std::atoi(env);
        if (delay > 0) {
            auto alive = std::make_shared<std::atomic<bool>>(true);
            alive_flags_.push_back(alive);
            const CancellationToken cancel = tasks_.token();
            std::thread([this, alive, cancel, delay]() {
                if (cancel.waitFor(delay)) return;
                brls::sync([this, alive, cancel]() {
                    if (cancel.cancelled() || !alive->load()) return;
                    if (current_index_ + 1 < playlist_.size()) {
                        current_index_++;
                        brls::Logger::info("[TEST] 切到下一集: {}/{}",
                                           current_index_ + 1, playlist_.size());
                        playCurrentIndex();
                    }
                });
            }).detach();
        }
    }

    for (const auto& hook : {std::pair{"MUVIK_OPEN_AUDIO_DLG", "audio"},
                             std::pair{"MUVIK_OPEN_SUB_DLG", "sub"}}) {
        if (!std::getenv(hook.first)) continue;
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        const std::string kind = hook.second;
        const CancellationToken cancel = tasks_.token();
        std::thread([this, alive, cancel, kind]() {
            // 等文件加载完成，否则 getTracks() 是空的
            if (cancel.waitFor(1200)) return;
            brls::sync([this, alive, cancel, kind]() {
                if (cancel.cancelled() || !alive->load()) return;
                if (kind == "audio") {
                    auto tracks = player_view_->getTracks("audio");
                    TrackSelectionDialog::showAudioDialog(
                        tracks, [this](int id) { player_view_->selectTrack("audio", id); });
                } else {
                    auto tracks = player_view_->getTracks("sub");
                    TrackSelectionDialog::showSubtitleDialog(
                        tracks, 0.0f,
                        [this](int id) { player_view_->selectTrack("sub", id); },
                        [](float) {}, []() {});
                }
            });
        }).detach();
    }

    // 测试钩子：MUVIK_OPEN_EXT_SUB_PICKER=1
    // 等文件加载完成后打开「选择字幕文件」选择器（`FilePickerActivity::files`）。
    //
    // 这是「加载外部字幕」的真实路径（Y 字幕面板 → 加载外部字幕文件）。
    // 此前**没有任何 UI 检查打开过 FilePickerActivity 的文件模式**
    //（第 228 轮）：它只被当成「目录选择器」验过文件夹模式。
    // 文件模式会按扩展名过滤（只列 .srt/.ass/.ssa/.vtt/.sup）、
    // 把与片名匹配的排最前、标「同名」徽标 —— 全都没人看过。
    if (std::getenv("MUVIK_OPEN_EXT_SUB_PICKER")) {
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        const CancellationToken cancel = tasks_.token();
        std::thread([this, alive, cancel]() {
            if (cancel.waitFor(1500)) return;
            brls::sync([this, alive, cancel]() {
                if (cancel.cancelled() || !alive->load() || !player_view_) return;
                brls::Logger::info("自检：打开外部字幕文件选择器");
                player_view_->openExternalSubtitlePicker();
            });
        }).detach();
    }

    // **视频与音乐互斥：视频开始前暂停后台音乐。**
    // 两套独立 mpv 引擎同时出声会让用户听到两路声音（视频对白 + 音乐），
    // 而且音乐继续推进会写进度。退出视频页时在析构里恢复（见 ~PlayerActivity）。
    {
        auto& audio = AudioPlayer::getInstance();
        auto st = audio.getState();
        if (audio.isActive() && st.playing) {
            audio.pause();
            paused_audio_path_ = st.path;
            paused_audio_by_video_ = true;
            brls::Logger::info("进入视频播放页，暂停后台音乐: {}", st.title);
        }
    }

    playCurrentIndex();
    brls::Application::giveFocus(player_view_);
}

namespace {

// 选集抽屉里的一行标题：优先使用真实集号 + 分集标题；
// 无法识别集号时退回 prettified 名称（绝不编造序号）。
std::string playlistRowTitle(const MediaItem& item, size_t index) {
    int season = 1, episode = 0;
    std::string clean;
    if (SeriesDetector::extractEpisodeInfo(item.name, season, episode, clean) && episode > 0) {
        const std::string ep = i18n::tr("series.ep_prefix", "第 ") +
                               std::to_string(episode) +
                               i18n::tr("series.total_suffix", " 集");
        std::string stem = item.displayTitle();
        std::string tail;
        static const std::regex re_ep(
            R"((?:[sS]\d{1,2}[\s._\-]*[eE]\d{1,4})|(?:[eE][pP]?\s*\d{1,4}))");
        std::smatch m;
        if (std::regex_search(stem, m, re_ep)) {
            tail = m.suffix().str();
        }
        static const std::regex re_tag(
            R"(\b(?:480p|720p|1080p|2160p|4k|hdr|hevc|avc|x264|x265|aac|web-dl|bluray|remux|10bit|8bit)\b)",
            std::regex::icase);
        tail = std::regex_replace(tail, re_tag, " ");
        for (char& c : tail) {
            if (c == '.' || c == '_' || c == '-') c = ' ';
        }
        std::string out;
        bool prev_space = true;
        for (char c : tail) {
            if (c == ' ' || c == '\t') {
                if (!prev_space && !out.empty()) out += ' ';
                prev_space = true;
            } else {
                out += c;
                prev_space = false;
            }
        }
        while (!out.empty() && out.back() == ' ') out.pop_back();
        return out.empty() ? ep : ep + " · " + out;
    }
    (void)index;
    const std::string pretty = item.prettyDisplayTitle();
    return pretty.empty() ? item.displayTitle() : pretty;
}

} // namespace

void PlayerActivity::showPlaylistDialog() {
    brls::Logger::info("showPlaylistDialog: 列表 {} 个", playlist_.size());
    if (playlist_.empty()) {
        brls::Application::notify(i18n::tr("player.playlist_empty", "播放列表为空"));
        return;
    }

    std::vector<PlayerDrawerRow> rows;
    rows.reserve(playlist_.size());
    for (size_t i = 0; i < playlist_.size(); ++i) {
        const auto& item = playlist_[i];
        const bool is_current = (i == current_index_);
        PlayerDrawerRow row;
        row.icon = ui::Icon::Video;
        row.title = playlistRowTitle(item, i);
        row.thumb = sceneSpecFor(item);
        row.has_thumb = true;

        // 当前项：副标题显示实时进度「01:07 / 02:00」；非当前项显示
        // 「上次看到 01:07」或总时长。当前播放由浅蓝底 + 右侧播放图标
        // 表达，不再叠加长文案与左侧蓝条。
        HistoryRecord rec;
        const bool has_rec = PlaybackHistory::getInstance().getRecord(item.path, rec);
        int64_t dur = (has_rec && rec.duration > 0) ? rec.duration : 0;
        if (dur <= 0) {
            const VideoProbe probe = probeVideo(item.path);
            dur = probe.duration_ms / 1000;
        }
        if (is_current) {
            const int64_t pos = (has_rec && rec.position > 0) ? rec.position : 0;
            if (dur > 0) {
                row.subtitle = MediaScanner::formatDuration(pos) + " / " +
                               MediaScanner::formatDuration(dur);
                row.progress = static_cast<float>(std::clamp(
                    static_cast<double>(pos) / static_cast<double>(dur), 0.0, 1.0));
            } else {
                row.subtitle = MediaScanner::formatDuration(pos);
                row.progress = -1.0f;
            }
        } else if (has_rec && rec.completed) {
            row.subtitle = i18n::tr("common.played", "已看完");
            row.progress = 1.0f;
        } else if (has_rec && canResume(rec)) {
            row.subtitle = i18n::tr("player.last_watched", "上次看到 ") +
                           MediaScanner::formatDuration(rec.position);
            if (dur > 0) {
                row.progress = static_cast<float>(std::clamp(
                    static_cast<double>(rec.position) / static_cast<double>(dur), 0.0, 1.0));
            }
        } else if (dur > 0) {
            row.subtitle = MediaScanner::formatDuration(dur);
            row.progress = -1.0f;
        }
        row.badge = "";
        row.selected = false;
        row.playing = is_current;
        row.close_on_activate = true;
        if (is_current) {
            // 当前项：选中即关闭，不做重新加载（避免打断正在播放的内容）
            row.on_activate = []() {};
        } else {
            row.on_activate = [this, i]() {
                current_index_ = i;
                playCurrentIndex();
            };
        }
        rows.push_back(std::move(row));
    }

    if (player_view_) player_view_->markOverlayOpened(true);
    auto* drawer = new PlayerDrawerActivity(
        i18n::tr("player.playlist", "播放列表") + " · " + std::to_string(playlist_.size()),
        std::string(), std::move(rows), current_index_);
    brls::Application::pushActivity(drawer);
    brls::Logger::info("播放列表抽屉已打开（当前第 {} 项）", current_index_ + 1);
    brls::Logger::info("播放列表对话框已打开");
}

void PlayerActivity::showPlayerMoreDialog() {
    std::vector<PlayerDrawerRow> rows;
    const bool has_player = (player_view_ != nullptr);

    // 播放速度（OSD 第一层不再放倍速胶囊，统一收到「更多」）
    if (has_player) {
        PlayerDrawerRow row;
        row.icon = ui::Icon::Speed;
        char spd[24];
        const double v = player_view_->getPlaybackSpeed();
        if (std::fabs(v - std::round(v)) < 0.05)
            std::snprintf(spd, sizeof(spd), "%d×", (int)std::round(v));
        else
            std::snprintf(spd, sizeof(spd), "%.1f×", v);
        row.title = i18n::tr("player.playback_speed", "播放速度");
        row.subtitle = std::string(i18n::tr("player.current", "当前 ")) + spd +
                       i18n::tr("player.press_a_cycle", " · 按 A 切换");
        row.close_on_activate = false;
        row.on_activate = [this]() {
            if (player_view_) player_view_->cyclePlaybackSpeed();
        };
        rows.push_back(std::move(row));
    }

    // A-B 循环（保持原来的档位说明与提示，不放进第一层 OSD）
    {
        const bool active = has_player && player_view_->abActive();
        PlayerDrawerRow row;
        row.icon = ui::Icon::Playlist;
        row.title = i18n::tr("player.ab_loop", "A-B 循环");
        row.subtitle = active
            ? i18n::tr("player.ab_on", "循环中（按 A 取消或重设）")
            : i18n::tr("player.ab_off", "按 A 依次设 A 点、B 点；再按取消");
        row.close_on_activate = false;
        row.on_activate = [this]() {
            if (!player_view_) return;
            const std::string msg = player_view_->cycleABLoop();
            brls::Application::notify(msg);
        };
        rows.push_back(std::move(row));
    }

    // 睡眠定时：循环切换档位（关 → 15 → 30 → 45 → 60 → 90 → 关）。
    {
        const bool on = has_player && player_view_->sleepTimerActive();
        std::string detail;
        if (on) {
            char buf[32];
            SleepTimer::formatRemaining(player_view_->sleepTimerRemaining(),
                                        buf, sizeof(buf));
            detail = std::string(i18n::tr("player.sleep_left", "剩余 ")) + buf +
                     i18n::tr("player.sleep_press_a", "（按 A 切换）");
        } else {
            detail = i18n::tr("player.sleep_off_hint",
                              "按 A 设定：15 / 30 / 45 / 60 / 90 分钟");
        }
        PlayerDrawerRow row;
        row.icon = ui::Icon::Clock;
        row.title = i18n::tr("player.sleep_timer", "睡眠定时");
        row.subtitle = detail;
        row.close_on_activate = false;
        row.on_activate = [this]() {
            if (!player_view_) return;
            const int64_t left = player_view_->sleepTimerRemaining();
            int next = 0;
            if (left > 0) {
                for (int preset : SleepTimer::kPresets) {
                    if (preset > 0 && preset * 60 > left) { next = preset; break; }
                }
                if (next == 0) next = 15;
            } else {
                next = SleepTimer::kPresets[1];
            }
            player_view_->setSleepTimer(next);
        };
        rows.push_back(std::move(row));
    }

    // 字幕样式（字号 / 颜色 / 描边 / 阴影循环）
    if (has_player) {
        auto* style = &player_view_->subtitleStyle();
        char scale_buf[16];
        std::snprintf(scale_buf, sizeof(scale_buf), "%.2f", style->scale());
        const std::string detail =
            i18n::tr("player.style_size", "字号 ") + scale_buf + "x · " +
            i18n::tr("sub_color." + style->colorName(), "白色") + " · " +
            i18n::tr("player.style_border", "描边") +
            (style->border() ? i18n::tr("common.on", "开")
                             : i18n::tr("common.off", "关")) + " " +
            i18n::tr("player.style_shadow", "阴影") +
            (style->shadow() ? i18n::tr("common.on", "开")
                             : i18n::tr("common.off", "关"));
        PlayerDrawerRow row;
        row.icon = ui::Icon::Subtitles;
        row.title = i18n::tr("player.sub_style", "字幕样式");
        row.subtitle = detail;
        row.close_on_activate = false;
        row.on_activate = [this]() {
            if (!player_view_) return;
            auto& st = player_view_->subtitleStyle();
            static int step = 0;
            switch (step % 4) {
                case 0: st.cycleScale(); break;
                case 1: st.cycleColor(); break;
                case 2: st.toggleBorder(); break;
                default: st.toggleShadow(); break;
            }
            ++step;
            player_view_->applySubtitleStyle();
            player_view_->subtitleStyle().save();
            brls::Application::notify(
                i18n::tr("player.sub_style_applied", "字幕样式已更新"));
        };
        rows.push_back(std::move(row));
    }

    // 音轨选择
    if (has_player) {
        PlayerDrawerRow row;
        row.icon = ui::Icon::Audio;
        row.title = i18n::tr("player.audio_track_short", "音轨");
        row.subtitle = i18n::tr("player.switch_audio", "切换音轨或静音");
        row.close_on_activate = false;
        row.on_activate = [this]() {
            if (!player_view_) return;
            auto tracks = player_view_->getTracks("audio");
            if (tracks.empty()) {
                brls::Application::notify(i18n::tr("player.no_more_audio", "没有可切换的音轨"));
                return;
            }
            TrackSelectionDialog::showAudioDialog(tracks, [this](int track_id) {
                if (player_view_) player_view_->selectTrack("audio", track_id);
            });
        };
        rows.push_back(std::move(row));
    }

    // 画面比例
    {
        PlayerDrawerRow row;
        row.icon = ui::Icon::Aspect;
        row.title = i18n::tr("player.aspect_ratio_short", "画面比例");
        row.subtitle = i18n::tr("player.aspect_ratio_desc_short", "按当前比例循环切换");
        row.close_on_activate = false;
        row.on_activate = [this]() {
            if (player_view_) player_view_->cycleAspectRatio();
        };
        rows.push_back(std::move(row));
    }

    // 触控锁定（与原型一致：双击解锁）
    {
        PlayerDrawerRow row;
        row.icon = ui::Icon::Lock;
        row.title = i18n::tr("player.touch_lock", "锁定触控");
        row.subtitle = i18n::tr("player.touch_lock_desc", "防止误触；双击屏幕解锁");
        row.close_on_activate = true;
        row.on_activate = [this]() {
            if (player_view_) player_view_->toggleTouchLock();
        };
        rows.push_back(std::move(row));
    }

    if (player_view_) player_view_->markOverlayOpened(false);
    auto* drawer = new PlayerDrawerActivity(
        i18n::tr("player.more_title", "播放设置"),
        i18n::tr("player.more_subtitle", "低频设置与增强功能"),
        std::move(rows), 0);
    brls::Application::pushActivity(drawer);
    brls::Logger::info("更多抽屉已打开");
}

void PlayerActivity::playCurrentIndex() {
    if (current_index_ >= playlist_.size()) return;

    const auto& item = playlist_[current_index_];

    // 检查本地文件是否存在，避免静默黑屏
    if (item.path.find("://") == std::string::npos && !std::filesystem::exists(item.path)) {
        brls::Logger::error("PlayerActivity: 文件不存在 {}", item.path);
        brls::Dialog* dialog = new brls::Dialog(i18n::tr("player.play_failed", "播放失败\n\n视频文件不存在或已被移动：\n") + item.path);
        dialog->addButton(i18n::tr("common.back", "返回"), []() {
            brls::Application::popActivity();
        });
        dialog->open();
        return;
    }
    
    // 检查历史断点记录
    int64_t resume_pos = 0;
    HistoryRecord rec;
    if (PlaybackHistory::getInstance().getRecord(item.path, rec)) {
        // 与列表、剧集页共用同一个判定（见 playback_history.hpp 的 canResume）。
        // 这里决定**真的从哪里开始播**，是用户唯一能感知的那一处，
        // 必须和其它几处说的一致。
        if (canResume(rec)) {
            resume_pos = rec.position;
        }
    }

    player_view_->setStreamHeaders(stream_headers_);
    // 标题栏显示 prettified 名称（去掉扩展名与发布组尾巴），与卡片一致；
    // 日志里的「打开文件 <path>」仍走 path，不受影响。
    const std::string shown_title = item.prettyDisplayTitle();
    player_view_->openFile(item.path, shown_title.empty() ? item.name : shown_title,
                           resume_pos, item.matched_subtitles);
}

} // namespace muvik
