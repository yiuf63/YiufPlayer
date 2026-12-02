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

} // namespace muvik::view
