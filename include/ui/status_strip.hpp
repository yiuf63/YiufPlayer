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
    // Wi-Fi 信号格数 0-3。-1 表示「不可用」，不画图标。
    //
    // 为什么要区分 -1 和 0：桌面 Linux 上 borealis 的
    // getWirelessLevel() 直接 return 0（没有实现），而 0 格的正确含义是
    //「连上了但信号极差」。两者画出来都是空图标，但语义完全不同 ——
    // 所以拿不到真实值时干脆不画，避免误导。
    int wifi_level = -1;
};

// 采集状态。内部带缓存：电量/时间每秒级刷新足够，
// 而每次重绘都去读系统状态在掌机上会拖慢帧率。
StatusInfo sampleStatus();

// 绘制顶栏状态区（只画状态，不含 logo 与标签）。
// right_x 是可用区域的右边界，只在该区域内右对齐绘制。
void drawStatusStrip(void* vg, float right_x, float y, float height,
                     const StatusInfo& info);

} // namespace muvik::ui
