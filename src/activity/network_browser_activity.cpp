#include <atomic>
#include <memory>
#include <string>
#include <vector>
#include "utils/i18n.hpp"
#include "utils/url_redact.hpp"
#include "activity/network_browser_activity.hpp"
#include "view/status_strip_view.hpp"
#include "view/virtual_keyboard.hpp"
#include "activity/player_activity.hpp"
#include "utils/webdav_client.hpp"
#include "model/network_source.hpp"
#include "view/media_cell.hpp"
#include "ui/design.hpp"
#include "ui/icons.hpp"

#include <thread>

namespace muvik {

NetworkBrowserActivity::NetworkBrowserActivity(NetworkSource source, std::string initial_path)
    : source_(std::move(source)), current_path_(std::move(initial_path)) {}

NetworkBrowserActivity::~NetworkBrowserActivity() {
    for (auto& f : alive_flags_) {
        if (f) f->store(false);
    }
}

brls::View* NetworkBrowserActivity::createContentView() {
    list_ = new brls::Box();
    list_->setAxis(brls::Axis::COLUMN);
    list_->setPadding(ui::space::xl, ui::space::xl,
                      ui::space::xl, ui::space::xl);
    list_->setGrow(1.0f);

    auto* scroll = new brls::ScrollingFrame();
    scroll->setGrow(1.0f);
    scroll->setMarginRight(48.0f);
    scroll->setMarginLeft(48.0f);
    styleScrollingFrame(scroll);
    scroll->setContentView(list_);

    frame_ = new brls::AppletFrame(scroll);
    // 顶栏补上时间 / 电量：掌机上这些信息不该因为进了二级页就消失。
    view::attachStatusStrip(frame_);
    frame_->setTitle(currentTitle());
    return frame_;
}

void NetworkBrowserActivity::onContentAvailable() {
    // 注册返回动作
    registerAction(i18n::tr("common.back", i18n::tr("common.back", "返回")), brls::ControllerButton::BUTTON_B, [this](brls::View*) {
        if (!path_stack_.empty()) {
            navigateUp();
        } else {
            brls::Application::popActivity();
        }
        return true;
    });

    // 注册刷新动作
    registerAction(i18n::tr("common.refresh", i18n::tr("common.refresh", "刷新")), brls::ControllerButton::BUTTON_Y, [this](brls::View*) {
        if (!loading_) render();
        return true;
    });

    render();
}

std::string NetworkBrowserActivity::currentTitle() const {
    std::string prefix = "[" + source_.typeString() + "] " + source_.name;
    if (current_path_.empty() || current_path_ == "/") {
        return prefix;
    }
    std::string decoded = WebDAVClient::urlDecode(current_path_);
    return prefix + " " + decoded;
}

void NetworkBrowserActivity::navigateTo(const std::string& path) {
    path_stack_.push_back(current_path_);
    current_path_ = path;
    render();
}

void NetworkBrowserActivity::showEditCredentialsDialog() {
    // 两步输入（用户名 → 密码）而不是一个表单：
    // 掌机没有键盘，多字段表单在 IME 里切换很别扭。
    // 先改用户名，再改密码，最后统一保存并重新连接。
    //
    // 密码不回显原值（IME 也没有密码模式），留空表示不改 ——
    // 这样「只改用户名」的场景不用重输密码。
    auto src = std::make_shared<NetworkSource>(source_);

    muvik::view::openForText(
        [this, src](std::string user) {
            if (!user.empty()) src->username = user;
            muvik::view::openForText(
                [this, src](std::string pass) {
                    if (!pass.empty()) src->password = pass;

                    NetworkSourceStore::getInstance().updateSource(*src);
                    NetworkSourceStore::getInstance().save();
                    source_ = *src;

                    brls::Application::notify(i18n::tr("net.account_updated", "账号已更新，正在重新连接…"));
                    // 回到根目录重试：失败可能发生在更深的路径，
                    // 用那个路径重连会再失败一次，反而让人以为没生效。
                    navigateTo("/");
                },
                i18n::tr("net.password_keep", "密码（留空表示不修改）"), "", 128);
        },
        i18n::tr("net.username", "用户名"), source_.username, 64);
}

void NetworkBrowserActivity::navigateUp() {
    if (!path_stack_.empty()) {
        current_path_ = path_stack_.back();
        path_stack_.pop_back();
    } else {
        current_path_.clear();
    }
    render();
}

void NetworkBrowserActivity::render() {
    if (!list_ || !frame_) return;

    frame_->setTitle(currentTitle());
    list_->clearViews();
    loading_ = true;

    // 加载提示
    list_->addView(new EmptyState(ui::Icon::Drive, i18n::tr("net.connecting", "正在连接 NAS 并读取目录…"),
                                  redactUrlCredentials(source_.url) +
                                  i18n::tr("net.can_rescan", "\n按 Y 键可随时重新刷新")));

    auto alive = std::make_shared<std::atomic<bool>>(true);
    alive_flags_.push_back(alive);
    const CancellationToken cancel = tasks_.token();

    NetworkSource src_copy = source_;
    std::string path_copy = current_path_;

    std::thread([this, alive, cancel, src_copy, path_copy]() {
        if (cancel.cancelled()) return;
        std::vector<MediaItem> items;
        std::string err_msg;
        bool ok = WebDAVClient::listDirectory(src_copy, path_copy, items, err_msg);
        if (cancel.cancelled()) return;

        brls::sync([this, alive, cancel, ok, items, err_msg, path_copy]() {
            if (cancel.cancelled()) return;
            if (!alive->load()) return;
            if (!list_ || !frame_) return;

            loading_ = false;
            list_->clearViews();

            if (!ok) {
                // 失败时不能只丢一句错误 —— 用户没有下一步可做，只能按 B 退出。
                // 交接文档 05-providers.md 要求：断网给「重试 / 返回来源」，
                // 凭据失效给「编辑账号」，空目录保留可操作的返回项。
                list_->addView(new EmptyState(
                    ui::Icon::Error, i18n::tr("net.cannot_access", "无法访问此目录"),
                    err_msg.empty() ? i18n::tr("net.check_network", "请检查 NAS 网络是否通畅或密码是否正确") : err_msg));

                const std::string here = path_copy;

                // 重试：重新拉这个目录
                auto* retry = new MediaCell(ui::Icon::Sliders, i18n::tr("common.retry", "重试"),
                                            i18n::tr("net.reconnect_current", "重新连接当前目录"));
                retry->setChevron(true);
                retry->registerClickAction([this, here](brls::View*) {
                    navigateTo(here);
                    return true;
                });
                list_->addView(retry);

                // 返回来源列表：退出本页，回到「网络存储」的来源选择
                auto* back_src = new MediaCell(ui::Icon::Back, i18n::tr("net.back_to_sources", "返回来源列表"),
                                               i18n::tr("net.back_to_sources_desc", "回到网络存储的选择界面"));
                back_src->setChevron(true);
                back_src->registerClickAction([](brls::View*) {
                    brls::Application::popActivity();
                    return true;
                });
                list_->addView(back_src);

                // 凭据类错误才给「编辑账号」—— 网络不通时改密码没有意义，
                // 摆出来只会让用户往错的方向排查。
                if (WebDAVClient::isCredentialError(err_msg)) {
                    auto* edit = new MediaCell(ui::Icon::Plugin, i18n::tr("net.edit_account", "编辑账号"),
                                               i18n::tr("net.edit_account_desc", "凭据可能已失效，重新输入用户名与密码"));
                    edit->setChevron(true);
                    edit->registerClickAction([this](brls::View*) {
                        showEditCredentialsDialog();
                        return true;
                    });
                    list_->addView(edit);
                }
                return;
            }

            // 返回上一级
            if (!path_stack_.empty() || (!path_copy.empty() && path_copy != "/")) {
                auto* up = new MediaCell(ui::Icon::Back, "..");
                up->setChevron(true);
                up->registerClickAction([this](brls::View*) {
                    navigateUp();
                    return true;
                });
                list_->addView(up);
            }

            // 分流文件夹与媒体条目
            std::vector<MediaItem> dirs;
            std::vector<MediaItem> playable;
            for (const auto& it : items) {
                if (it.is_directory()) dirs.push_back(it);
                else if (it.is_video() || it.is_audio()) playable.push_back(it);
            }

            if (dirs.empty() && playable.empty()) {
                list_->addView(new EmptyState(ui::Icon::Folder, i18n::tr("net.empty_dir", "该目录为空"),
                                              i18n::tr("net.empty_dir_desc", "未在此文件夹下找到视频或音频文件")));
                return;
            }

            // 文件夹部分
            if (!dirs.empty()) {
                list_->addView(new SectionHeader(i18n::tr("common.folder_dot", "文件夹 · ") + std::to_string(dirs.size())));
                for (const auto& d : dirs) {
                    auto* cell = new MediaCell(ui::Icon::Folder, d.name, i18n::tr("common.folder", "文件夹"));
                    cell->setChevron(true);
                    std::string target = d.path;
                    cell->registerClickAction([this, target](brls::View*) {
                        navigateTo(target);
                        return true;
                    });
                    list_->addView(cell);
                }
            }

            // 媒体文件部分
            if (!playable.empty()) {
                list_->addView(new SectionHeader(i18n::tr("common.media_dot", "媒体 · ") + std::to_string(playable.size())));

                // 为播放列表准备串流 URL
                std::vector<MediaItem> playlist = playable;
                for (auto& p_item : playlist) {
                    p_item.path = WebDAVClient::buildPlayUrl(source_, p_item.path);
                }

                for (size_t i = 0; i < playable.size(); ++i) {
                    const bool is_video = playable[i].is_video();
                    std::string subtitle = is_video ? i18n::tr("common.video", "视频") : i18n::tr("common.audio", "音频");
                    if (playable[i].size > 0) {
                        double mb = playable[i].size / (1024.0 * 1024.0);
                        if (mb >= 1024.0) {
                            char buf[32];
                            snprintf(buf, sizeof(buf), " · %.2f GB", mb / 1024.0);
                            subtitle += buf;
                        } else {
                            char buf[32];
                            snprintf(buf, sizeof(buf), " · %.1f MB", mb);
                            subtitle += buf;
                        }
                    }

                    auto* cell = new MediaCell(
                        is_video ? ui::Icon::Video : ui::Icon::Music,
                        playable[i].name, subtitle);
                    size_t idx = i;
                    std::vector<MediaItem> pl = playlist;
                    cell->registerClickAction([pl, idx](brls::View*) {
                        brls::Application::pushActivity(new PlayerActivity(pl, idx));
                        return true;
                    });
                    list_->addView(cell);
                }
            }

            list_->setPaddingBottom(28.0f);
        });
    }).detach();
}

} // namespace muvik
