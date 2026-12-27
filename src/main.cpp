#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <string>
#include <vector>
#include <borealis.hpp>
#include "activity/file_browser_activity.hpp"
#include "playback/audio_player.hpp"
#include "utils/resource_locator.hpp"
#include "utils/i18n.hpp"
#include "utils/display_mode.hpp"
#include "utils/font_scale.hpp"
#include "utils/input_settings.hpp"
#include "utils/keymap.hpp"
#include "theme/muvik_theme.hpp"
#include "selftest/functional_smoke.hpp"
#include "selftest/store_demo.hpp"
#include "utils/frame_grabber.hpp"
#include "activity/series_activity.hpp"
#include "model/series_detector.hpp"
#include "utils/scanner.hpp"
#include "activity/player_activity.hpp"
#include "activity/plugin_manager_activity.hpp"
#include "activity/plugin_browser_activity.hpp"
#include "activity/now_playing_activity.hpp"
#include "plugin/plugin_manager.hpp"
#include "plugin/js_runtime.hpp"
#include "view/qr_code_view.hpp"
#include "network/web_portal.hpp"
#include "utils/app_paths.hpp"
#include "utils/crash_log.hpp"
#include "model/metadata_store.hpp"
#include <filesystem>
#include <cstdio>
#include <chrono>
#include <thread>
#include <algorithm>
#if defined(ANDROID)
#include <SDL2/SDL_main.h>
#elif defined(__SDL2__)
#include <SDL2/SDL.h>
#else
#include <borealis/core/platform.hpp>
#include <borealis/platforms/glfw/glfw_video.hpp>
#include <GLFW/glfw3.h>
#endif
#include <algorithm>
#include <vector>

