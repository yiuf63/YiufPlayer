#pragma once

// 自绘的状态条视图：时间 + 电量。
//
// 为什么是自绘 View 而不是塞 Label：
//   电量要画成图标（外框 + 内条 + 正极），borealis 的 Label 只能显示文字。
//   混用文字与自绘会导致基线对不齐，实测很难调。
//
// 它与 AppletFrame 的 header 是同级视图，由调用方放进 getHeader()。

#include <borealis.hpp>

namespace brls { class AppletFrame; }

namespace muvik::view {

class StatusStripView : public brls::View {
public:
    StatusStripView();
    ~StatusStripView() override = default;

    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override;
};

} // namespace muvik::view

namespace muvik::view {

// 给任意 AppletFrame 的顶栏附加「时间 / 电量 / Wi-Fi」状态条。
//
// 为什么需要这个函数：
//   媒体库主页面手工做了一遍（见 file_browser_activity），但
//   file_picker / network_browser / plugin_browser / plugin_manager /
//   series 这 5 个二级页面的 AppletFrame 都没有 —— 进到这些页面就看不到
//   时间和电量。掌机上这是基础信息，不该因为「进到了二级页」就消失。
//
//   没有要求这些页面也带完整的顶部标签栏：它们是二级页面，按设计稿
//   只需要标题 + 返回。但状态信息是全局的。
//
// 用法：createContentView() 里拿到 frame 后调一次即可。
void attachStatusStrip(brls::AppletFrame* frame);

} // namespace muvik::view
