#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "utils/i18n.hpp"
#include "activity/plugin_browser_activity.hpp"
#include "view/status_strip_view.hpp"
#include "view/virtual_keyboard.hpp"
#include "activity/player_activity.hpp"
#include "activity/series_activity.hpp"
#include "plugin/plugin_manager.hpp"
#include "plugin/js_plugin.hpp"
#include <borealis/views/scrolling_frame.hpp>
#include "view/media_cell.hpp"
#include "ui/icons.hpp"
#include <borealis/views/dialog.hpp>
#include <atomic>
#include <memory>
#include <thread>
#include <cstdlib>

namespace muvik {

PluginBrowserActivity::PluginBrowserActivity(std::string plugin_path,
                                             std::string plugin_name)
    : plugin_path_(std::move(plugin_path)),
      plugin_name_(std::move(plugin_name)) {}

PluginBrowserActivity::~PluginBrowserActivity() {
    for (auto& f : alive_flags_) {
        if (f) f->store(false);
    }
    alive_flags_.clear();
}

brls::View* PluginBrowserActivity::createContentView() {
    list_ = new brls::Box();
    list_->setAxis(brls::Axis::COLUMN);

    scroller_ = new brls::ScrollingFrame();
    scroller_->setGrow(1.0f);
    scroller_->setMarginRight(48.0f);
    scroller_->setMarginLeft(48.0f);
    styleScrollingFrame(scroller_);
    scroller_->setContentView(list_);

    frame_ = new brls::AppletFrame(scroller_);
    // 顶栏补上时间 / 电量：掌机上这些信息不该因为进了二级页就消失。
    view::attachStatusStrip(frame_);
    frame_->setTitle(plugin_name_);
    return frame_;
}

void PluginBrowserActivity::onContentAvailable() {
    Activity::onContentAvailable();

    // 深链/测试：从指定路径开始浏览
    if (!initial_path_.empty()) {
        current_path_ = initial_path_;
        initial_path_.clear();
    }

    this->registerAction(i18n::tr("common.back", i18n::tr("common.back", "返回")), brls::ControllerButton::BUTTON_B, [this](brls::View*) {
        if (is_searching_) {
            clearSearch();
            return true;
        }
        if (!history_.empty()) {
            navigateUp();
            return true;
        }
        brls::Application::popActivity();
        return true;
    });

    // 搜索（网盘文件或番剧内容）
    this->registerAction(i18n::tr("common.search", "搜索"), brls::ControllerButton::BUTTON_X, [this](brls::View*) {
        promptSearch();
        return true;
    });

    // 刷新当前目录
    this->registerAction(i18n::tr("common.refresh", i18n::tr("common.refresh", "刷新")), brls::ControllerButton::BUTTON_Y, [this](brls::View*) {
        if (is_searching_) {
            performSearch(search_query_);
        } else {
            render();
        }
        return true;
    });

    render();

    // 深链/测试：打开后立即搜索一次。
    //
    // 必须在 render() 之后 —— `performSearch()` 开头有
    // `if (!list_ || !frame_) return;`，而 list_ 是 render() 里建的。
    if (!initial_search_.empty()) {
        const std::string q = initial_search_;
        initial_search_.clear();
        search_query_ = q;
        is_searching_ = true;
        performSearch(q);
    }
}

std::string PluginBrowserActivity::currentTitle() const {
    if (is_searching_) {
        return plugin_name_ + i18n::tr("plugb.search_suffix", " / 搜索: ") + search_query_;
    }
    std::string base = plugin_name_;
    if (current_path_.empty() || current_path_ == "/") return base;
    // 取路径最后一段
    std::string p = current_path_;
    while (p.size() > 1 && p.back() == '/') p.pop_back();
    size_t slash = p.find_last_of('/');
    std::string seg = (slash == std::string::npos) ? p : p.substr(slash + 1);
    return seg.empty() ? base : base + " / " + seg;
}

void PluginBrowserActivity::navigateTo(const std::string& path) {
    if (!current_path_.empty()) history_.push_back(current_path_);
    current_path_ = path;
    render();
}

void PluginBrowserActivity::navigateUp() {
    // 若当前在子目录，返回上一级
    if (current_path_.empty() || current_path_ == "/") {
        brls::Application::popActivity();
        return;
    }
    // 优先用历史记录（保持用户实际浏览路径）
    if (!history_.empty()) {
        current_path_ = history_.back();
        history_.pop_back();
        render();
        return;
    }
    // 无历史时按路径截断
    std::string p = current_path_;
    while (p.size() > 1 && p.back() == '/') p.pop_back();
    size_t slash = p.find_last_of('/');
    if (slash == std::string::npos || slash == 0) {
        current_path_ = initial_path_.empty() ? "/" : initial_path_;
    } else {
        current_path_ = p.substr(0, slash);
    }
    render();
}

void PluginBrowserActivity::render() {
    if (!list_ || !frame_) return;

    frame_->setTitle(currentTitle());
    list_->clearViews();
    loading_ = true;

    // 加载提示
    list_->addView(new EmptyState(ui::Icon::Plugin, i18n::tr("plugb.loading", "正在从插件读取目录…"),
                                  i18n::tr("plugb.loading_desc", "网络较慢时可能需要几秒")));

    // 网络请求放到后台，避免阻塞 UI
    auto alive = std::make_shared<std::atomic<bool>>(true);
    alive_flags_.push_back(alive);
    const CancellationToken cancel = tasks_.token();

    std::string path = current_path_;
    std::string plugin = plugin_path_;

    std::thread([this, alive, cancel, path, plugin]() {
        if (cancel.cancelled()) return;
        std::vector<MediaItem> items;
        bool ok = PluginManager::getInstance().listVideoSourceItems(plugin, path, items);
        if (cancel.cancelled()) return;

        brls::sync([this, alive, cancel, ok, items, path, plugin]() {
            if (cancel.cancelled()) return;
            if (!alive->load()) return;   // 活动已销毁
            if (!list_ || !frame_) return;

            // 可观测：从哪个路径读到了多少条目。
            //
            // `MUVIK_BROWSE_PATH` 深链（直接打开某子目录）与
            // `MUVIK_PLUGINS_DIR` / `MUVIK_PLUGIN_ID` 的选择结果此前都
            // 没有自动化检查（第 245 轮）：路径没生效、插件选错，画面
            // 只是「看起来有列表」，从外部断言不了。
            {
                size_t n_dir = 0, n_file = 0;
                for (const auto& it : items) {
                    if (it.is_directory()) ++n_dir;
                    else ++n_file;
                }
                brls::Logger::info("[PLUGIN_BROWSE] path={} ok={} dirs={} files={}",
                                   path, ok ? "是" : "否", n_dir, n_file);
            }

            loading_ = false;
            list_->clearViews();

            if (!ok) {
                list_->addView(new EmptyState(
                    ui::Icon::Error, i18n::tr("plugb.cannot_read", "无法读取该目录"),
                    i18n::tr("plugb.first_use", "首次使用请先在「插件管理」里配置服务器地址\n也可以按 Y 重试")));
                return;
            }

            // 返回上一级
            if (!path.empty() && path != "/") {
                auto* up = new MediaCell(ui::Icon::Back, "..");
                up->setChevron(true);
                up->registerClickAction([this](brls::View*) {
                    navigateUp();
                    return true;
                });
                list_->addView(up);
            }

            // 搜索条目（支持快速输入检索）
            auto* search_bar = new MediaCell(ui::Icon::Search, i18n::tr("plugb.search_placeholder", "搜索此源的内容…"), i18n::tr("plugb.search_hint", "按 X 键或点击输入关键词检索"));
            search_bar->setChevron(true);
            search_bar->registerClickAction([this](brls::View*) {
                promptSearch();
                return true;
            });
            list_->addView(search_bar);

            // 分目录与可播放条目
            std::vector<MediaItem> dirs, playable;
            for (const auto& it : items) {
                // 注意：插件可能返回 Unknown 类型，需显式判断
                if (it.is_directory()) dirs.push_back(it);
                else if (it.is_video() || it.is_audio()) playable.push_back(it);
            }

            if (dirs.empty() && playable.empty()) {
                list_->addView(new EmptyState(ui::Icon::Folder, i18n::tr("plugb.empty_dir", "这个目录是空的"),
                                              i18n::tr("plugb.no_media", "没有找到可播放的媒体")));
                return;
            }

            if (!dirs.empty()) {
                list_->addView(new SectionHeader(
                    i18n::tr("common.folder_dot", "文件夹 · ") + std::to_string(dirs.size())));
                for (const auto& d : dirs) {
                    auto* cell = new MediaCell(ui::Icon::Folder, d.name, i18n::tr("common.folder", "文件夹"));
                    cell->setChevron(true);
                    std::string target = d.path;
                    std::string current_plugin = plugin;
                    std::string d_name = d.name;
                    cell->registerClickAction([this, target, current_plugin, d_name](brls::View*) {
                        // 检查是否为流媒体剧集详情 (Kazumi 模型)
                        MediaDetail detail;
                        if (PluginManager::getInstance().loadDetail(current_plugin, target, detail) && !detail.episodes.empty()) {
                            SeriesGroup sg;
                            sg.id = detail.id.empty() ? target : detail.id;
                            sg.title = detail.title.empty() ? d_name : detail.title;
                            sg.overview = detail.overview;
                            sg.poster_url = detail.poster_url;
                            sg.backdrop_url = detail.backdrop_url;
                            sg.release_date = detail.release_date;
                            sg.folder_path = current_plugin; // 借用记录插件路径以解析分集
                            for (const auto& ep : detail.episodes) {
                                MediaItem mi;
                                mi.name = ep.title;
                                mi.path = ep.id;
                                mi.type = MediaType::Video;
                                sg.episodes.push_back(mi);
                            }
                            brls::Application::pushActivity(new SeriesActivity(sg));
                            return true;
                        }
                        navigateTo(target);
                        return true;
                    });
                    list_->addView(cell);
                }
            }

            if (!playable.empty()) {
                list_->addView(new SectionHeader(
                    i18n::tr("common.media_dot", "媒体 · ") + std::to_string(playable.size())));
                for (size_t i = 0; i < playable.size(); ++i) {
                    const bool is_video = playable[i].is_video();
                    auto* cell = new MediaCell(
                        is_video ? ui::Icon::Video : ui::Icon::Music,
                        playable[i].name,
                        is_video ? i18n::tr("common.video", "视频") : i18n::tr("common.audio", "音频"));
                    size_t idx = i;
                    std::vector<MediaItem> playlist = playable;
                    std::string current_plugin = plugin;
                    cell->registerClickAction([playlist, idx, current_plugin](brls::View*) {
                        const auto& target_item = playlist[idx];
                        // 1. 直链或本地文件直接播放
                        if (target_item.path.rfind("http://", 0) == 0 ||
                            target_item.path.rfind("https://", 0) == 0 ||
                            target_item.path.rfind("rtmp://", 0) == 0 ||
                            target_item.path.rfind("rtsp://", 0) == 0) {
                            brls::Application::pushActivity(new PlayerActivity(playlist, idx));
                            return true;
                        }

                        // 2. 动态预签名直链解析 (PikPak / 移动云盘等网盘)
                        brls::Application::notify(i18n::tr("plugb.resolving", "正在解析播放直链…"));
                        std::thread([playlist, idx, current_plugin, target_item]() {
                            StreamSource resolved_source;
                            bool ok = PluginManager::getInstance().resolvePlayUrl(current_plugin, target_item.path, resolved_source);
                            brls::sync([playlist, idx, ok, resolved_source]() {
                                std::vector<MediaItem> resolved_list = playlist;
                                if (ok && !resolved_source.url.empty()) {
                                    resolved_list[idx].path = resolved_source.url;
                                    auto* player_act = new PlayerActivity(resolved_list, idx);
                                    if (!resolved_source.headers.empty()) {
                                        player_act->setStreamHeaders(resolved_source.headers);
                                    }
                                    brls::Application::pushActivity(player_act);
                                } else {
                                    brls::Application::pushActivity(new PlayerActivity(playlist, idx));
                                }
                            });
                        }).detach();
                        return true;
                    });
                    list_->addView(cell);
                }

                if (std::getenv("MUVIK_AUTOPLAY_FIRST_VIDEO")) {
                    brls::Logger::info("测试钩子：自动触发首个视频播放: {}", playable[0].name);
                    const auto& target_item = playable[0];
                    std::string current_plugin = plugin;
                    std::vector<MediaItem> playlist = playable;
                    std::thread([playlist, current_plugin, target_item]() {
                        StreamSource resolved_source;
                        bool ok = PluginManager::getInstance().resolvePlayUrl(current_plugin, target_item.path, resolved_source);
                        brls::sync([playlist, ok, resolved_source]() {
                            std::vector<MediaItem> resolved_list = playlist;
                            if (ok && !resolved_source.url.empty()) {
                                resolved_list[0].path = resolved_source.url;
                                auto* player_act = new PlayerActivity(resolved_list, 0);
                                if (!resolved_source.headers.empty()) {
                                    player_act->setStreamHeaders(resolved_source.headers);
                                }
                                brls::Application::pushActivity(player_act);
                            } else {
                                brls::Application::pushActivity(new PlayerActivity(playlist, 0));
                            }
                        });
                    }).detach();
                }
            }
            list_->setPaddingBottom(28.0f);
        });
    }).detach();
}

void PluginBrowserActivity::promptSearch() {
    muvik::view::openForText(
        [this](std::string text) {
            while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.erase(0, 1);
            while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.pop_back();

            if (text.empty()) {
                clearSearch();
            } else {
                search_query_ = text;
                is_searching_ = true;
                performSearch(search_query_);
            }
        },
        i18n::tr("plugb.search_title", "搜索 - ") + plugin_name_,
        i18n::tr("plugb.search_prompt", "输入关键词进行搜索，留空清除"),
        64);
}

void PluginBrowserActivity::clearSearch() {
    is_searching_ = false;
    search_query_.clear();
    render();
}

void PluginBrowserActivity::performSearch(const std::string& query) {
    if (!list_ || !frame_) return;

    frame_->setTitle(plugin_name_ + i18n::tr("plugb.search_suffix", " / 搜索: ") + query);
    list_->clearViews();
    loading_ = true;

    auto* clear_cell = new MediaCell(ui::Icon::Back, i18n::tr("plugb.exit_search", "退出搜索结果 (") + query + ")", i18n::tr("plugb.search_back_hint", "点击或按 B 返回目录"));
    clear_cell->registerClickAction([this](brls::View*) {
        clearSearch();
        return true;
    });
    list_->addView(clear_cell);

    list_->addView(new EmptyState(ui::Icon::Search, i18n::tr("plugb.searching", "正在搜索") + " \"" + query + "\"…",
                                  i18n::tr("plugb.searching_desc", "正在查询匹配的内容")));

    auto alive = std::make_shared<std::atomic<bool>>(true);
    alive_flags_.push_back(alive);
    const CancellationToken cancel = tasks_.token();

    std::string plugin = plugin_path_;
    std::string current_p = current_path_;

    std::thread([this, alive, cancel, plugin, query, current_p]() {
        if (cancel.cancelled()) return;
        std::vector<MediaItem> results;
        bool ok = false;
        bool has_more = false;

        const bool plugin_side = PluginManager::getInstance().canSearch(plugin);
        if (plugin_side) {
            ok = PluginManager::getInstance().searchVideoSource(plugin, query, 1, results, has_more, current_p);
        } else {
            // 本地模糊过滤
            std::vector<MediaItem> all_items;
            if (PluginManager::getInstance().listVideoSourceItems(plugin, current_p, all_items)) {
                std::string lq = query;
                std::transform(lq.begin(), lq.end(), lq.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                for (const auto& it : all_items) {
                    std::string ln = it.name;
                    std::transform(ln.begin(), ln.end(), ln.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    if (ln.find(lq) != std::string::npos) {
                        results.push_back(it);
                    }
                }
                ok = true;
            }
        }

        // 可观测：搜索走了哪条路径、命中几条。
        // 搜索是插件浏览页的独立功能（有 `search` 能力走插件侧，
        // 否则本地模糊过滤），此前没有任何日志也没有检查（第 218 轮）。
        brls::Logger::info(
            "[PLUGIN_SEARCH] query={} path={} ok={} hits={}",
            query, plugin_side ? "plugin" : "local",
            ok ? "是" : "否", results.size());

        if (cancel.cancelled()) return;
        brls::sync([this, alive, cancel, ok, results, query]() {
            if (cancel.cancelled()) return;
            if (!alive->load()) return;
            if (!list_ || !frame_) return;
            loading_ = false;
            renderSearchResults(query, ok, results);
        });
    }).detach();
}

void PluginBrowserActivity::renderSearchResults(const std::string& query, bool ok, const std::vector<MediaItem>& results) {
    list_->clearViews();

    auto* clear_cell = new MediaCell(ui::Icon::Back, i18n::tr("plugb.exit_search", "退出搜索结果 (") + query + ")", i18n::tr("plugb.search_back_hint", "点击或按 B 返回目录"));
    clear_cell->registerClickAction([this](brls::View*) {
        clearSearch();
        return true;
    });
    list_->addView(clear_cell);

    if (!ok) {
        list_->addView(new EmptyState(ui::Icon::Error,
                                         i18n::tr("plugb.search_failed", "搜索失败"),
                                         i18n::tr("plugb.search_failed_desc", "请检查网络或配置，按 Y 重新搜索")));
        return;
    }

    if (results.empty()) {
        list_->addView(new EmptyState(ui::Icon::Search,
                                      i18n::tr("plugb.no_results", "未找到相关结果") +
                                          " \"" + query + "\"",
                                      i18n::tr("plugb.no_results_desc", "请尝试更换关键词，或点击上方退出搜索")));
        return;
    }

    std::vector<MediaItem> dirs, playable;
    for (const auto& it : results) {
        if (it.is_directory()) dirs.push_back(it);
        else if (it.is_video() || it.is_audio()) playable.push_back(it);
    }

    if (!dirs.empty()) {
        list_->addView(new SectionHeader(i18n::tr("common.folder_dot", "文件夹 · ") + std::to_string(dirs.size())));
        for (const auto& d : dirs) {
            auto* cell = new MediaCell(ui::Icon::Folder, d.name, i18n::tr("common.folder", "文件夹"));
            cell->setChevron(true);
            std::string target = d.path;
            std::string current_plugin = plugin_path_;
            std::string d_name = d.name;
            cell->registerClickAction([this, target, current_plugin, d_name](brls::View*) {
                // 检查是否为流媒体剧集详情 (Kazumi 模型)
                MediaDetail detail;
                if (PluginManager::getInstance().loadDetail(current_plugin, target, detail) && !detail.episodes.empty()) {
                    SeriesGroup sg;
                    sg.id = detail.id.empty() ? target : detail.id;
                    sg.title = detail.title.empty() ? d_name : detail.title;
                    sg.overview = detail.overview;
                    sg.poster_url = detail.poster_url;
                    sg.backdrop_url = detail.backdrop_url;
                    sg.release_date = detail.release_date;
                    sg.folder_path = current_plugin;
                    for (const auto& ep : detail.episodes) {
                        MediaItem mi;
                        mi.name = ep.title;
                        mi.path = ep.id;
                        mi.type = MediaType::Video;
                        sg.episodes.push_back(mi);
                    }
                    brls::Application::pushActivity(new SeriesActivity(sg));
                    return true;
                }
                clearSearch();
                navigateTo(target);
                return true;
            });
            list_->addView(cell);
        }
    }

    if (!playable.empty()) {
        list_->addView(new SectionHeader(i18n::tr("plugb.results_header", "搜索结果 · ") + std::to_string(playable.size())));
        for (size_t i = 0; i < playable.size(); ++i) {
            const bool is_video = playable[i].is_video();
            auto* cell = new MediaCell(
                is_video ? ui::Icon::Video : ui::Icon::Music,
                playable[i].name,
                is_video ? i18n::tr("common.video", "视频") : i18n::tr("common.audio", "音频"));
            size_t idx = i;
            std::vector<MediaItem> playlist = playable;
            std::string current_plugin = plugin_path_;
            cell->registerClickAction([playlist, idx, current_plugin](brls::View*) {
                const auto& target_item = playlist[idx];
                if (target_item.path.rfind("http://", 0) == 0 ||
                    target_item.path.rfind("https://", 0) == 0 ||
                    target_item.path.rfind("rtmp://", 0) == 0 ||
                    target_item.path.rfind("rtsp://", 0) == 0) {
                    brls::Application::pushActivity(new PlayerActivity(playlist, idx));
                    return true;
                }

                brls::Application::notify(i18n::tr("plugb.resolving", "正在解析播放直链…"));
                std::thread([playlist, idx, current_plugin, target_item]() {
                    StreamSource resolved_source;
                    bool ok = PluginManager::getInstance().resolvePlayUrl(current_plugin, target_item.path, resolved_source);
                    brls::sync([playlist, idx, ok, resolved_source]() {
                        std::vector<MediaItem> resolved_list = playlist;
                        if (ok && !resolved_source.url.empty()) {
                            resolved_list[idx].path = resolved_source.url;
                            auto* player_act = new PlayerActivity(resolved_list, idx);
                            if (!resolved_source.headers.empty()) {
                                player_act->setStreamHeaders(resolved_source.headers);
                            }
                            brls::Application::pushActivity(player_act);
                        } else {
                            brls::Application::pushActivity(new PlayerActivity(playlist, idx));
                        }
                    });
                }).detach();
                return true;
            });
            list_->addView(cell);
        }
    }
    list_->setPaddingBottom(28.0f);
}

} // namespace muvik
