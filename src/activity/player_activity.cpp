#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "utils/sleep_timer.hpp"
#include "view/track_menu.hpp"
#include "activity/player_activity.hpp"
#include "playback/audio_player.hpp"
#include "utils/playback_history.hpp"
#include "utils/i18n.hpp"
#include "view/media_cell.hpp"
#include "ui/icons.hpp"
#include <borealis/views/dialog.hpp>
#include <borealis/views/header.hpp>
#include <borealis/views/cells/cell_detail.hpp>
#include <borealis/views/scrolling_frame.hpp>
#include <filesystem>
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

    // 播放列表（按 ↑ 打开）
    player_view_->setOnShowPlaylistCallback([this]() { showPlaylistDialog(); });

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

void PlayerActivity::showPlaylistDialog() {
    brls::Logger::info("showPlaylistDialog: 列表 {} 个", playlist_.size());
    if (playlist_.empty()) {
        brls::Application::notify(i18n::tr("player.playlist_empty", "播放列表为空"));
        return;
    }

    brls::Box* container = new brls::Box();
    container->setAxis(brls::Axis::COLUMN);
    container->setWidth(680);

    brls::ScrollingFrame* scroller = new brls::ScrollingFrame();
    scroller->setHeight(420);
    styleScrollingFrame(scroller);

    brls::Box* list = new brls::Box();
    list->setAxis(brls::Axis::COLUMN);
    list->setPaddingBottom(20.0f);

    brls::Dialog* dialog = new brls::Dialog(container);
    list->addView(new SectionHeader(i18n::tr("player.playlist", "播放列表") + " · " +
                                    std::to_string(playlist_.size())));

    // A-B 循环操作行。
    //
    // 手柄键位已经排满（A/B/XY/方向/LT·RT/LB·RB/L3·R3/START 都有归属），
    // 而 BUTTON_BACK 在 Android 上等同系统返回键、不能用（见
    // mpv_player.cpp 关于全屏键的注释）。所以把它放在播放列表这个
    // 「功能菜单」里 —— nPlayer / MX Player 也是把 A-B 放在功能菜单。
    {
        const bool active = player_view_ && player_view_->abActive();
        auto* ab = new MediaCell(
            ui::Icon::Playlist,
            i18n::tr("player.ab_loop", "A-B 循环"),
            active ? i18n::tr("player.ab_on", "循环中（按 A 取消或重设）")
                   : i18n::tr("player.ab_off", "按 A 依次设 A 点、B 点；再按取消"));
        ab->registerClickAction([this](brls::View*) {
            if (player_view_) {
                const std::string msg = player_view_->cycleABLoop();
                brls::Application::notify(msg);
            }
            return true;
        });
        list->addView(ab);
    }

    // 睡眠定时：按一次循环切换档位（关 → 15 → 30 → 45 → 60 → 90 → 关）。
    //
    // 用「循环切换」而不是弹出二级菜单：手柄上多一层菜单就多一次操作，
    // 而档位只有 6 个、都是常见值，循环切换反而更快。
    {
        const bool on = player_view_ && player_view_->sleepTimerActive();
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
        auto* sl = new MediaCell(ui::Icon::Clock,
                                 i18n::tr("player.sleep_timer", "睡眠定时"), detail);
        sl->registerClickAction([this](brls::View*) {
            if (!player_view_) return true;
            // 当前档位 → 下一档
            const int64_t left = player_view_->sleepTimerRemaining();
            int next = 0;
            if (left > 0) {
                // 找到当前所在档位（可能已被倒计时改变，取最接近的更大档）
                for (int preset : SleepTimer::kPresets) {
                    if (preset > 0 && preset * 60 > left) { next = preset; break; }
                }
                if (next == 0) next = 15;   // 已在最后一档 → 回到第一档
            } else {
                next = SleepTimer::kPresets[1];   // 未激活 → 第一个档位
            }
            player_view_->setSleepTimer(next);
            return true;
        });
        list->addView(sl);
    }

    // 字幕样式：三项都可循环切换，改完立刻 applySubtitleStyle()。
    {
        auto* style = player_view_ ? &player_view_->subtitleStyle() : nullptr;
        if (style) {
            // 用 std::string 拼接而不是 snprintf：
            //   · 参数里有 std::string（tr 的返回值），snprintf 要逐个 .c_str()
            //   · 颜色名是动态 key（"sub_color." + name），默认值只能是中文
            //     字符串字面量，snprintf 里更难读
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
            auto* srow = new MediaCell(ui::Icon::Subtitles,
                                       i18n::tr("player.sub_style", "字幕样式"),
                                       detail);
            srow->registerClickAction([this](brls::View*) {
                if (!player_view_) return true;
                // 一次点击循环一项，依次：字号 → 颜色 → 描边 → 阴影
                // 用四段循环而不是二级菜单：手柄上多一层就多一次操作。
                auto& st = player_view_->subtitleStyle();
                static int step = 0;   // 每次打开对话框从字号开始
                switch (step % 4) {
                    case 0: st.cycleScale(); break;
                    case 1: st.cycleColor(); break;
                    case 2: st.toggleBorder(); break;
                    default: st.toggleShadow(); break;
                }
                ++step;
                player_view_->applySubtitleStyle();
                // 立刻落盘：否则重启后样式回到默认，用户会以为没生效
                player_view_->subtitleStyle().save();
                brls::Application::notify(
                    i18n::tr("player.sub_style_applied", "字幕样式已更新"));
                return true;
            });
            list->addView(srow);
        }
    }

    for (size_t i = 0; i < playlist_.size(); ++i) {
        const auto& item = playlist_[i];
        const bool is_current = (i == current_index_);

        // 详情：当前正在播放 / 是否有断点
        std::string detail;
        if (is_current) {
            detail = i18n::tr("player.playing", "正在播放");
        }
        HistoryRecord rec;
        if (PlaybackHistory::getInstance().getRecord(item.path, rec)) {
            if (rec.completed) {
                detail += detail.empty() ? i18n::tr("common.played", "已看完") : " · " + i18n::tr("common.played", "已看完");
            } else if (canResume(rec)) {
                const int mins = static_cast<int>(rec.position) / 60;
                const int secs = static_cast<int>(rec.position) % 60;
                char buf[32];
                // snprintf 需要 const char*，先取出再传（tr 返回 std::string）
                const std::string fmt =
                    i18n::tr("player.last_watched", "上次看到 %d:%02d");
                std::snprintf(buf, sizeof(buf), fmt.c_str(), mins, secs);
                detail += detail.empty() ? buf : std::string(" · ") + buf;
            }
        }

        // 不再拼接「序号. 」，因为文件名本身常带 01./02. 前缀，
        // 拼出来会变成「2. 02. Blade Runner 2049.mp4」。顺序由列表位置表达，
        // 当前项另有「播放中」badge。
        auto* cell = new MediaCell(ui::Icon::Video, item.prettyDisplayTitle(), detail);
        cell->setHeight(64.0f);
        cell->setBadge(is_current ? i18n::tr("player.playing", "播放中") : "");

        // 当前项：选中即关闭，不做重新加载（避免打断正在播放的内容）
        if (is_current) {
            cell->registerClickAction([dialog](brls::View*) {
                dialog->close();
                return true;
            });
        } else {
            cell->registerClickAction([this, dialog, i](brls::View*) {
                dialog->close();
                current_index_ = i;
                playCurrentIndex();
                return true;
            });
        }
        list->addView(cell);
    }

    scroller->setContentView(list);

    // 高度贴合内容：固定 420 时 3 集的列表会拖出一个大黑框
    float content_h = 0.0f;
    for (auto* child : list->getChildren()) content_h += child->getHeight();
    scroller->setHeight(std::min(420.0f, content_h + 24.0f));

    container->addView(scroller);

    dialog->addButton(i18n::tr("common.close", "关闭"), []() {});
    dialog->open();
    brls::Logger::info("播放列表对话框已打开");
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