int main(int argc, char* argv[]) {
    // 启动耗时基准。Deck Verified 关注「从点开到能用」的体感，
    // 这个数字要能测出来、能对比，不能靠感觉。
    const auto t_start = std::chrono::steady_clock::now();
    // 支持直接打开媒体文件：
    //   muvik /path/to/movie.mkv
    // 这样从文件管理器、Steam 快捷方式或命令行都能直接播放，
    // 也是自动化测试（抓帧验证）的唯一入口。
    std::string startup_file;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (!arg.empty() && arg[0] != '-') {
            std::error_code ec;
            if (std::filesystem::is_regular_file(arg, ec)) {
                startup_file = arg;
                break;
            }
            // 看起来像文件路径但不存在 —— 记一条日志。
            //
            // 行为不变（仍然忽略），因为要保证 Steam 启动选项里的
            // `%command%` 残留、发行版加的参数都不会让程序报错退出。
            // 但用户拖入一个不存在的文件时，静默忽略会让人困惑
            // （界面照常打开媒体库，看不出「刚才那个文件没打开」）。
            if (arg.find('/') != std::string::npos ||
                arg.find('\\') != std::string::npos) {
                brls::Logger::warning(
                    "启动参数看起来是路径但文件不存在，已忽略: {}", arg);
            }
        }
    }

    // 0. 启用落盘日志与崩溃处理。
    //
    // **比定位资源目录更早**：资源定位失败本身就可能让程序崩溃，
    // 那时候也需要有日志。这是唯一一个允许排在 ResourceLocator 之前的初始化。
    const std::string log_path = muvik::setupCrashLogging();
    if (!log_path.empty()) {
        brls::Logger::info("日志文件: {}", log_path);
    }

    // 测试钩子：MOUNT 崩溃验证。
    //
    // 审核清单里「崩溃上报：本地日志 + 崩溃处理器」是**声明**，
    // 但从来没人验证过它真的能捕获。这里主动制造一次段错误，
    // 由外部检查崩溃日志是否写出来了。
    //
    // 用 `MUVIK_CRASH_TEST=segv` 触发；值为 `abort` 时触发 SIGABRT。
    // 只在设置了环境变量时生效，正常启动完全不受影响。
    if (const char* crash_mode = std::getenv("MUVIK_CRASH_TEST")) {
        brls::Logger::warning("[TEST] 即将主动触发崩溃: {}", crash_mode);
        if (std::string(crash_mode) == "abort") {
            std::abort();
        } else {
            // 故意解引用空指针
            volatile int* p_null = nullptr;
            *p_null = 42;
        }
    }

    // 0.1 定位资源目录。
    //    borealis 把资源路径编译进二进制且为相对路径，因此必须把工作目录
    //    切到资源目录的父目录，否则从桌面启动器 / Flatpak 启动时
    //    字体与图标会加载失败。
    muvik::ResourceLocator::setup();

    // 初始化多语言支持
    muvik::i18n::init();

    // **把语言同步给 Borealis 框架层。**
    //
    // 项目自己的 i18n 只负责 `i18n::tr()` 的翻译表；但框架自己也有
    // 一批 `"hints/back"_i18n` 这样的字符串（AppletFrame 的返回提示、
    // 退出确认框等），它们由 `brls::i18n` 从 `resources/i18n/<locale>/`
    // 加载，用的是 `Platform::APP_LOCALE_DEFAULT`。
    //
    // 不设的话这个值是 `"auto"`，desktop 平台分支把它当空字符串处理，
    // 日志里能看到 `Set app locale:`（空）—— 框架文字永远走 EN 默认值，
    // 中文界面下就出现「中文界面 + 英文退出提示」的混排。
    //
    // 必须在 createWindow() 之前设，因为平台对象的构造里就读它。
    brls::Platform::APP_LOCALE_DEFAULT = muvik::i18n::getResolvedLanguage();

    // 1. 设置 Borealis 日志级别
    brls::Logger::setLogLevel(brls::LogLevel::LOG_INFO);

    // 2. 初始化 Borealis 引擎
    //
    // **必须捕获异常。**
    //
    // borealis 的 brls::fatal() 实现是 `throw std::logic_error(msg)`，
    // 而这里原本没有 try —— 于是任何初始化失败都会变成
    // std::terminate -> SIGABRT（退出码 134，还会 core dump）。
    //
    // 实测（Steam Deck，无图形环境时）：
    //     GLFW 65550: Failed to detect any supported platform
    //     Fatal error: glfw: failed to initialize
    //     terminate called after throwing an instance of 'std::logic_error'
    // 用户看到的是「点了没反应 / 闪退」，而不是「缺少图形环境」。
    //
    // 这在 Steam 上尤其重要：Steam 启动子进程的环境变量与桌面终端
    // 不同，DISPLAY / WAYLAND_DISPLAY 可能缺失，直接 abort 会让
    // Steam 记成「游戏崩溃」，也拿不到任何可读的错误。
    try {
        if (!brls::Application::init()) {
            brls::Logger::error("无法初始化 Borealis 应用引擎");
            return EXIT_FAILURE;
        }
    } catch (const std::exception& e) {
        brls::Logger::error("初始化失败：{}", e.what());
        std::fprintf(stderr,
            "\n无法启动图形界面：%s\n"
            "  原因通常是当前环境没有可用的显示服务。\n"
            "  · 桌面/掌机：确认在图形会话中启动（不是纯 SSH）\n"
            "  · Steam：确认通过 Steam 客户端启动，而不是直接执行 run.sh\n"
            "  · 若在 SSH 里测试，请设置 DISPLAY（如 export DISPLAY=:0）\n",
            e.what());
        return EXIT_FAILURE;
    }

    // 全屏显示机制：掌机 / 主机 / 电视场景默认全屏沉浸，
    // 同时支持配置文件持久化、MUVIK_WINDOW/MUVIK_FULLSCREEN 环境变量覆盖。
    VideoContext::FULLSCREEN = muvik::DisplayMode::resolveFullscreen();

    // 界面字号档位。必须在创建窗口和任何界面之前应用 ——
    // 各视图在构造时就取了字号，之后再改只影响新构建的视图。
    // 优先级：MUVIK_FONT_SCALE 环境变量 > 配置文件 > 默认标准。
    {
        const float applied = muvik::FontScale::resolve();
        brls::Logger::info("[FONT] 字号档位 scale={} (body={}px)",
                           applied, muvik::ui::font::body());

        // 测试钩子：循环切换字号 N 次（会保存）。
        // 用于端到端验证「改字号 → 重启后还在」——
        // 不必去点界面，也不必在单测里拉起整个 borealis。
        if (const char* env = std::getenv("MUVIK_FONT_SCALE_CYCLE")) {
            const int n = std::atoi(env);
            for (int i = 0; i < n; ++i) muvik::FontScale::cycle();
            brls::Logger::info("[TEST] 字号已循环 {} 次，当前 scale={}",
                               n, muvik::ui::font::scale());
        }
    }

    // 适配连接手柄的按键提示字体（Xbox/Steam Deck vs PlayStation vs Switch）
    muvik::Keymap::applyKeymapFont();

    // 默认创建窗口或全屏画面（针对 macOS Retina 大屏与外接显示器自适应）
    //
    // **GLFW 初始化在这里，不在 Application::init() 里。**
    //
    // 实测（无 DISPLAY 时）日志顺序：
    //     Keymap: 初始化按键提示字体为: ...      ← init() 已成功返回
    //     GLFW 65550: Failed to detect any supported platform
    //     Fatal error: glfw: failed to initialize
    //     terminate called after throwing an instance of 'std::logic_error'
    // 说明崩溃点在 createWindow()。第一版只把 try 包在 init() 上，
    // 因此没有拦住，Deck 上依然是 134（SIGABRT）+ core dump。
    try {
        brls::Application::createWindow("Yiuf Player");
    } catch (const std::exception& e) {
        brls::Logger::error("创建窗口失败：{}", e.what());
        std::fprintf(stderr,
            "\n无法创建窗口：%s\n"
            "  当前环境没有可用的图形显示服务。\n"
            "  · 桌面/掌机：请在图形会话中启动（不是纯 SSH）\n"
            "  · Steam：请通过 Steam 客户端启动\n"
            "  · SSH 测试：先 export DISPLAY=:0（或 :1）\n",
            e.what());
        return EXIT_FAILURE;
    }

    // 注册全局全屏快捷键（F11 / Alt+Enter / macOS Cmd+F）
    muvik::DisplayMode::setupGlobalKeyBindings();

    // 应用本项目自有配色，覆盖 borealis 默认的 Switch 风格深色主题。
    // 必须在窗口创建之后（主题在此阶段初始化完成）。
    muvik::applyMuvikTheme();

    // 应用手柄按键布局偏好（Xbox / Steam 标准 vs Nintendo Switch 反转）
    muvik::InputSettings::applySettings();

    // 绑定 JS 插件扫码弹窗回调
    muvik::JSRuntimeHost::setQRCodeHandler([](const std::string& title, const std::string& url, const std::string& hint) {
        brls::sync([title, url, hint]() {
            muvik::QRCodeView::showDialog(title, url, hint);
        });
    });
    muvik::JSRuntimeHost::setNotifyHandler([](const std::string& msg) {
        brls::sync([msg]() {
            brls::Application::notify(msg);
        });
    });

    // 掌机硬件环境或显式指定时，自动在后台静默拉起局域网 Web 门户服务
    if (muvik::AppPaths::isTrimUI() || std::getenv("MUVIK_PORTAL")) {
        muvik::WebPortal::getInstance().start(8888);
    }
    //   MUVIK_WINDOW=1280x800   （Steam Deck 原生分辨率）
    //   MUVIK_WINDOW=640x360    （小屏）
    //
    // 必须在 createWindow 之后再调 glfwSetWindowSize：
    // 直接改 Application::windowWidth 会被窗口创建流程覆盖（实测无效，
    // 三种尺寸抓出来的帧都是 1280x720）。
    if (const char* spec = std::getenv("MUVIK_WINDOW")) {
        unsigned int w = 0, h = 0;
        if (std::sscanf(spec, "%ux%u", &w, &h) == 2 && w >= 320 && h >= 200) {
#if defined(ANDROID) || defined(__SDL2__)
            brls::Logger::info("忽略 MUVIK_WINDOW={}（尺寸由设备决定）", spec);
#else
            auto* vc = dynamic_cast<brls::GLFWVideoContext*>(
                brls::Application::getPlatform()->getVideoContext());
            if (vc && vc->getGLFWWindow()) {
                glfwSetWindowSize(vc->getGLFWWindow(), (int)w, (int)h);
                // 必须同步更新 borealis 的缩放状态：
                // glfwSetWindowSize 不会触发 Application::setWindowSize，
                // 否则 windowScale / contentHeight 仍是旧窗口的值，
                // 导致 UI 按错误比例布局（实测 1024x600 下界面错乱）。
                brls::Application::setWindowSize((int)w, (int)h);
                brls::Logger::info("窗口尺寸被指定为 {}x{}", w, h);
            } else {
                brls::Logger::warning("无法获取窗口句柄，忽略 MUVIK_WINDOW");
            }
#endif
        } else {
            brls::Logger::warning("MUVIK_WINDOW 格式应为 宽x高，收到: {}", spec);
        }
    }

    // 不假定目标屏幕尺寸：以当前窗口实际尺寸为最小值基准，允许用户自由放大到
    // 1080p / 2K / 4K 或缩小，最大尺寸不设限。窗口初始尺寸由 borealis 依据
    // 显示器分辨率与缩放因子自动决定，掌机 800p 与桌面 4K 均可正常使用。
    uint32_t min_w = VideoContext::sizeW > 0 ? VideoContext::sizeW : 640;
    uint32_t min_h = VideoContext::sizeH > 0 ? VideoContext::sizeH : 360;
