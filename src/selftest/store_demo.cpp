// 商店预告片真实交互导览。
//
// 为什么放在程序内部而不是外部脚本点鼠标：
//   1. 本机 macOS 没有稳定的屏幕录制/合成鼠标权限，抓帧走 GL 帧缓冲；
//   2. 外部 xdotool 在 Linux 容器里也没有安装，且窗口焦点/时序不稳定；
//   3. 这里用的是与用户完全相同的输入路径：Application::injectButton()
//      走手柄动作链，键盘字符走 InputManager 的真实 char 事件通道。
// 这样录出来的每一帧都是实际运行中的 deck-player，不是截图幻灯片。

#include "selftest/store_demo.hpp"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <string>

#include <borealis.hpp>
#include <borealis/core/application.hpp>
#include <borealis/core/input.hpp>
#include <borealis/core/platform.hpp>

#include "activity/file_browser_activity.hpp"
#include "activity/player_activity.hpp"
#include "activity/series_activity.hpp"
#include "model/media_library.hpp"
#include "view/media_cell.hpp"
#include "view/media_folder_card.hpp"

namespace muvik {

namespace {

using Clock = std::chrono::steady_clock;

enum class Phase {
    WaitReady,
    HomeNav,
    FolderNav,
    SeriesNav,
    Player,
    LeavePlayer,
    SearchOpen,
    SearchType,
    Settings,
    Done,
};

struct DemoState {
    bool active = false;
    Phase phase = Phase::WaitReady;
    Clock::time_point t0{};
    long long start_ms = 8500;    // 导览从主循环启动后的第几毫秒开始
    long long end_ms = 58000;     // 到点后退出主循环（录制约 end_ms-at_ms）
    long long phase_start = 0;
    long long next_action = 0;
    long long player_start = 0;
    int step = 0;
    int attempts = 0;
    bool focus_ready = false;
    std::string folder_path;
};

DemoState g;

long long envInt(const char* name, long long fallback) {
    const char* v = std::getenv(name);
    if (!v || !*v) return fallback;
    try {
        return std::stoll(v);
    } catch (...) {
        return fallback;
    }
}

long long nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               Clock::now() - g.t0)
        .count();
}

std::string baseName(const std::string& p) {
    if (p.empty()) return {};
    return std::filesystem::path(p).filename().string();
}

std::string describeFocus() {
    brls::View* f = brls::Application::getCurrentFocus();
    if (!f) return "null";
    if (auto* card = dynamic_cast<MediaFolderCard*>(f))
        return "MediaFolderCard(" + baseName(card->path()) + ")";
    if (auto* cell = dynamic_cast<MediaCell*>(f))
        return "MediaCell(" + baseName(cell->identity()) + ")";
    return f->describe();
}

void enter(Phase p, long long now) {
    g.phase = p;
    g.phase_start = now;
    g.step = 0;
    g.attempts = 0;
    g.next_action = now;
    g.focus_ready = false;
    brls::Logger::info("[demo] enter phase {}", static_cast<int>(p));
}

void press(brls::ControllerButton b, const char* what, long long now,
           long long next_delay_ms) {
    brls::Logger::info("[demo] {} at {}ms", what, now);
    brls::Application::injectButton(b);
    g.next_action = now + next_delay_ms;
}

bool topFileBrowser(FileBrowserActivity** out = nullptr) {
    auto* fb = dynamic_cast<FileBrowserActivity*>(
        brls::Application::getTopActivity());
    if (out) *out = fb;
    return fb != nullptr;
}

bool topPlayer() {
    return dynamic_cast<PlayerActivity*>(
               brls::Application::getTopActivity()) != nullptr;
}

bool topSeries() {
    return dynamic_cast<SeriesActivity*>(
               brls::Application::getTopActivity()) != nullptr;
}

}  // namespace

void startStoreDemo() {
    if (!std::getenv("MUVIK_DEMO_TOUR")) return;
    g = DemoState{};
    g.active = true;
    g.t0 = Clock::now();
    const char* at = std::getenv("MUVIK_FRAMEGRAB_AT_MS");
    const long long at_ms = at ? std::atoll(at) : 8000;
    // 抓帧起点后留 600ms 的开场空镜（干净媒体库首页），再开始操作。
    g.start_ms = at_ms + 600;
    g.end_ms = envInt("MUVIK_DEMO_TOUR_END_MS", 58000);
    brls::Logger::info("[demo] 已启动：start_ms={} end_ms={}",
                       g.start_ms, g.end_ms);
}

