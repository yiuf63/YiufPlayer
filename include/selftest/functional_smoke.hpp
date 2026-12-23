#pragma once

namespace muvik {

// 功能级冒烟测试：注入真实按键并断言状态变化。
// 仅在设置了 MUVIK_SMOKE 环境变量时运行。
// 通过则进程以 0 退出，任一断言失败以 1 退出。
void runFunctionalSmoke();

// 桌面键鼠冒烟测试：仅在 MUVIK_PC_SMOKE 环境变量存在时运行。
// 覆盖悬停焦点、左键点击、右键返回、滚轮滚动、键盘快捷键、
// 物理键盘文本输入与播放器快捷键。任一断言失败以非 1 退出码结束。
void runPcInputSmoke();

} // namespace muvik