#if !defined(ANDROID)
    // Android 的窗口就是屏幕，没有「调整窗口大小」的概念，跳过。
    brls::Application::getPlatform()->setWindowSizeLimits(min_w, min_h, 0, 0);
#endif

    // 禁用默认的全局退出拦截（Borealis 默认会把 BUTTON_START 绑定为全局退出，
    // 导致手柄上的设置/菜单键 ☰ 按下后程序直接关闭，像闪退一样）。
    brls::Application::setGlobalQuit(false);

    // 3. 进入主界面；若指定了文件则直接开始播放
    if (!startup_file.empty()) {
        std::vector<muvik::MediaItem> playlist;
        muvik::MediaItem item;
        item.path = startup_file;
        item.name = std::filesystem::path(startup_file).filename().string();
        std::string ext = std::filesystem::path(startup_file).extension().string();
        item.extension = ext;
        item.type = muvik::MediaScanner::isSupportedAudioFormat(ext)
                        ? muvik::MediaType::Audio
                        : muvik::MediaType::Video;
        playlist.push_back(item);
        size_t startup_index = 0;

        // 若同目录下还有其他同类媒体，一并加入播放列表，支持自动连播。
        // 这让「用文件管理器打开某一集」也能顺带播完整季。
        {
            namespace fs = std::filesystem;
            fs::path dir = fs::path(startup_file).parent_path();
            std::error_code ec;
            if (!dir.empty()) {
                std::vector<muvik::MediaItem> siblings;
                try {
                    fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
                    fs::directory_iterator end;
                    while (!ec && it != end) {
                        try {
                            std::error_code reg_ec;
                            if (it->is_regular_file(reg_ec)) {
                                std::string p2 = it->path().string();
                                if (p2 != startup_file) {
                                    std::string e2 = it->path().extension().string();
                                    // **同类文件才进队列**：音频只收音频、视频只收视频。
                                    //
                                    // 原来条件写死「只收视频且启动文件是视频」——
                                    // 命令行打开一堆 mp3 时队列永远只有 1 首，
                                    // 「一首播完自动播下一首」（使用指南）在
                                    // 这条路径上不成立（第 223 轮实测）。
                                    // 媒体库点播走 playPlaylist，本来就有队列，
                                    // 两条路径行为不一致。
                                    const bool is_video_start =
                                        item.type == muvik::MediaType::Video;
                                    const bool match =
                                        is_video_start
                                            ? muvik::MediaScanner::isSupportedVideoFormat(e2)
                                            : muvik::MediaScanner::isSupportedAudioFormat(e2);
                                    if (match) {
                                        muvik::MediaItem sib;
                                        sib.path = p2;
                                        sib.name = it->path().filename().string();
                                        sib.extension = e2;
                                        sib.type = item.type;
                                        siblings.push_back(sib);
                                    }
                                }
                            }
                        } catch (...) {}
                        it.increment(ec);
                    }
                } catch (...) {}
                std::sort(siblings.begin(), siblings.end(),
                          [](const muvik::MediaItem& a, const muvik::MediaItem& b) {
                              return a.name < b.name;
                          });
                playlist.insert(playlist.end(), siblings.begin(), siblings.end());
                if (!siblings.empty())
                    brls::Logger::info("同目录另有 {} 个{}，已加入播放列表", siblings.size(),
                                       item.type == muvik::MediaType::Audio ? "音频" : "视频");
                // **整列表按文件名排序**，并记住启动文件的新位置。
                //
                // 原来把启动文件固定放在 index 0、同目录其他文件按名接在后面。
                // 于是从 `a2.mp3` 启动时队列是 [a2, a1]：点「上一首」无效
                //（`previous()` 在 index==0 时 return），点「下一首」回到 a1 ——
                // 顺序错乱（第 238 轮实测）。
                // 排序后队列是 [a1, a2]，启动 index 指向 a2，上一首/下一首
                // 都按目录里的自然顺序走。
                std::sort(playlist.begin(), playlist.end(),
                          [](const muvik::MediaItem& a, const muvik::MediaItem& b) {
                              return a.name < b.name;
                          });
                for (size_t i = 0; i < playlist.size(); ++i) {
                    if (playlist[i].path == startup_file) {
                        startup_index = i;
                        break;
                    }
                }
            }
        }

        auto* browser = new muvik::FileBrowserActivity();

        brls::Application::pushActivity(browser);

        // 音频必须走全局 AudioPlayer，才能保持后台播放；
        // 若错误地交给 PlayerActivity（视频播放器），退出界面音乐就停了。
        if (item.type == muvik::MediaType::Audio) {
            brls::Logger::info("直接播放音频: {}", startup_file);
            muvik::AudioPlayer::getInstance().playPlaylist(playlist, startup_index);
            // 测试/深链：直接打开全屏「正在播放」页（NowPlayingActivity）。
            //
            // 它平时只能从底部状态条点进去。**此前没有任何自动检查
            // 打开过这个 Activity**（第 224 轮）—— 页面纯自绘，
            // 布局/命中区/按钮画错都没有信号。
            if (std::getenv("MUVIK_OPEN_NOW_PLAYING")) {
                brls::Logger::info("打开正在播放页");
                brls::Application::pushActivity(new muvik::NowPlayingActivity());
            }
            // 测试钩子：在后台音乐播放时打开视频播放页，用于验证
            // 「视频开始前暂停音乐、离开后恢复」的互斥逻辑。
            if (const char* vpath = std::getenv("MUVIK_TEST_VIDEO_AFTER_AUDIO")) {
                if (vpath && *vpath) {
                    const std::string video_path = vpath;
                    const std::string video_name =
                        std::filesystem::path(video_path).filename().string();
                    std::thread([video_path, video_name]() {
                        std::this_thread::sleep_for(std::chrono::milliseconds(800));
                        brls::sync([video_path, video_name]() {
                            std::vector<muvik::MediaItem> vpl;
                            muvik::MediaItem vi;
                            vi.path = video_path;
                            vi.name = video_name;
                            vi.type = muvik::MediaType::Video;
                            vpl.push_back(vi);
                            brls::Logger::info("测试钩子：音频播放中打开视频 {}", video_name);
                            brls::Application::pushActivity(
                                new muvik::PlayerActivity(vpl, 0));
                            // 可选：过一会儿自动退出视频页，验证音乐恢复。
                            if (const char* close_env =
                                    std::getenv("MUVIK_TEST_VIDEO_CLOSE_MS")) {
                                const int close_ms = std::atoi(close_env);
                                if (close_ms > 0) {
                                    std::thread([close_ms]() {
                                        std::this_thread::sleep_for(
                                            std::chrono::milliseconds(close_ms));
                                        brls::sync([]() {
                                            if (brls::Application::getTopActivity()) {
                                                brls::Logger::info(
                                                    "测试钩子：关闭视频播放页");
                                                brls::Application::popActivity();
                                            }
                                        });
                                    }).detach();
                                }
                            }
                        });
                    }).detach();
                }
            }
        } else {
            brls::Logger::info("直接播放视频: {}", startup_file);
            brls::Application::pushActivity(
                new muvik::PlayerActivity(playlist, startup_index));
        }
    } else if (std::getenv("MUVIK_SEED_META")) {
        // 测试用：预置一条刮削元数据，验证视频库是否正确显示
        {
            muvik::MediaMetadata m;
            m.path = std::getenv("MUVIK_SEED_META");
            m.title = "星际穿越";
            m.overview = "一支探险队穿越虫洞寻找人类新家园。";
            m.rating = 8.7;
            m.release_date = "2014-11-07";
            m.runtime_minutes = 169;
            m.scraper_id = "demo";
            m.updated_at = 1700000000;
            muvik::MetadataStore::getInstance().put(m);
            muvik::MetadataStore::getInstance().save();
            brls::Logger::info("已预置元数据: {}", m.title);
        }
        brls::Application::pushActivity(new muvik::FileBrowserActivity());
    } else if (std::getenv("MUVIK_OPEN_BROWSER")) {
        // 直接进入指定或第一个含视频源插件的浏览界面，验证远程目录渲染
        brls::Application::pushActivity(new muvik::FileBrowserActivity());
        const char* target_plugin = std::getenv("MUVIK_PLUGIN_ID");
        auto plugins = muvik::PluginManager::getInstance().getPlugins();
        for (const auto& p : plugins) {
            if (target_plugin && p.id != target_plugin) continue;
            if (p.has_video_source) {
                brls::Logger::info("打开插件浏览: {} ({})", p.name, p.id);
                auto* act = new muvik::PluginBrowserActivity(p.path, p.name);
                if (const char* sub = std::getenv("MUVIK_BROWSE_PATH")) {
                    act->setInitialPath(sub);
                }
                // 打开后立即搜索（验证插件侧 search / 本地模糊过滤两条路径）
                if (const char* q = std::getenv("MUVIK_BROWSE_QUERY")) {
                    if (*q) act->setInitialSearch(q);
                }
                brls::Application::pushActivity(act);
                break;
            }
        }
    } else if (std::getenv("MUVIK_OPEN_SERIES")) {
        // 直接打开剧集详情页，便于截图与自动化验证。
        //
        // 为什么要专用钩子：剧集页是二级页面（媒体库 → 文件夹 → 剧集页），
        // 靠点击到达需要精确的坐标与次数，很容易点到别的东西
        //（实测两次点击都落到了播放页）。这里直接构造 SeriesGroup。
        brls::Application::pushActivity(new muvik::FileBrowserActivity());
        std::string root = std::getenv("MUVIK_OPEN_SERIES");
        auto items = muvik::MediaScanner::getInstance().listDirectory(root);
        auto det = muvik::SeriesDetector::detect(items);
        if (!det.series.empty()) {
            brls::Application::pushActivity(
                new muvik::SeriesActivity(det.series.front()));
            brls::Logger::info("已直接打开剧集页: {}（{} 集）",
                               det.series.front().title,
                               det.series.front().episodes.size());
        } else {
            brls::Logger::warning("MUVIK_OPEN_SERIES：目录里没有识别到剧集: {}", root);
        }
    } else if (std::getenv("MUVIK_OPEN_PLUGINS")) {
        // 直接打开插件管理页，便于自动化验证其渲染
        brls::Application::pushActivity(new muvik::FileBrowserActivity());
        brls::Application::pushActivity(new muvik::PluginManagerActivity());
    } else {
        brls::Application::pushActivity(new muvik::FileBrowserActivity());
    }

    // 4. 运行主循环
    //    每帧驱动后台音频引擎，使其在离开播放器界面后仍能持续解码与推进进度。
    //    若设置了 MUVIK_FRAMEGRAB，还会在主循环中抓取一帧画面后退出，
    //    用于在无法使用系统截图的环境下验证 UI 渲染。
    int frame_index = 0;
    // 帧率限制：从设置或环境变量读取。
    // target_fps == 0 表示自动跟随显示器刷新率（SteamOS 下由 Gamescope / VSync 自然同步，
    // 原生支持 Steam Deck LCD 60Hz、OLED 90Hz 以及外接高刷显示器 120Hz/144Hz）。
    const int configured_fps = muvik::DisplayMode::getTargetFps();
    int target_fps = configured_fps;
