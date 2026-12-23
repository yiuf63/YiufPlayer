#include <atomic>
#include <string>
#include "utils/display_mode.hpp"
#include "utils/app_paths.hpp"
#include "utils/i18n.hpp"
#include "utils/atomic_file.hpp"

#include <cstdlib>
#include <fstream>
#include <cctype>

#if !defined(TESTING_WITHOUT_BOREALIS)
#include <borealis/core/application.hpp>
#include <borealis/core/video.hpp>
#include <borealis/core/input.hpp>
#include <borealis/core/logger.hpp>
#include "utils/pc_input.hpp"
#include "view/mpv_player.hpp"
#endif

namespace muvik {

namespace {

std::string trim(std::string s) {
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    size_t start = 0;
    while (start < s.size() && std::isspace((unsigned char)s[start])) start++;
    return s.substr(start);
}

void logInfo(const std::string& msg) {
#if !defined(TESTING_WITHOUT_BOREALIS)
    brls::Logger::info("{}", msg);
#else
    (void)msg;
#endif
}

} // namespace

bool DisplayMode::resolveFullscreen() {
    // 1. 显式环境变量：MUVIK_WINDOW（窗口测试/指定分辨率）强制窗口模式
    if (std::getenv("MUVIK_WINDOW")) {
        logInfo("DisplayMode: 检测到 MUVIK_WINDOW，使用窗口模式");
        return false;
    }

    // 2. 环境变量 MUVIK_FULLSCREEN（用于 CI、测试脚本或临时调试覆盖）
    if (const char* env = std::getenv("MUVIK_FULLSCREEN")) {
        std::string s = trim(env);
        if (s == "0" || s == "false" || s == "no" || s == "window" || s == "off") {
            logInfo("DisplayMode: MUVIK_FULLSCREEN=" + std::string(env) + "，使用窗口模式");
            return false;
        }
        if (s == "1" || s == "true" || s == "yes" || s == "fullscreen" || s == "on") {
            logInfo("DisplayMode: MUVIK_FULLSCREEN=" + std::string(env) + "，使用全屏模式");
            return true;
        }
    }

    // 3. 用户配置文件（~/.config/muvik/fullscreen）
    std::ifstream f(AppPaths::configFile("fullscreen"));
    if (f) {
        std::string line;
        if (std::getline(f, line)) {
            std::string s = trim(line);
            if (s == "0" || s == "false" || s == "window" || s == "off") {
                logInfo("DisplayMode: 配置文件设置窗口模式");
                return false;
            }
            if (s == "1" || s == "true" || s == "fullscreen" || s == "on") {
                logInfo("DisplayMode: 配置文件设置全屏模式");
                return true;
            }
        }
    }

    // 4. 默认：全屏（符合掌机 / 主机 / 电视沉浸式影音体验）
    logInfo("DisplayMode: 默认采用全屏模式");
    return true;
}

bool DisplayMode::isFullscreen() {
#if !defined(TESTING_WITHOUT_BOREALIS)
    return VideoContext::FULLSCREEN;
#else
    return false;
#endif
}

void DisplayMode::setFullscreen(bool fullscreen, bool persist) {
#if !defined(TESTING_WITHOUT_BOREALIS)
    if (isFullscreen() == fullscreen) {
        if (persist) {
            AppPaths::ensureDir(AppPaths::configDir());
            atomicWriteFile(AppPaths::configFile("fullscreen"),
                            fullscreen ? "fullscreen\n" : "window\n");
        }
        return;
    }

    auto* platform = brls::Application::getPlatform();
    if (platform && platform->getVideoContext()) {
        platform->getVideoContext()->fullScreen(fullscreen);
    } else {
        VideoContext::FULLSCREEN = fullscreen;
    }
#endif

    if (persist) {
        AppPaths::ensureDir(AppPaths::configDir());
        atomicWriteFile(AppPaths::configFile("fullscreen"),
                        fullscreen ? "fullscreen\n" : "window\n");
    }
}

void DisplayMode::toggleFullscreen(bool persist) {
    const bool target = !isFullscreen();
    setFullscreen(target, persist);
#if !defined(TESTING_WITHOUT_BOREALIS)
    brls::Application::notify(target ? i18n::tr("display.fullscreen_on", "已切换为全屏模式")
                                     : i18n::tr("display.fullscreen_off", "已切换为窗口模式"));
#endif
}

namespace {
// 键盘→手柄映射触发计数（供冒烟测试断言）
std::atomic<int> g_kbd_map_fires{0};
}  // namespace

int DisplayMode::keyboardMapFireCount() {
    return g_kbd_map_fires.load();
}

void DisplayMode::setupGlobalKeyBindings() {
#if !defined(TESTING_WITHOUT_BOREALIS)
    auto* platform = brls::Application::getPlatform();
    if (!platform || !platform->getInputManager()) return;

    platform->getInputManager()->getKeyboardKeyStateChanged()->subscribe([](brls::KeyState state) {
        if (!state.pressed) return;

        // 有键盘输入即进入键鼠提示模式（键帽从手柄图标切到 Enter/Esc 等）。
        brls::Application::reportInputSource(true);

        brls::Activity* top = brls::Application::getTopActivity();
        MPVPlayerView* player = top
            ? dynamic_cast<MPVPlayerView*>(top->getContentView())
            : nullptr;
        PcInputContext ctx;
        ctx.player = (player != nullptr);
        ctx.textInput = brls::Application::isTextInputActive();

        const PcKeyAction action = mapPcKey(state.key, state.mods, ctx);
        if (action == PcKeyAction::None) return;
        // 开关类动作忽略键盘自动重复（否则按住 Space 会反复播放/暂停）。
        if (state.repeated) {
            switch (action) {
                case PcKeyAction::Fullscreen:
                case PcKeyAction::Quit:
                case PcKeyAction::PrevTab:
                case PcKeyAction::NextTab:
                case PcKeyAction::Activate:
                case PcKeyAction::Back:
                case PcKeyAction::PlayerTogglePlay:
                case PcKeyAction::PlayerMute:
                case PcKeyAction::PlayerSubtitle:
                case PcKeyAction::PlayerAudio:
                case PcKeyAction::PlayerSpeedDown:
                case PcKeyAction::PlayerSpeedUp:
                case PcKeyAction::PlayerSpeedCycle:
                case PcKeyAction::PlayerAspect:
                case PcKeyAction::PlayerLock:
                case PcKeyAction::PlayerPlaylist:
                case PcKeyAction::PlayerControlBar:
                    return;
                default:
                    break;
            }
        }
        g_kbd_map_fires.fetch_add(1);

        switch (action) {
            case PcKeyAction::Fullscreen:
                toggleFullscreen(true);
                break;
            case PcKeyAction::Quit:
                brls::Application::quit();
                break;
            case PcKeyAction::PrevTab:
                brls::Application::injectButton(brls::BUTTON_LB);
                break;
            case PcKeyAction::NextTab:
                brls::Application::injectButton(brls::BUTTON_RB);
                break;
            case PcKeyAction::NavigateUp:
                brls::Application::injectButton(brls::BUTTON_UP);
                break;
            case PcKeyAction::NavigateDown:
                brls::Application::injectButton(brls::BUTTON_DOWN);
                break;
            case PcKeyAction::NavigateLeft:
                brls::Application::injectButton(brls::BUTTON_LEFT);
                break;
            case PcKeyAction::NavigateRight:
                brls::Application::injectButton(brls::BUTTON_RIGHT);
                break;
            case PcKeyAction::Activate:
                brls::Application::injectButton(brls::BUTTON_A);
                break;
            case PcKeyAction::Back:
                brls::Application::injectButton(brls::BUTTON_B);
                break;
            case PcKeyAction::ButtonX:
                brls::Application::injectButton(brls::BUTTON_X);
                break;
            case PcKeyAction::ButtonY:
                brls::Application::injectButton(brls::BUTTON_Y);
                break;

            // ── 播放器快捷键 ──
            case PcKeyAction::PlayerTogglePlay:
                if (player) player->togglePlayPause();
                break;
            case PcKeyAction::PlayerSeekBack10:
                if (player) player->seek(-10);
                break;
            case PcKeyAction::PlayerSeekForward10:
                if (player) player->seek(10);
                break;
            case PcKeyAction::PlayerSeekBack15:
                if (player) player->seek(-15);
                break;
            case PcKeyAction::PlayerSeekForward15:
                if (player) player->seek(15);
                break;
            case PcKeyAction::PlayerVolumeDown:
                if (player) player->setVolume(player->getVolume() - 5);
                break;
            case PcKeyAction::PlayerVolumeUp:
                if (player) player->setVolume(player->getVolume() + 5);
                break;
            case PcKeyAction::PlayerMute:
                if (player) player->toggleMute();
                break;
            case PcKeyAction::PlayerSubtitle:
                brls::Application::injectButton(brls::BUTTON_Y);
                break;
            case PcKeyAction::PlayerAudio:
                brls::Application::injectButton(brls::BUTTON_X);
                break;
            case PcKeyAction::PlayerSpeedDown:
                if (player) player->stepPlaybackSpeed(-1);
                break;
            case PcKeyAction::PlayerSpeedUp:
                if (player) player->stepPlaybackSpeed(1);
                break;
            case PcKeyAction::PlayerSpeedCycle:
                brls::Application::injectButton(brls::BUTTON_RSB);
                break;
            case PcKeyAction::PlayerAspect:
                brls::Application::injectButton(brls::BUTTON_LSB);
                break;
            case PcKeyAction::PlayerLock:
                brls::Application::injectButton(brls::BUTTON_START);
                break;
            case PcKeyAction::PlayerPlaylist:
                brls::Application::injectButton(brls::BUTTON_UP);
                break;
            case PcKeyAction::PlayerControlBar:
                brls::Application::injectButton(brls::BUTTON_DOWN);
                break;
            default:
                break;
        }
    });
#endif
}

int DisplayMode::getTargetFps() {
    // 1. 显式环境变量 MUVIK_FPS 优先覆盖
    if (const char* env = std::getenv("MUVIK_FPS")) {
        int v = std::atoi(env);
        return v >= 0 ? v : 0;
    }

    // 2. 用户配置文件 ~/.config/muvik/fps_limit
    std::ifstream f(AppPaths::configFile("fps_limit"));
    if (f) {
        std::string line;
        if (std::getline(f, line)) {
            std::string s = trim(line);
            if (!s.empty()) {
                int v = std::atoi(s.c_str());
                if (v >= 0) return v;
            }
        }
    }

    // 3. 默认：0（跟随屏幕刷新率 / 垂直同步，不强加软上限）
    // 这样 Steam Deck LCD (60Hz)、Steam Deck OLED (90Hz)、外接高刷屏 (120Hz/144Hz) 都能原生跑满
    return 0;
}

void DisplayMode::setTargetFps(int fps, bool persist) {
    if (persist) {
        AppPaths::ensureDir(AppPaths::configDir());
        std::ofstream f(AppPaths::configFile("fps_limit"), std::ios::trunc);
        if (f) {
            f << fps << "\n";
        }
    }
}

std::string DisplayMode::getFpsLimitLabel(int fps) {
    if (fps <= 0) return i18n::tr("fps.auto", "自动（跟随屏幕 / 垂直同步）");
    if (fps == 30) return i18n::tr("fps.30", "30 FPS（极致省电）");
    if (fps == 40) return i18n::tr("fps.40", "40 FPS（掌机平衡）");
    if (fps == 48) return i18n::tr("fps.48", "48 FPS（24fps 影视匹配）");
    if (fps == 60) return i18n::tr("fps.60", "60 FPS（标准 LCD）");
    if (fps == 90) return i18n::tr("fps.90", "90 FPS（Steam Deck OLED）");
    if (fps == 120) return i18n::tr("fps.120", "120 FPS（外接高刷）");
    if (fps == 144) return i18n::tr("fps.144", "144 FPS（电竞高刷）");
    return std::to_string(fps) + " FPS";
}

} // namespace muvik
