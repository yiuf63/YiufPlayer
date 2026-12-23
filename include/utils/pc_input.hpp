#pragma once

// PC 键鼠 / 键盘快捷键的纯逻辑映射（不依赖 Borealis 运行时，便于单测）。
//
// 为什么要独立成模块：
//   真实键盘映射散落在平台输入层（GLFW）与 DisplayMode 的全局订阅里，
//   改一条快捷键没有任何可断言的依据。这里把「键 + 修饰键 + 上下文 →
//   动作」抽成纯函数，由 DisplayMode 消费；单元测试可以直接覆盖
//   冲突（例如 A 在媒体库/播放页含义不同）、文本输入态让路、
//   Shift+Tab 反向切页等规则。

#include <borealis/core/input.hpp>

namespace muvik {

enum class PcKeyAction {
    None = 0,
    Fullscreen,        // F11 / Alt+Enter / Cmd+F（播放器内还可按 F）
    Quit,              // Ctrl+Q / Cmd+Q
    PrevTab,           // Q / Shift+Tab
    NextTab,           // E / Tab
    NavigateUp,
    NavigateDown,
    NavigateLeft,
    NavigateRight,
    Activate,          // Enter / Space
    Back,              // Esc / Backspace
    ButtonX,           // 菜单：X（获取信息 / 刮削）
    ButtonY,           // 菜单：Y（重新扫描）
    // 播放器专用（只在播放页顶层时生效）
    PlayerTogglePlay,  // Space
    PlayerSeekBack10,  // ←
    PlayerSeekForward10, // →
    PlayerSeekBack15,  // Q
    PlayerSeekForward15, // E
    PlayerVolumeDown,  // -
    PlayerVolumeUp,    // =
    PlayerMute,        // M
    PlayerSubtitle,    // S
    PlayerAudio,       // A
    PlayerSpeedDown,   // [
    PlayerSpeedUp,     // ]
    PlayerSpeedCycle,  // C
    PlayerAspect,      // Z
    PlayerLock,        // L
    PlayerPlaylist,    // ↑
    PlayerControlBar,  // ↓
};

struct PcInputContext {
    bool player = false;    // 栈顶是视频播放页（MPVPlayerView）
    bool textInput = false; // 正在编辑文本（EditTextDialog）
};

// 把一次物理键盘按下映射为语义动作。
// 约定：
//   · 除全屏 / 退出外，带 Ctrl / Alt / Meta 的组合一律不触发普通快捷键，
//     避免和系统/输入法/文本编辑快捷键冲突。
//   · 文本输入态只保留全屏切换与退出，其余全部让路给文本编辑。
PcKeyAction mapPcKey(int key, int mods, const PcInputContext& ctx);

} // namespace muvik
