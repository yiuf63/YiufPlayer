#pragma once

namespace muvik {

// 商店预告片用的真实交互导览（仅在 MUVIK_DEMO_TOUR=1 时启用）。
//
// 与 functional_smoke 不同：这里不跑断言、不退出，只按时间轴向正在运行的
// 程序注入真实的手柄/键盘输入，遍历「媒体库浏览 → 剧集详情 → 播放 →
// 暂停/快进/选集/音轨/字幕 → 搜索软键盘 → 设置」完整流程。
// 配合 MUVIK_FRAMEGRAB_PIPE 逐帧录制真实 GL 帧缓冲，供
// scripts/record_store_trailer.py 编码成商店预告片。
void startStoreDemo();

// 在主循环每帧调用。返回 true 表示导览结束、调用方应退出主循环。
bool tickStoreDemo();

} // namespace muvik
