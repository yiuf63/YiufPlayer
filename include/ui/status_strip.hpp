#pragma once

// 顶栏：品牌标识 + 时间 / 电量状态。
//
// 为什么需要它：
//   原来的顶栏只是 AppletFrame 的标题文字（"Yiuf Player"），
//   切到目录里才变成路径。掌机上用户最需要知道的两件事——
//   现在几点、还剩多少电——反而没有地方显示。
//
// 设计参考了设计稿的顶部条（logo + 状态），但**没有**照搬它的胶囊标签栏：
//   本项目的导航是 TabFrame 的左侧栏，改成顶部标签要重做焦点与生命周期，
//   收益（好看一点）与风险（TabFrame 会 delete 旧 Tab，见 AGENTS.md 陷阱 2）
//   不成比例。侧栏本身在视觉层单独调整。

#include <string>

namespace muvik::ui {

struct StatusInfo {
    std::string clock;      // "HH:MM"，空串表示不显示
    int battery_percent = -1;  // -1 表示未知
    bool charging = false;
};

// 采集状态。内部带缓存：电量/时间每秒级刷新足够，
// 而每次重绘都去读系统状态在掌机上会拖慢帧率。
StatusInfo sampleStatus();

// 绘制顶栏状态区（只画状态，不含 logo 与标签）。
// right_x 是可用区域的右边界，只在该区域内右对齐绘制。
void drawStatusStrip(void* vg, float right_x, float y, float height,
                     const StatusInfo& info);

} // namespace muvik::ui
