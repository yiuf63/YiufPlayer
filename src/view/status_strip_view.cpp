#include "view/status_strip_view.hpp"

#include "ui/design.hpp"
#include "ui/status_strip.hpp"

namespace muvik::view {

StatusStripView::StatusStripView() {
    // 固定宽度：右侧状态区只需要容纳「时间 + 电量」两段，
    // 给 200 逻辑像素足够。用 grow 会让它挤占标签栏空间。
    this->setWidth(200.0f);
    // 高度必须跟 AppletFrame 的 header 一致，否则状态条贴顶或沉底。
    //
    // 踩过的两个坑：
    //   · 写死 32 —— 顶栏实际 92，文字贴在上沿
    //   · 改成 AUTO —— 它撑满 header 剩余的纵向空间，沉到底部
    // 92 来自 muvik_theme.cpp 的 brls/applet_frame/header_height。
    this->setHeight(92.0f);
    this->setFocusable(false);
}

void StatusStripView::draw(NVGcontext* vg, float x, float y, float width, float height,
                           brls::Style style, brls::FrameContext* ctx) {
    (void)style;
    (void)ctx;
    if (width < 20.0f) return;
    const auto info = ui::sampleStatus();
    ui::drawStatusStrip(vg, x + width, y, height, info);
}

void attachStatusStrip(brls::AppletFrame* frame) {
    if (!frame) return;
    auto* header = frame->getHeader();
    if (!header) return;
    // 已经有状态条就别重复加（有些页面 createContentView 会被多次调用）
    if (header->getView("muvik/status_strip")) return;

    auto* status = new StatusStripView();
    status->setId("muvik/status_strip");
    status->setGrow(0.0f);
    header->addView(status);

    // 同时隐藏底栏里的东西，避免同一屏出现两份。
    //
    // 顶栏现在画了时间 + Wi-Fi + 电量，而 AppletFrame 的底栏默认也画
    // 时间和无线图标。不处理的话同一屏会有两个时间（实测顶栏 00:56、
    // 底栏 00:56:50），看起来像 bug。
    //
    // 主页面的 FileBrowserActivity 是手工做的同样处理，
    // 这里的 5 个二级页面统一在这里收口。
    if (auto* footer = frame->getFooter()) {
        if (auto* clock = footer->getView("brls/hints/time")) {
            clock->setVisibility(brls::Visibility::GONE);
        }
        if (auto* wifi = footer->getView("brls/wireless")) {
            wifi->setVisibility(brls::Visibility::GONE);
        }
    }
}

} // namespace muvik::view
