#pragma once

#include "utils/task_cancel.hpp"

#include <atomic>
#include <memory>
#include <vector>
#include <vector>
#include <memory>
#include <atomic>

#include <borealis.hpp>
#include "plugin/plugin_manager.hpp"
#include <functional>

namespace muvik {

// 插件管理面板：展示已加载插件的状态，提供重新扫描与打开目录的入口。
// 手柄与触控均可操作。
class PluginManagerActivity : public brls::Activity {
public:
    PluginManagerActivity() = default;
    ~PluginManagerActivity() override;

    brls::View* createContentView() override;
    void onContentAvailable() override;

private:
    void render();
    void revealPluginFolder();

    brls::AppletFrame* frame_ = nullptr;
    brls::ScrollingFrame* scroller_ = nullptr;
    brls::Box* list_ = nullptr;
    std::vector<std::shared_ptr<std::atomic<bool>>> alive_flags_;
    // 页面持有的后台任务取消组：析构时自动取消所有长任务
    TaskGroup tasks_;
};

} // namespace muvik
