#pragma once

#include <algorithm>

// 播放器右侧抽屉（v4）：播放列表 / 更多设置共用的 View 组件。
//
// 旧版播放列表是一个居中 brls::Dialog：关闭按钮横跨全宽、白底高亮抢走所有
// 注意力，还把 A-B / 睡眠定时 / 字幕样式塞在选集顶部。v4 改成右侧抽屉：
//   · 默认焦点落在当前播放项（选集）或第一项（更多）
//   · B / 点击遮罩 / 右上角 × 关闭
//   · 保留压栈 Activity 语义（视频由 postDrawHook 垫在下方继续显示）
//   · 视觉与交互只在本类实现一次，内容由调用方传入行数据

#include <functional>
#include <string>
#include <vector>

#include <borealis.hpp>

#include "ui/icons.hpp"
#include "ui/scene_tile.hpp"

namespace muvik {

// 播放器右侧抽屉的逻辑宽度：与 PlayerDrawerActivity 的布局共用同一公式。
// 桌面物理宽 >1280 时 576px；否则屏宽 42%（最小 360px），不超过内容区 88%。
inline float drawerPanelWidthLogical(float content_w) {
    const float win_w = brls::Application::windowWidth > 0
        ? static_cast<float>(brls::Application::windowWidth) : content_w;
    const float scale = brls::Application::windowScale > 0.0f
        ? brls::Application::windowScale : 1.0f;
    const float phys = win_w > 1280.0f
        ? 576.0f
        : std::max(360.0f, win_w * 0.42f);
    return std::min(content_w * 0.88f, phys / scale);
}

struct PlayerDrawerRow {
    ui::Icon icon = ui::Icon::None;
    std::string title;
    std::string subtitle;
    std::string badge;
    ui::SceneSpec thumb;
    bool has_thumb = false;
    float progress = -1.0f;
    bool selected = false;
    bool playing = false;      // 当前播放项：浅蓝底 + 右侧播放图标（不含左侧蓝条）
    bool close_on_activate = true;
    std::function<void()> on_activate;
};

class PlayerDrawerActivity : public brls::Activity {
public:
    PlayerDrawerActivity(std::string title, std::string subtitle,
                         std::vector<PlayerDrawerRow> rows,
                         size_t initial_focus = 0);
    ~PlayerDrawerActivity() override;

    brls::View* createContentView() override;

private:
    std::string title_;
    std::string subtitle_;
    std::vector<PlayerDrawerRow> rows_;
    size_t initial_focus_ = 0;
    brls::View* focus_target_ = nullptr;
};

} // namespace muvik
