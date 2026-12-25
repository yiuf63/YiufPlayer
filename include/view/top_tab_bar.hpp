#pragma once

// 顶部标签栏：横向胶囊标签 + 品牌区。
//
// 为什么不用 borealis 的 Sidebar：
//   设计稿是**顶部横向标签**，而 TabFrame 的导航固定是左侧竖栏。
//   改导航结构不能简单换皮肤 —— TabFrame::addTab 把「创建内容」的
//   回调挂在 SidebarItem 的聚焦事件上，换掉 Sidebar 就断掉了内容切换。
//
//   做法：把 TabFrame 的 sidebar 宽度设为 0 隐藏掉，自己画这条标签栏，
//   点击时调 tab_frame_->focusTab(index) 触发原有的回调链。
//   这样焦点与 Tab 生命周期（切标签会 delete 旧 Tab）仍由 borealis 负责，
//   我们只替换「看起来是什么样」。
//
// 视觉规格（docs/UI-DESIGN.md §7.1）：
//   左：品牌标记 + 粗体 "Yiuf"
//   中：四个顶部标签，当前项白底深色字 + 粗体（焦点不落在这里）
//   右：状态（时间 / Wi-Fi / 电量，由 StatusStripView 单独绘制）
// 布局公式与 tabAtPoint()/tabCenterLocal() 共用，改一处要三处同步。

#include <borealis.hpp>
#include <functional>
#include <string>
#include <vector>

namespace muvik::view {

class TopTabBar : public brls::View {
public:
    struct Tab {
        std::string label;
    };

    TopTabBar();

    void setTabs(std::vector<Tab> tabs);
    // 当前选中项。-1 表示还没选。
    void setActive(int index);
    int getActive() const { return active_; }

    // 点击某个标签时回调（参数是索引）。
    void setOnSelect(std::function<void(int)> cb) { on_select_ = std::move(cb); }

    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override;

    // 本视图不参与手柄焦点，但必须接收触摸命中（见 cpp 注释）。
    brls::View* hitTest(brls::Point point) override;

    // 某个标签在控件本地坐标下的中心点。自动化点击与命中测试共用同一套
    // 布局公式，避免两处各算一遍（第 236 轮）。
    bool tabCenterLocal(int index, float& out_x, float& out_y);

private:
    // 命中测试：返回点击位置对应的标签索引，-1 表示没命中。
    //
    // 不能叫 hitTest —— 那会遮蔽 View 的同名虚函数（-Woverloaded-virtual）。
    int tabAtPoint(float lx, float ly, float width, float height);

    std::vector<Tab> tabs_;
    int active_ = -1;
    int last_hint_device_ = -1;
    std::function<void(int)> on_select_;

    // 品牌区宽度：logo + 字约占 18% 宽度；标签组按屏幕几何居中，
    // 窄屏时自动收窄内边距并隐藏肩键提示（见 computeLayout）。
    static constexpr float BRAND_W = 240.0f;
    static constexpr float TAB_H = 42.0f;
    static constexpr float TAB_GAP = 8.0f;
    static constexpr float TAB_PAD_X = 22.0f;

    struct Layout {
        std::vector<float> widths;
        float total = 0.0f;
        float start = 0.0f;    // 本地坐标
        float pad_x = TAB_PAD_X;
        float gap = TAB_GAP;
        bool show_shoulders = true;
        bool show_brand_text = true;
    };
    Layout computeLayout(NVGcontext* vg, float width, float origin_x) const;
};

} // namespace muvik::view
