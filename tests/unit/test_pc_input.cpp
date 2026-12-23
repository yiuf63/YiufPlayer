// 单元测试：PC 键盘快捷键映射（纯逻辑，无 Borealis 运行时）
#include "utils/pc_input.hpp"
#include "test_framework.hpp"

using namespace muvik;
using namespace brls;

static PcKeyAction key(int code, int mods = 0, bool player = false, bool text = false) {
    PcInputContext ctx;
    ctx.player = player;
    ctx.textInput = text;
    return mapPcKey(code, mods, ctx);
}

int main() {
    TEST_SUITE();

    TEST_BEGIN("PC 输入 / 全屏与退出全局键");
    CHECK_TRUE(key(BRLS_KBD_KEY_F11) == PcKeyAction::Fullscreen, "F11 全屏");
    CHECK_TRUE(key(BRLS_KBD_KEY_ENTER, BRLS_KBD_MODIFIER_ALT) == PcKeyAction::Fullscreen, "Alt+Enter 全屏");
    CHECK_TRUE(key(BRLS_KBD_KEY_F, BRLS_KBD_MODIFIER_META) == PcKeyAction::Fullscreen, "Cmd/Meta+F 全屏");
    CHECK_TRUE(key(BRLS_KBD_KEY_Q, BRLS_KBD_MODIFIER_CTRL) == PcKeyAction::Quit, "Ctrl+Q 退出");
    CHECK_TRUE(key(BRLS_KBD_KEY_Q, BRLS_KBD_MODIFIER_META) == PcKeyAction::Quit, "Cmd+Q 退出");
    CHECK_TRUE(key(BRLS_KBD_KEY_Q) == PcKeyAction::PrevTab, "单按 Q 是上一页而非退出");

    TEST_BEGIN("PC 输入 / 文本输入态让路");
    CHECK_TRUE(key(BRLS_KBD_KEY_S, 0, false, true) == PcKeyAction::None, "文本态 S 不触发快捷键");
    CHECK_TRUE(key(BRLS_KBD_KEY_SPACE, 0, true, true) == PcKeyAction::None, "文本态空格不触发播放暂停");
    CHECK_TRUE(key(BRLS_KBD_KEY_A, 0, true, true) == PcKeyAction::None, "文本态 A 不触发音轨");
    CHECK_TRUE(key(BRLS_KBD_KEY_ESCAPE, 0, false, true) == PcKeyAction::None, "文本态 Esc 交给对话框");
    CHECK_TRUE(key(BRLS_KBD_KEY_F11, 0, true, true) == PcKeyAction::Fullscreen, "文本态仍可 F11 全屏");
    CHECK_TRUE(key(BRLS_KBD_KEY_Q, BRLS_KBD_MODIFIER_CTRL, true, true) == PcKeyAction::Quit, "文本态仍可 Ctrl+Q 退出");

    TEST_BEGIN("PC 输入 / 菜单导航与切页");
    CHECK_TRUE(key(BRLS_KBD_KEY_UP) == PcKeyAction::NavigateUp, "↑ 上");
    CHECK_TRUE(key(BRLS_KBD_KEY_W) == PcKeyAction::NavigateUp, "W 上");
    CHECK_TRUE(key(BRLS_KBD_KEY_DOWN) == PcKeyAction::NavigateDown, "↓ 下");
    CHECK_TRUE(key(BRLS_KBD_KEY_S) == PcKeyAction::NavigateDown, "S 下（菜单而非字幕）");
    CHECK_TRUE(key(BRLS_KBD_KEY_LEFT) == PcKeyAction::NavigateLeft, "← 左");
    CHECK_TRUE(key(BRLS_KBD_KEY_A) == PcKeyAction::NavigateLeft, "A 左（菜单而非音轨）");
    CHECK_TRUE(key(BRLS_KBD_KEY_RIGHT) == PcKeyAction::NavigateRight, "→ 右");
    CHECK_TRUE(key(BRLS_KBD_KEY_D) == PcKeyAction::NavigateRight, "D 右");
    CHECK_TRUE(key(BRLS_KBD_KEY_ENTER) == PcKeyAction::Activate, "Enter 激活");
    CHECK_TRUE(key(BRLS_KBD_KEY_SPACE) == PcKeyAction::Activate, "Space 激活");
    CHECK_TRUE(key(BRLS_KBD_KEY_ESCAPE) == PcKeyAction::Back, "Esc 返回");
    CHECK_TRUE(key(BRLS_KBD_KEY_BACKSPACE) == PcKeyAction::Back, "Backspace 返回");
    CHECK_TRUE(key(BRLS_KBD_KEY_TAB) == PcKeyAction::NextTab, "Tab 下一页");
    CHECK_TRUE(key(BRLS_KBD_KEY_TAB, BRLS_KBD_MODIFIER_SHIFT) == PcKeyAction::PrevTab, "Shift+Tab 上一页");
    CHECK_TRUE(key(BRLS_KBD_KEY_Q) == PcKeyAction::PrevTab, "Q 上一页");
    CHECK_TRUE(key(BRLS_KBD_KEY_E) == PcKeyAction::NextTab, "E 下一页");
    CHECK_TRUE(key(BRLS_KBD_KEY_X) == PcKeyAction::ButtonX, "X 获取信息/刮削");
    CHECK_TRUE(key(BRLS_KBD_KEY_Y) == PcKeyAction::ButtonY, "Y 重新扫描");

    TEST_BEGIN("PC 输入 / 播放器快捷键");
    CHECK_TRUE(key(BRLS_KBD_KEY_SPACE, 0, true) == PcKeyAction::PlayerTogglePlay, "Space 播放暂停");
    CHECK_TRUE(key(BRLS_KBD_KEY_ENTER, 0, true) == PcKeyAction::Activate, "Enter 激活 OSD");
    CHECK_TRUE(key(BRLS_KBD_KEY_ESCAPE, 0, true) == PcKeyAction::Back, "Esc 返回/关闭控制栏");
    CHECK_TRUE(key(BRLS_KBD_KEY_BACKSPACE, 0, true) == PcKeyAction::Back, "Backspace 返回");
    CHECK_TRUE(key(BRLS_KBD_KEY_LEFT, 0, true) == PcKeyAction::PlayerSeekBack10, "← 快退 10s");
    CHECK_TRUE(key(BRLS_KBD_KEY_RIGHT, 0, true) == PcKeyAction::PlayerSeekForward10, "→ 快进 10s");
    CHECK_TRUE(key(BRLS_KBD_KEY_Q, 0, true) == PcKeyAction::PlayerSeekBack15, "Q 快退 15s");
    CHECK_TRUE(key(BRLS_KBD_KEY_E, 0, true) == PcKeyAction::PlayerSeekForward15, "E 快进 15s");
    CHECK_TRUE(key(BRLS_KBD_KEY_UP, 0, true) == PcKeyAction::PlayerPlaylist, "↑ 播放列表");
    CHECK_TRUE(key(BRLS_KBD_KEY_DOWN, 0, true) == PcKeyAction::PlayerControlBar, "↓ 控制栏");
    CHECK_TRUE(key(BRLS_KBD_KEY_F, 0, true) == PcKeyAction::Fullscreen, "F 全屏");
    CHECK_TRUE(key(BRLS_KBD_KEY_M, 0, true) == PcKeyAction::PlayerMute, "M 静音");
    CHECK_TRUE(key(BRLS_KBD_KEY_S, 0, true) == PcKeyAction::PlayerSubtitle, "S 字幕");
    CHECK_TRUE(key(BRLS_KBD_KEY_A, 0, true) == PcKeyAction::PlayerAudio, "A 音轨");
    CHECK_TRUE(key(BRLS_KBD_KEY_LEFT_BRACKET, 0, true) == PcKeyAction::PlayerSpeedDown, "[ 减速");
    CHECK_TRUE(key(BRLS_KBD_KEY_RIGHT_BRACKET, 0, true) == PcKeyAction::PlayerSpeedUp, "] 加速");
    CHECK_TRUE(key(BRLS_KBD_KEY_C, 0, true) == PcKeyAction::PlayerSpeedCycle, "C 循环倍速");
    CHECK_TRUE(key(BRLS_KBD_KEY_Z, 0, true) == PcKeyAction::PlayerAspect, "Z 画面比例");
    CHECK_TRUE(key(BRLS_KBD_KEY_L, 0, true) == PcKeyAction::PlayerLock, "L 触控锁定");
    CHECK_TRUE(key(BRLS_KBD_KEY_MINUS, 0, true) == PcKeyAction::PlayerVolumeDown, "- 音量减");
    CHECK_TRUE(key(BRLS_KBD_KEY_EQUAL, 0, true) == PcKeyAction::PlayerVolumeUp, "= 音量加");
    CHECK_TRUE(key(BRLS_KBD_KEY_S, 0, true, false) != PcKeyAction::NavigateDown, "播放页 S 不与菜单下移冲突");

    TEST_BEGIN("PC 输入 / 带 Ctrl 的普通键不误触");
    CHECK_TRUE(key(BRLS_KBD_KEY_S, BRLS_KBD_MODIFIER_CTRL, true) == PcKeyAction::None, "Ctrl+S 不切字幕");
    CHECK_TRUE(key(BRLS_KBD_KEY_A, BRLS_KBD_MODIFIER_CTRL) == PcKeyAction::None, "Ctrl+A 不导航");
    CHECK_TRUE(key(BRLS_KBD_KEY_S, BRLS_KBD_MODIFIER_META) == PcKeyAction::None, "Cmd+S 不导航");

    TEST_END();
}