bool tickStoreDemo() {
    if (!g.active) return false;
    const long long now = nowMs();

    // 安全兜底：即使中间某个界面没按预期出现，也保证进程能结束。
    if (now > g.end_ms + 3000 && g.phase != Phase::Done) {
        brls::Logger::warning("[demo] 超时强制结束 at {}ms", now);
        g.active = false;
        return true;
    }

    switch (g.phase) {
        case Phase::WaitReady: {
            if (now < g.start_ms) return false;
            FileBrowserActivity* fb = nullptr;
            if (!topFileBrowser(&fb)) return false;
            if (MediaLibrary::getInstance().isScanning()) return false;
            if (MediaLibrary::getInstance().getVideos().size() < 5) return false;
            if (fb->activeTabForTest() != 0) return false;
            brls::Logger::info("[demo] ready: focus={} videos={}",
                               describeFocus(),
                               MediaLibrary::getInstance().getVideos().size());
            enter(Phase::HomeNav, now);
            g.next_action = now + 300;
            return false;
        }

        case Phase::HomeNav: {
            if (g.step == 0) {
                // 用真实方向键把焦点从「继续观看」移到媒体库目录卡。
                if (now < g.next_action) return false;
                brls::View* f = brls::Application::getCurrentFocus();
                if (auto* card = dynamic_cast<MediaFolderCard*>(f)) {
                    if (card->path().find("星河夜航") == std::string::npos) {
                        // 仓库有两个媒体库；焦点可能先落到第二个，左右挪一格。
                        if (g.attempts < 4) {
                            g.attempts++;
                            press((g.attempts % 2 == 1) ? brls::BUTTON_LEFT
                                                       : brls::BUTTON_RIGHT,
                                  "find-series-folder", now, 450);
                        } else {
                            g.folder_path = card->path();
                            g.step = 1;
                            g.next_action = now + 350;
                        }
                        return false;
                    }
                    g.folder_path = card->path();
                    g.step = 1;
                    g.next_action = now + 350;
                    brls::Logger::info("[demo] 目录卡已聚焦: {}",
                                       describeFocus());
                    return false;
                }
                if (g.attempts >= 10) {
                    // 兜底：直接取默认焦点，避免导览卡死。
                    FileBrowserActivity* fb = nullptr;
                    if (topFileBrowser(&fb) && fb) fb->resetFocusForTest();
                    g.attempts = 0;
                    g.next_action = now + 400;
                    return false;
                }
                g.attempts++;
                press(brls::BUTTON_DOWN, "home-down", now, 450);
                return false;
            }
            if (g.step == 1) {
                if (now < g.next_action) return false;
                press(brls::BUTTON_RIGHT, "browse-next-card", now, 650);
                g.step = 2;
                return false;
            }
            if (g.step == 2) {
                if (now < g.next_action) return false;
                press(brls::BUTTON_LEFT, "browse-back-card", now, 650);
                g.step = 3;
                return false;
            }
            if (g.step == 3) {
                if (now < g.next_action) return false;
                press(brls::BUTTON_A, "open-folder", now, 1200);
                g.step = 4;
                return false;
            }
            if (g.step == 4) {
                if (now < g.next_action) return false;
                brls::Logger::info("[demo] phase HomeNav done");
                enter(Phase::FolderNav, now);
                g.next_action = now + 450;
            }
            return false;
        }

        case Phase::FolderNav: {
            if (g.step < 2) {
                FileBrowserActivity* fb = nullptr;
                if (!topFileBrowser(&fb) || !fb) {
                    brls::Logger::warning("[demo] 文件夹页意外消失，focus={}",
                                          describeFocus());
                    enter(Phase::LeavePlayer, now);
                    g.next_action = now + 300;
                    return false;
                }
            }
            if (g.step == 0) {
                if (now < g.next_action) return false;
                brls::View* f = brls::Application::getCurrentFocus();
                // 文件夹聚合出来的剧集行没有 identity（只有 path 在回调捕获里），
                // 不能再按 identity 非空筛选；只要焦点落在 MediaCell 上即可。
                if (dynamic_cast<MediaCell*>(f)) {
                    brls::Logger::info("[demo] 剧集条目已聚焦: {}",
                                       describeFocus());
                    g.step = 1;
                    g.next_action = now + 800;
                    return false;
                }
                if (g.attempts >= 8) {
                    // 兜底：仍按 A（在文件夹页里焦点若在返回行则无效，
                    // 因此重试几次后直接退出本阶段由后续阶段诊断）。
                    brls::Logger::warning("[demo] 未找到剧集条目，focus={}",
                                          describeFocus());
                    g.step = 1;
                    g.next_action = now + 400;
                    return false;
                }
                g.attempts++;
                press(brls::BUTTON_DOWN, "folder-down", now, 420);
                return false;
            }
            if (g.step == 1) {
                if (now < g.next_action) return false;
                press(brls::BUTTON_A, "open-series", now, 1500);
                g.step = 2;
                return false;
            }
            if (g.step == 2) {
                if (now < g.next_action) return false;
                if (topSeries()) {
                    brls::Logger::info("[demo] phase FolderNav done");
                    enter(Phase::SeriesNav, now);
                    g.next_action = now + 1400;
                } else {
                    brls::Logger::warning("[demo] 未进入剧集页，focus={}",
                                          describeFocus());
                    g.step = 1;
                    g.next_action = now + 600;
                }
            }
            return false;
        }

        case Phase::SeriesNav: {
            if (!topSeries()) {
                if (topPlayer()) {
                    g.player_start = now;
                    enter(Phase::Player, now);
                    g.next_action = now + 5500;
                }
                return false;
            }
            if (g.step == 0) {
                if (now < g.next_action) return false;
                press(brls::BUTTON_DOWN, "series-focus-episode", now, 750);
                g.step = 1;
                return false;
            }
            if (g.step == 1) {
                if (now < g.next_action) return false;
                press(brls::BUTTON_A, "play-episode", now, 1500);
                g.step = 2;
                return false;
            }
            if (g.step == 2) {
                if (now < g.next_action) return false;
                if (topPlayer()) {
                    g.player_start = now;
                    brls::Logger::info("[demo] phase SeriesNav done");
                    enter(Phase::Player, now);
                    g.next_action = now + 5500;
                } else if (g.attempts < 2) {
                    g.attempts++;
                    press(brls::BUTTON_A, "play-retry", now, 900);
                } else {
                    brls::Logger::warning("[demo] 无法进入播放页，focus={}",
                                          describeFocus());
                    g.step = 0;
                    g.next_action = now + 500;
                }
            }
            return false;
        }

        case Phase::Player: {
            // 注意：选集抽屉/音轨/字幕对话框会压在 PlayerActivity 之上，
            // 此时 topPlayer() 为 false 是预期状态，不能据此提前退出本阶段。
            if (now < g.next_action) return false;
            switch (g.step) {
                case 0:
                    // 等待自动 OSD 隐藏（4.5s）后按 A：暂停并显示 OSD。
                    press(brls::BUTTON_A, "player-pause", now, 2300);
                    g.step = 1;
                    return false;
                case 1:
                    // OSD 活跃且焦点在播放/暂停：再按 A 恢复播放。
                    press(brls::BUTTON_A, "player-resume", now, 800);
                    g.step = 2;
                    return false;
                case 2:
                    press(brls::BUTTON_B, "player-hide-osd", now, 500);
                    g.step = 3;
                    return false;
                case 3:
                    press(brls::BUTTON_RIGHT, "player-seek-forward", now, 1600);
                    g.step = 4;
                    return false;
                case 4:
                    // 快进唤出的 OSD 焦点在进度条上：第一次 B 只退出进度条焦点，
                    // 第二次 B 才会收起控制栏（否则随后 ↑ 会被 OSD 吃掉）。
                    press(brls::BUTTON_B, "player-leave-progress-focus", now, 600);
                    g.step = 5;
                    return false;
                case 5:
                    press(brls::BUTTON_B, "player-hide-seek-osd", now, 600);
                    g.step = 6;
                    return false;
                case 6:
                    press(brls::BUTTON_UP, "player-open-playlist", now, 2700);
                    g.step = 7;
                    return false;
                case 7:
                    press(brls::BUTTON_B, "player-close-playlist", now, 700);
                    g.step = 8;
                    return false;
                case 8:
                    press(brls::BUTTON_X, "player-open-audio", now, 2300);
                    g.step = 9;
                    return false;
                case 9:
                    press(brls::BUTTON_B, "player-close-audio", now, 700);
                    g.step = 10;
                    return false;
                case 10:
                    press(brls::BUTTON_Y, "player-open-subtitle", now, 2700);
                    g.step = 11;
                    return false;
                case 11:
                    press(brls::BUTTON_B, "player-close-subtitle", now, 700);
                    g.step = 12;
                    return false;
                case 12:
                    brls::Logger::info("[demo] phase Player done");
                    enter(Phase::LeavePlayer, now);
                    g.next_action = now + 350;
                    return false;
                default:
                    return false;
            }
        }

        case Phase::LeavePlayer: {
            FileBrowserActivity* fb = nullptr;
            if (topFileBrowser(&fb) && fb && !fb->libraryInFolderForTest() &&
                fb->activeTabForTest() == 0) {
                if (now >= g.next_action + 500) {
                    brls::Logger::info("[demo] phase LeavePlayer done");
                    enter(Phase::SearchOpen, now);
                    g.next_action = now + 500;
                }
                return false;
            }
            if (now < g.next_action) return false;
            if (g.attempts >= 10) {
                brls::Logger::warning("[demo] 返回首页超时，focus={}",
                                      describeFocus());
                enter(Phase::SearchOpen, now);
                g.next_action = now + 500;
                return false;
            }
            g.attempts++;
            press(brls::BUTTON_B, "leave-back", now, 700);
            return false;
        }

        case Phase::SearchOpen: {
            if (now < g.next_action) return false;
            if (g.step == 0) {
                FileBrowserActivity* fb = nullptr;
                if (!topFileBrowser(&fb) || !fb) return false;
                brls::Logger::info("[demo] open search keyboard");
                fb->promptSearch();
                g.step = 1;
                g.next_action = now + 1300;
                return false;
            }
            // 此时栈顶已经是搜索键盘对话框，不能再要求 top 是 FileBrowserActivity。
            brls::Logger::info("[demo] phase SearchOpen done");
            enter(Phase::SearchType, now);
            g.next_action = now + 500;
            return false;
        }

        case Phase::SearchType: {
            static const unsigned int kChars[] = {'x', 'h', 'y', 'h'};
            if (g.step < 4) {
                if (now < g.next_action) return false;
                auto* platform = brls::Application::getPlatform();
                auto* im = platform ? platform->getInputManager() : nullptr;
                if (im && im->getKeyboardCharInputEvent()) {
                    const unsigned int cp = kChars[g.step];
                    brls::Logger::info("[demo] type '{}'", static_cast<char>(cp));
                    im->getKeyboardCharInputEvent()->fire(cp);
                }
                g.step++;
                g.next_action = now + 340;
                return false;
            }
            if (g.step == 4) {
                if (now < g.next_action) return false;
                press(brls::BUTTON_START, "search-submit", now, 1600);
                g.step = 5;
                return false;
            }
            if (g.step == 5) {
                if (now < g.next_action) return false;
                brls::Logger::info("[demo] search results focus={}",
                                   describeFocus());
                g.step = 6;
                g.next_action = now + 1900;
                return false;
            }
            if (g.step == 6) {
                if (now < g.next_action) return false;
                brls::Logger::info("[demo] phase SearchType done");
                enter(Phase::Settings, now);
                g.next_action = now + 400;
            }
            return false;
        }

        case Phase::Settings: {
            if (now < g.next_action) return false;
            switch (g.step) {
                case 0:
                    press(brls::BUTTON_START, "open-settings-tab", now, 1900);
                    g.step = 1;
                    return false;
                case 1:
                    press(brls::BUTTON_DOWN, "settings-nav-1", now, 700);
                    g.step = 2;
                    return false;
                case 2:
                    press(brls::BUTTON_DOWN, "settings-nav-2", now, 700);
                    g.step = 3;
                    return false;
                case 3:
                    press(brls::BUTTON_A, "settings-select-category", now, 1800);
                    g.step = 4;
                    return false;
                case 4:
                    // 设置是第 4 个标签（索引 3）；按 RB 回到索引 0 的媒体库。
                    // 不要按 LB 连退 3 次：中间会经过「文件」页，把本机挂载的
                    // 卷名/路径录进预告片（隐私问题）。
                    press(brls::BUTTON_RB, "tab-next-to-library", now, 1300);
                    g.step = 5;
                    return false;
                case 5:
                    brls::Logger::info("[demo] phase Settings done");
                    enter(Phase::Done, now);
                    return false;
                default:
                    return false;
            }
        }

        case Phase::Done: {
            if (now >= g.end_ms) {
                brls::Logger::info("[demo] 导览完成 at {}ms", now);
                g.active = false;
                return true;
            }
            return false;
        }
    }
    return false;
}

}  // namespace muvik