#if defined(__APPLE__)
    // macOS 上 GLFW 的 swapInterval 偶有失效，设 120 FPS 软兜底防止空转
    if (target_fps <= 0) target_fps = 120;
#endif
    const bool should_throttle = (target_fps > 0);
    const auto frame_budget = should_throttle
                                ? std::chrono::microseconds(1000000 / target_fps)
                                : std::chrono::microseconds(0);
    auto frame_start = std::chrono::steady_clock::now();

    // 自检：打印当前输入类型与按键图标，用于验证键盘/手柄区隔。
    // P2-4 起底栏提示设备切换有 500ms 防抖，因此等墙钟 700ms 后再打印一次，
    // 避免在无节流的抓帧循环里第 120 帧（<100ms）就误报仍是手柄图标。
    const bool print_keyicon = std::getenv("MUVIK_PRINT_KEYICON") != nullptr;
    bool keyicon_printed = false;
    const auto keyicon_t0 = std::chrono::steady_clock::now();
    // 自检：模拟一次键盘操作，验证输入类型能正确切到 KEYBOARD
    if (std::getenv("MUVIK_FAKE_KEYBOARD")) {
        brls::Application::reportInputSource(true);
        brls::Logger::info("已模拟键盘输入");
    }

    // 自检/截图钩子：在逻辑坐标（X,Y）注入一次鼠标移动。
    // 走与真实鼠标相同的 processInput 路径（悬停焦点 / 输入源切换 /
    // 顶部标签悬停高亮 / 提示栏键帽）。
    if (const char* mp = std::getenv("MUVIK_MOUSE_POS")) {
        int mx = 0, my = 0;
        if (std::sscanf(mp, "%d,%d", &mx, &my) == 2) {
            const int delay = std::getenv("MUVIK_MOUSE_POS_DELAY")
                ? std::atoi(std::getenv("MUVIK_MOUSE_POS_DELAY")) : 700;
            std::thread([mx, my, delay]() {
                std::this_thread::sleep_for(std::chrono::milliseconds(delay));
                brls::sync([mx, my]() {
                    brls::Application::injectRawMouse(
                        brls::Point(static_cast<float>(mx), static_cast<float>(my)),
                        brls::Point(1.0f, 0.0f), brls::Point(0.0f, 0.0f),
                        false, false, false);
                    brls::Application::setActiveEvent(true);
                    brls::Logger::info("自检：注入鼠标位置 ({},{})", mx, my);
                });
            }).detach();
        }
    }

    // 功能级冒烟测试（仅 MUVIK_SMOKE 时运行）
    muvik::runFunctionalSmoke();
    // 桌面键鼠冒烟测试（仅 MUVIK_PC_SMOKE 时运行）
    muvik::runPcInputSmoke();
    // 商店预告片导览（仅 MUVIK_DEMO_TOUR 时启用）：真实注入操作。
    muvik::startStoreDemo();

    while (brls::Application::mainLoop()) {
        // SIGTERM / SIGINT（Steam 退出游戏的信号）→ 正常退出流程。
        // 不这么做的后果见 crash_log.hpp 的说明：跳过清理会堆损坏。
        if (muvik::quitRequested()) {
            brls::Logger::info("收到退出信号，开始正常关闭");
            // **必须在退出主循环之前关掉音频与后台服务。**
            //
            // `brls::Application::mainLoop()` 返回 false 时，内部会立刻调用
            // `Application::exit()` —— 那里 `delete Application::platform`
            // 已经把 GLFW/GL 平台销毁了。之后再调 AudioPlayer::shutdown()
            // （要销毁 mpv 上下文、碰 GL 资源）就是在操作已释放的资源，
            // 典型症状是退出阶段 `corrupted double-linked list` + core dump。
            //
            // 实测 Deck：原顺序下 10/10 复现堆损坏。
            muvik::WebPortal::getInstance().stop();
            muvik::AudioPlayer::getInstance().shutdown();
            break;
        }

        muvik::AudioPlayer::getInstance().tick();

        // 首帧渲染完成时打一次启动耗时（只打一次）。
        if (frame_index == 1) {
            const double ms = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - t_start).count();
            brls::Logger::info("[启动] 从进程启动到首帧: {:.0f} ms", ms);
        }

        if (muvik::FrameGrabber::enabled()) {
            if (muvik::FrameGrabber::tick(frame_index)) {
                brls::Logger::info("FrameGrabber: 抓帧完成，退出");
                break;
            }
        }
        if (muvik::tickStoreDemo()) {
            brls::Logger::info("StoreDemo: 导览完成，退出");
            break;
        }
        ++frame_index;

        if (print_keyicon && !keyicon_printed && frame_index >= 30 &&
            std::chrono::steady_clock::now() - keyicon_t0 >= std::chrono::milliseconds(700)) {
            keyicon_printed = true;
            auto type = brls::Application::getInputType();
            const char* tn = (type == brls::InputType::KEYBOARD) ? "KEYBOARD"
                           : (type == brls::InputType::GAMEPAD)  ? "GAMEPAD"
                           : (type == brls::InputType::MOUSE)    ? "MOUSE"
                                                                : "TOUCH";
            brls::Logger::info("输入类型: {}", tn);
            brls::Logger::info("A 键图标: [{}]",
                brls::Hint::getKeyIcon(brls::ControllerButton::BUTTON_A));
            brls::Logger::info("B 键图标: [{}]",
                brls::Hint::getKeyIcon(brls::ControllerButton::BUTTON_B));
            auto mp = brls::Application::getMousePosition();
            brls::View* cf = brls::Application::getCurrentFocus();
            brls::Logger::info("鼠标位置: ({:.0f},{:.0f}) 光标绘制={} 焦点={}",
                mp.x, mp.y, brls::Application::isDrawCursor() ? "是" : "否",
                cf ? cf->describe() : "空");
        }

        // 补足本帧剩余时间，避免忙等空转
        if (!muvik::FrameGrabber::enabled() && should_throttle) {
            auto elapsed = std::chrono::steady_clock::now() - frame_start;
            if (elapsed < frame_budget) {
                std::this_thread::sleep_for(frame_budget - elapsed);
            }
            frame_start = std::chrono::steady_clock::now();
        }
    }

    // 兜底：正常关窗路径（非信号退出）走到这里时还没关过。
    // 两者都是幂等的（shutdown 内部有 exchange 保证只执行一次），
    // 但**只在平台仍然有效时才有意义** —— 信号退出的路径已经在
    // break 之前做过了，这里再调是空操作。
    // **显式清空 Activity 栈（覆盖「主动 break 退出」这条路径）。**
    //
    // 生产环境的两条退出路径本来就会清理：
    //   · 用户关窗 → `mainLoop()` 返回 false → 内部调 `Application::exit()`
    //   · 收到 SIGTERM → 显式 shutdown 后 break（也走 exit）
    // `Application::exit()` 里会 `clear()` + 删删除池，析构正常执行
    //（实测 SIGTERM 退出后 history.dat 有正确记录）。
    //
    // 但**抓帧测试路径是 `break` 直接跳出**，绕过了 `exit()` ——
    // 于是 `MPVPlayerView::~MPVPlayerView()` 里「补存播放进度」不执行，
    // 测试观察不到真实行为。这里补一次清理，让测试路径与生产一致。
    brls::Application::shutdownActivities();

    muvik::WebPortal::getInstance().stop();
    muvik::AudioPlayer::getInstance().shutdown();

    muvik::closeCrashLogging();
    return EXIT_SUCCESS;
}
