#include <atomic>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <thread>
#include "utils/i18n.hpp"
#include "activity/plugin_manager_activity.hpp"
#include "view/status_strip_view.hpp"
#include "view/tool_button.hpp"
#include "view/virtual_keyboard.hpp"
#include "view/media_cell.hpp"
#include "ui/design.hpp"
#include "ui/icons.hpp"
#include "utils/app_paths.hpp"
#include "plugin/plugin_installer.hpp"
#include "plugin/plugin_config_store.hpp"
#include "plugin/js_plugin.hpp"
#include "activity/plugin_browser_activity.hpp"
#include <borealis/views/scrolling_frame.hpp>
#include <borealis/views/label.hpp>
#include <borealis/views/dialog.hpp>
#include <filesystem>

namespace fs = std::filesystem;

namespace muvik {

namespace {

// 统一的行构造：图标 + 标题 + 副标题 + 可选动作。
// 页面里所有条目都走这里，避免每处再写一遍 setText / setDetailText 的旧模式。
MediaCell* makeRow(ui::Icon icon, std::string title, std::string subtitle,
                   std::function<void()> on_click = nullptr, bool chevron = false) {
    auto* cell = new MediaCell(icon, std::move(title), std::move(subtitle));
    cell->setHorizontalInset(0.0f);
    cell->setHeight(66.0f);   // 让 7 行 + 分组标题在 1080p 首屏完整露出，不压 footer
    if (chevron) cell->setChevron(true);
    if (on_click) {
        cell->registerClickAction([cb = std::move(on_click)](brls::View*) {
            cb();
            return true;
        });
    }
    return cell;
}

// 插件页路径：先缩 ~，若仍超过 maxlen 则保留起始两级与末两级，
// 避免过早把有辨识度的末级目录截掉（Steam 工坊路径较长）。
std::string pluginPathDisplay(const std::string& path, size_t maxlen = 86) {
    std::string p = path;
    if (const char* home = std::getenv("HOME")) {
        const size_t hl = std::string(home).size();
        if (hl > 0 && p.rfind(home, 0) == 0) p = "~" + p.substr(hl);
    }
    if (p.size() <= maxlen) return p;
    std::vector<std::string> segs;
    std::string cur;
    for (char c : p) {
        if (c == '/' || c == '\\') {
            if (!cur.empty()) { segs.push_back(cur); cur.clear(); }
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) segs.push_back(cur);
    if (segs.size() <= 4) return p;
    return segs[0] + "/" + segs[1] + "…/" + segs[segs.size() - 2] + "/" + segs.back();
}

} // namespace

brls::View* PluginManagerActivity::createContentView() {
    list_ = new brls::Box();
    list_->setAxis(brls::Axis::COLUMN);
    list_->setPaddingRight(18.0f);
    list_->setPaddingBottom(96.0f);

    scroller_ = new brls::ScrollingFrame();
    scroller_->setGrow(1.0f);
    scroller_->setMarginRight(30.0f);
    scroller_->setMarginLeft(48.0f);
    scroller_->setMarginBottom(8.0f);   // 视口底边距页脚 8dp
    styleScrollingFrame(scroller_, true);
    scroller_->setContentView(list_);

    // 与剧集详情页同款的返回面包屑：‹ 设置 / 插件管理（同时放状态条）。
    auto* root = new brls::Box();
    root->setAxis(brls::Axis::COLUMN);
    root->setGrow(1.0f);
    root->setPadding(26.0f, 0.0f, 8.0f, 0.0f);

    auto* crumb = new brls::Box();
    crumb->setAxis(brls::Axis::ROW);
    crumb->setAlignItems(brls::AlignItems::CENTER);
    crumb->setHeight(40.0f);
    crumb->setMarginLeft(48.0f);
    crumb->setMarginRight(48.0f);
    crumb->setMarginBottom(8.0f);
    auto* back = new ToolButton(i18n::tr("tabs.settings", "设置"), ui::Icon::Back, 13.0f);
    back->setCompact(true);
    back->registerClickAction([](brls::View*) {
        brls::Application::popActivity();
        return true;
    });
    crumb->addView(back);
    auto* trail = new brls::Label();
    trail->setText("  /  " + i18n::tr("plugins.title", "插件管理"));
    trail->setFontSize(ui::font::caption());
    trail->setTextColor(ui::rgba(ui::palette().textDim, 0.9f));
    trail->setGrow(1.0f);
    crumb->addView(trail);
    auto* status = new view::StatusStripView();
    status->setWidth(160.0f);
    status->setHeight(40.0f);
    status->setGrow(0.0f);
    crumb->addView(status);
    root->addView(crumb);
    root->addView(scroller_);

    frame_ = new brls::AppletFrame(root);
    // 保留 attachStatusStrip 调用（隐藏 header 后仍满足 6 页状态条挂载约定），
    // 页面上方由 crumb 行内的 StatusStripView 实际绘制。
    view::attachStatusStrip(frame_);
    frame_->setTitle("");
    frame_->setIcon("");
    frame_->setHeaderVisibility(brls::Visibility::GONE);
    return frame_;
}

PluginManagerActivity::~PluginManagerActivity() {
    for (auto& f : alive_flags_) {
        if (f) f->store(false);
    }
    alive_flags_.clear();
}

void PluginManagerActivity::onContentAvailable() {
    Activity::onContentAvailable();

    // 自检：自动弹出插件目录对话框，验证它能正常渲染
    if (std::getenv("MUVIK_OPEN_DIALOG")) {
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        const CancellationToken cancel = tasks_.token();
        std::thread([this, alive, cancel]() {
            if (cancel.waitFor(80)) return;
            brls::sync([this, alive, cancel]() {
                if (cancel.cancelled() || !alive->load()) return;
                this->revealPluginFolder();
            });
        }).detach();
    }

    this->registerAction(i18n::tr("common.back", i18n::tr("common.back", "返回")), brls::ControllerButton::BUTTON_B, [](brls::View*) {
        brls::Application::popActivity();
        return true;
    });
    this->registerAction(i18n::tr("common.rescan", i18n::tr("common.rescan", "重新扫描")), brls::ControllerButton::BUTTON_Y, [this](brls::View*) {
        PluginManager::getInstance().unloadAll();
        size_t n = PluginManager::getInstance().loadAll();
        brls::Application::notify(i18n::tr("plugins.rescan_done", "重新扫描完成，已加载 ") + std::to_string(n) + i18n::tr("plugins.count_suffix", " 个插件"));
        render();
        return true;
    });

    render();
}

void PluginManagerActivity::render() {
    if (!list_) return;
    list_->clearViews();

    // ---- 插件目录 ----
    list_->addView(new SectionHeader(i18n::tr("plugins.dirs_section", "插件目录与来源")));

    // 路径显示用 `~` 缩写。
    //
    // 原来直接打绝对路径：桌面上是 /home/deck/.config/yiufplayer/plugins
    // 这种还算可读，但临时环境 / 沙箱里会出现 /var/folders/... 之类的
    // 一长串，在卡片里被截断成乱码，用户也看不出这是自己的配置目录。
    list_->addView(makeRow(ui::Icon::Folder, i18n::tr("plugins.local_dir", "本地插件目录"),
                           AppPaths::shortenForDisplay(AppPaths::pluginsDir()),
                           [this]() { revealPluginFolder(); }, true));

    auto ws_paths = PluginManager::getInstance().getWorkshopSearchPaths();
    // **路径缩写显示**（同「本地插件目录」那一行）。
    // 工坊目录在 Steam 下是长路径，桌面/临时环境里会出现
    // `/Users/<user>/Library/Application Support/Steam/...`，直接显示
    // 既占宽又暴露用户名（第 194 轮核对）。
    std::string ws_desc = ws_paths.empty()
        ? (i18n::tr("plugins.workshop_missing", "未检测到创意工坊目录（Steam AppID: ") + PluginManager::getInstance().getSteamAppId() + "）")
        : (i18n::tr("plugins.workshop_found", "已检测到创意工坊：") + pluginPathDisplay(ws_paths[0]));
    list_->addView(makeRow(ui::Icon::Plugin, i18n::tr("plugins.workshop", "Steam 创意工坊"), ws_desc,
                           []() {
        brls::Application::notify(i18n::tr("plugins.workshop_desc", "Steam 创意工坊：订阅 MOD 后启动自动加载"));
    }, true));

    auto dlc_paths = PluginManager::getInstance().getDlcSearchPaths();
    std::string dlc_desc = dlc_paths.empty()
        ? i18n::tr("plugins.dlc_desc", "检测同级 dlc/ 与 Steam DLC 目录")
        : (i18n::tr("plugins.dlc_found", "已检测到 DLC 目录：") +
           pluginPathDisplay(dlc_paths[0]));
    list_->addView(makeRow(ui::Icon::Drive, i18n::tr("plugins.dlc", "Steam DLC 扩展"), dlc_desc,
                           []() {
        brls::Application::notify(i18n::tr("plugins.dlc_detail", "Steam DLC：放入 dlc/ 或 Steam DLC 目录后自动识别"));
    }, true));

    list_->addView(makeRow(ui::Icon::Plus, i18n::tr("plugins.install_zip", "从 ZIP 包安装插件"),
                           i18n::tr("plugins.install_zip_desc", "输入 .zip 路径，自动解压并校验"), [this]() {
        muvik::view::openForText(
            [this](std::string path) {
                if (path.empty()) return;
                PluginInstaller::Result r = PluginInstaller::installFromZip(path);
                if (r.ok) {
                    brls::Logger::info("安装成功: {}", r.message);
                    PluginManager::getInstance().unloadAll();
                    size_t n = PluginManager::getInstance().loadAll();
                    brls::Logger::info("热重载后加载 {} 个插件", n);
                    brls::Application::notify(r.message);
                    render();
                } else {
                    brls::Dialog* d = new brls::Dialog(i18n::tr("plugins.install_failed", "安装失败\n\n") + r.message);
                    d->addButton(i18n::tr("common.understood", "知道了"), []() {});
                    d->open();
                }
            },
            i18n::tr("plugins.zip_path_header", "输入插件包 (.zip) 路径"), i18n::tr("plugins.zip_path_hint", "例如 ~/Downloads/myplugin.zip"), 512);
    }));

    list_->addView(makeRow(ui::Icon::Search, i18n::tr("plugins.rescan_title", "重新扫描插件"),
                           i18n::tr("plugins.rescan_desc", "热重载：扫描本地、创意工坊与 DLC 插件"), [this]() {
        PluginManager::getInstance().unloadAll();
        size_t n = PluginManager::getInstance().loadAll();
        brls::Application::notify(i18n::tr("plugins.loaded", "已加载 ") + std::to_string(n) + i18n::tr("plugins.count_suffix", " 个插件"));
        render();
    }));

    // ---- 已加载插件 ----
    auto plugins = PluginManager::getInstance().getPlugins();
    list_->addView(new SectionHeader(i18n::tr("plugins.loaded_section", "已加载插件 · ") +
                                     std::to_string(plugins.size())));

    if (plugins.empty()) {
        list_->addView(new EmptyState(
            ui::Icon::Plugin, i18n::tr("plugins.empty", "尚未加载任何插件"),
            i18n::tr("plugins.sources_intro", "支持三类插件来源：本地安装、Steam 创意工坊订阅与 DLC 扩展\n") +
            i18n::tr("plugins.cap_desc", "提供视频源（WebDAV / Emby / Jellyfin）与刮削器能力")));
    }

    for (const auto& p : plugins) {
        std::string caps;
        if (p.has_video_source) caps += i18n::tr("plugins.kind_source", "视频源");
        if (p.has_scraper) {
            if (!caps.empty()) caps += " + ";
            caps += i18n::tr("plugins.kind_scraper", "刮削器");
        }
        if (caps.empty()) caps = i18n::tr("plugins.no_ext", "无可用扩展点");
        caps += "  ·  v" + p.version;
        if (!p.author.empty()) caps += "  ·  " + p.author;
        std::string source_label = i18n::tr("plugins.source_local", "本地");
        if (p.source_type == PluginSourceType::Workshop)
            source_label = i18n::tr("plugins.source_workshop", "创意工坊");
        else if (p.source_type == PluginSourceType::DLC)
            source_label = i18n::tr("plugins.source_dlc", "DLC");
        caps = source_label + " · " + caps;

        std::string title = p.name;
        std::string name = p.name;
        std::string path = p.path;
        const bool is_source = p.has_video_source;
        std::string stem = fs::path(p.path).stem().string();

        auto* plugin_cell = makeRow(ui::Icon::Plugin, title, caps,
                               [this, p, name, path, is_source, stem]() {
            brls::Box* box = new brls::Box();
            box->setAxis(brls::Axis::COLUMN);
            box->setWidth(560);
            box->setPaddingBottom(12.0f);

            // 先建对话框再建行：行的回调需要拿到 d 才能正确关闭本面板
            brls::Dialog* d = new brls::Dialog(box);
            box->addView(new SectionHeader(name));

            // 如果该插件提供视频源，增加直接进入 / 浏览入口
            if (is_source) {
                box->addView(makeRow(ui::Icon::Folder, i18n::tr("plugins.browse_source", "浏览视频源"), i18n::tr("plugins.browse_source_desc", "进入插件目录浏览与播放频道"),
                                     [path, name, d]() {
                    d->close();
                    brls::Application::pushActivity(new PluginBrowserActivity(path, name));
                }, true));
            }

            std::string src_text = i18n::tr("plugins.local_dir", "本地插件目录");
            if (p.source_type == PluginSourceType::Workshop) {
                src_text = i18n::tr("plugins.workshop_item", "Steam 创意工坊 (Item #") + p.workshop_item_id + ")";
            } else if (p.source_type == PluginSourceType::DLC) {
                src_text = i18n::tr("plugins.dlc_content", "Steam DLC 扩展内容");
            }
            box->addView(makeRow(ui::Icon::Info, i18n::tr("plugins.source_section", "插件来源"), src_text, nullptr, false));

            if (p.is_js_plugin) {
                // 现代 JS 插件配置：动态从 manifest 的 settings 呈现
                auto js_plug = PluginManager::getInstance().getJSPlugin(p.id);
                if (!js_plug) js_plug = PluginManager::getInstance().getJSPlugin(p.path);
                if (js_plug && !js_plug->getSettings().empty()) {
                    box->addView(new SectionHeader(i18n::tr("plugins.config_section", "插件参数配置")));
                    for (const auto& field : js_plug->getSettings()) {
                        std::string cur_val = PluginConfigStore::getInstance().get(p.id, field.key);
                        if (cur_val.empty() && !field.default_value.empty()) {
                            cur_val = field.default_value;
                        }
                        std::string display_val = cur_val.empty() ? i18n::tr("plugins.not_set", "未设置（点击填写）") : cur_val;
                        if (field.type == "password" && !cur_val.empty()) {
                            display_val = "••••••••";
                        }
                        std::string f_key = field.key;
                        std::string f_label = field.label;
                        std::string pid = p.id;
                        box->addView(makeRow(field.type == "password" ? ui::Icon::Lock : ui::Icon::Sliders,
                                             field.label, display_val,
                                             [this, pid, f_key, f_label, d]() {
                            d->close();
                            muvik::view::openForText(
                                [this, pid, f_key, f_label](std::string v) {
                                    PluginConfigStore::getInstance().set(pid, f_key, v);
                                    PluginConfigStore::getInstance().save();
                                    PluginManager::getInstance().unloadAll();
                                    PluginManager::getInstance().loadAll();
                                    brls::Application::notify(f_label + (v.empty() ? i18n::tr("plugins.cleared", " 已清空") : i18n::tr("plugins.saved", " 已保存")));
                                    render();
                                },
                                f_label, i18n::tr("plugins.enter_value", "输入配置值"), 512);
                        }, true));
                    }
                    box->addView(makeRow(ui::Icon::Close, i18n::tr("plugins.reset_title", "重置该插件的配置"),
                                         i18n::tr("plugins.reset_desc", "恢复默认配置"), [this, p, d]() {
                        d->close();
                        PluginConfigStore::getInstance().clear(p.id);
                        PluginConfigStore::getInstance().save();
                        PluginManager::getInstance().unloadAll();
                        PluginManager::getInstance().loadAll();
                        brls::Application::notify(i18n::tr("plugins.reset_done", "配置已重置"));
                        render();
                    }));
                } else if (!is_source) {
                    brls::Label* info = new brls::Label();
                    info->setText(i18n::tr("plugins.no_config_needed", "该插件无需额外配置。"));
                    info->setFontSize(ui::font::detail());
                    info->setMarginLeft(24.0f);
                    info->setMarginTop(8.0f);
                    info->setMarginBottom(8.0f);
                    box->addView(info);
                }
            } else if (is_source) {
                // 服务器地址
                std::string cur_url = PluginConfigStore::getInstance().get(stem, "url");
                box->addView(makeRow(ui::Icon::Drive, i18n::tr("plugins.server_addr", "服务器地址"),
                                     cur_url.empty() ? i18n::tr("plugins.not_set", "未设置（点击填写）") : cur_url,
                                     [this, stem, d]() {
                    d->close();
                    muvik::view::openForText(
                        [this, stem](std::string v) {
                            PluginConfigStore::getInstance().set(stem, "url", v);
                            PluginConfigStore::getInstance().save();
                            PluginManager::getInstance().unloadAll();
                            PluginManager::getInstance().loadAll();
                            brls::Application::notify(v.empty() ? i18n::tr("plugins.server_cleared", "已清除服务器地址")
                                                                : i18n::tr("plugins.server_saved", "服务器地址已保存"));
                            render();
                        },
                        i18n::tr("plugins.server_addr", "服务器地址"), i18n::tr("plugins.server_hint", "例如 http://192.168.1.10:5244/dav"), 512);
                }, true));

                // 用户名
                std::string cur_user = PluginConfigStore::getInstance().get(stem, "user");
                box->addView(makeRow(ui::Icon::Info, i18n::tr("plugins.username", "用户名"),
                                     cur_user.empty() ? i18n::tr("plugins.optional", "未设置（可选）") : cur_user,
                                     [this, stem, d]() {
                    d->close();
                    muvik::view::openForText(
                        [this, stem](std::string v) {
                            PluginConfigStore::getInstance().set(stem, "user", v);
                            PluginConfigStore::getInstance().save();
                            PluginManager::getInstance().unloadAll();
                            PluginManager::getInstance().loadAll();
                            brls::Application::notify(v.empty() ? i18n::tr("plugins.username_cleared", "已清除用户名") : i18n::tr("plugins.username_saved", "用户名已保存"));
                            render();
                        },
                        i18n::tr("plugins.username", "用户名"), i18n::tr("plugins.no_auth_hint", "留空表示无鉴权"), 128);
                }, true));

                // 密码
                std::string cur_pass = PluginConfigStore::getInstance().get(stem, "pass");
                box->addView(makeRow(ui::Icon::Lock, i18n::tr("plugins.password", "密码"),
                                     cur_pass.empty() ? i18n::tr("plugins.optional", "未设置（可选）") : i18n::tr("plugins.is_set", "已设置"),
                                     [this, stem, d]() {
                    d->close();
                    muvik::view::openForText(
                        [this, stem](std::string v) {
                            PluginConfigStore::getInstance().set(stem, "pass", v);
                            PluginConfigStore::getInstance().save();
                            PluginManager::getInstance().unloadAll();
                            PluginManager::getInstance().loadAll();
                            brls::Application::notify(v.empty() ? i18n::tr("plugins.password_cleared", "已清除密码") : i18n::tr("plugins.password_saved", "密码已保存"));
                            render();
                        },
                        i18n::tr("plugins.password", "密码"), i18n::tr("plugins.no_auth_hint", "留空表示无鉴权"), 128);
                }, true));

                // 清除全部配置
                box->addView(makeRow(ui::Icon::Close, i18n::tr("plugins.clear_title", "清除该插件的配置"),
                                     i18n::tr("plugins.clear_desc", "服务器地址 / 用户名 / 密码全部删除"), [this, stem, d]() {
                    d->close();
                    PluginConfigStore::getInstance().clear(stem);
                    PluginConfigStore::getInstance().save();
                    PluginManager::getInstance().unloadAll();
                    PluginManager::getInstance().loadAll();
                    brls::Application::notify(i18n::tr("plugins.clear_done", "配置已清除"));
                    render();
                }));
            } else {
                brls::Label* info = new brls::Label();
                info->setText(i18n::tr("plugins.no_config_items", "该插件没有可配置项。"));
                info->setFontSize(ui::font::detail());
                info->setMarginLeft(24.0f);
                info->setMarginTop(8.0f);
                info->setMarginBottom(8.0f);
                box->addView(info);
            }

            d->addButton(i18n::tr("common.close", "关闭"), []() {});
            d->open();
        }, true);
        if (p.is_example) {
            plugin_cell->setBadge(i18n::tr("plugins.tag_example", "示例"));
            plugin_cell->setBadgeTag(true);
        }
        list_->addView(plugin_cell);
    }

    // ---- 已安装目录（含解压后未被加载的） ----
    auto dirs = PluginInstaller::listInstalledDirs();
    if (!dirs.empty()) {
        list_->addView(new SectionHeader(i18n::tr("plugins.installed", "已安装插件包")));
        for (const auto& dir : dirs) {
            std::string d = dir;
            list_->addView(makeRow(
                ui::Icon::Plugin, fs::path(dir).filename().string(), i18n::tr("plugins.click_uninstall", "点击可卸载"),
                [this, d]() {
                    brls::Dialog* dlg = new brls::Dialog(
                        i18n::tr("plugins.uninstall_title", "卸载插件包：") + fs::path(d).filename().string() + " ?");
                    dlg->addButton(i18n::tr("common.cancel", "取消"), []() {});
                    dlg->addButton(i18n::tr("plugins.uninstall", "卸载"), [this, d]() {
                        if (PluginInstaller::uninstall(d)) {
                            PluginManager::getInstance().unloadAll();
                            PluginManager::getInstance().loadAll();
                            brls::Application::notify(i18n::tr("plugins.uninstalled", "已卸载"));
                            render();
                        } else {
                            brls::Application::notify(i18n::tr("plugins.uninstall_failed", "卸载失败"));
                        }
                    });
                    dlg->open();
                }, true));
        }
    }

    // ---- 兼容性说明 ----
    list_->addView(new SectionHeader(i18n::tr("plugins.compat_section", "兼容性说明")));

    brls::Label* note = new brls::Label();
    note->setText(i18n::tr("plugins.compat_abi", "插件必须导出统一入口符号 muvik_plugin_entry_v1，\n") +
                  i18n::tr("plugins.compat_abi2", "且声明的 ABI 版本需与主程序一致，否则会被安全跳过。\n") +
                  i18n::tr("plugins.compat_why", "这是为了防止跨编译器/标准库版本导致的内存布局错位崩溃。"));
    note->setFontSize(ui::font::detail());
    note->setTextColor(nvgRGBA(140, 146, 156, 255));
    note->setMarginLeft(24.0f);
    note->setMarginTop(4.0f);
    list_->addView(note);
}

void PluginManagerActivity::revealPluginFolder() {
    std::string dir = AppPaths::pluginsDir();
    std::error_code ec;
    if (!fs::exists(dir, ec)) {
        AppPaths::ensureDir(dir);
    }
    // 掌机环境没有文件管理器，这里只提示路径，由用户通过其他方式访问
    brls::Dialog* d = new brls::Dialog(
        i18n::tr("plugins.dir_prefix", "插件目录：\n") + dir +
        i18n::tr("plugins.dir_manage", "\n\n在桌面模式下可通过该路径管理插件文件。\n") +
        i18n::tr("plugins.dir_rescan", "放入或删除文件后，按 Y 键重新扫描即可热重载。"));
    d->addButton(i18n::tr("common.understood", "知道了"), []() {});
    d->open();
}

} // namespace muvik
