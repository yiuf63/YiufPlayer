#pragma once

// 自绘的状态条视图：时间 + 电量。
//
// 为什么是自绘 View 而不是塞 Label：
//   电量要画成图标（外框 + 内条 + 正极），borealis 的 Label 只能显示文字。
//   混用文字与自绘会导致基线对不齐，实测很难调。
//
// 它与 AppletFrame 的 header 是同级视图，由调用方放进 getHeader()。

#include <borealis.hpp>

namespace muvik::view {

class StatusStripView : public brls::View {
public:
    StatusStripView();
    ~StatusStripView() override = default;

    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override;
};

} // namespace muvik::view
