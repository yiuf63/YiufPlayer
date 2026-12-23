#include "utils/pc_input.hpp"

using namespace brls;

namespace muvik {

namespace {
constexpr int kModShift = BRLS_KBD_MODIFIER_SHIFT;
constexpr int kModCtrl  = BRLS_KBD_MODIFIER_CTRL;
constexpr int kModAlt   = BRLS_KBD_MODIFIER_ALT;
constexpr int kModMeta  = BRLS_KBD_MODIFIER_META;
} // namespace

PcKeyAction mapPcKey(int key, int mods, const PcInputContext& ctx) {
    const bool shift = (mods & kModShift) != 0;
    const bool ctrl  = (mods & kModCtrl) != 0;
    const bool alt   = (mods & kModAlt) != 0;
    const bool meta  = (mods & kModMeta) != 0;

    // ── 全局：全屏 / 退出（文本输入态也保留）──
    if (key == BRLS_KBD_KEY_F11) return PcKeyAction::Fullscreen;
    if (key == BRLS_KBD_KEY_ENTER && alt) return PcKeyAction::Fullscreen;
    if (key == BRLS_KBD_KEY_F && meta) return PcKeyAction::Fullscreen;
    if (key == BRLS_KBD_KEY_Q && (ctrl || meta)) return PcKeyAction::Quit;

    // ── 文本输入态：其余快捷键一律让路 ──
    // Enter / Esc / Backspace / 方向键由 EditTextDialog 自己的
    // ACTION_KEYBOARD 处理；可打印字符由平台字符事件送入文本框。
    if (ctx.textInput) return PcKeyAction::None;

    // 其余普通快捷键不接受 Ctrl / Alt / Meta 组合（避免拦截系统快捷键）。
    if (ctrl || alt || meta) return PcKeyAction::None;

    if (ctx.player) {
        switch (key) {
            case BRLS_KBD_KEY_SPACE: return PcKeyAction::PlayerTogglePlay;
            case BRLS_KBD_KEY_ENTER: return PcKeyAction::Activate;
            case BRLS_KBD_KEY_ESCAPE:
            case BRLS_KBD_KEY_BACKSPACE: return PcKeyAction::Back;
            case BRLS_KBD_KEY_LEFT: return PcKeyAction::PlayerSeekBack10;
            case BRLS_KBD_KEY_RIGHT: return PcKeyAction::PlayerSeekForward10;
            case BRLS_KBD_KEY_UP: return PcKeyAction::PlayerPlaylist;
            case BRLS_KBD_KEY_DOWN: return PcKeyAction::PlayerControlBar;
            case BRLS_KBD_KEY_Q: return PcKeyAction::PlayerSeekBack15;
            case BRLS_KBD_KEY_E: return PcKeyAction::PlayerSeekForward15;
            case BRLS_KBD_KEY_F: return PcKeyAction::Fullscreen;
            case BRLS_KBD_KEY_M: return PcKeyAction::PlayerMute;
            case BRLS_KBD_KEY_S: return PcKeyAction::PlayerSubtitle;
            case BRLS_KBD_KEY_A: return PcKeyAction::PlayerAudio;
            case BRLS_KBD_KEY_LEFT_BRACKET: return PcKeyAction::PlayerSpeedDown;
            case BRLS_KBD_KEY_RIGHT_BRACKET: return PcKeyAction::PlayerSpeedUp;
            case BRLS_KBD_KEY_C: return PcKeyAction::PlayerSpeedCycle;
            case BRLS_KBD_KEY_Z: return PcKeyAction::PlayerAspect;
            case BRLS_KBD_KEY_L: return PcKeyAction::PlayerLock;
            case BRLS_KBD_KEY_MINUS: return PcKeyAction::PlayerVolumeDown;
            case BRLS_KBD_KEY_EQUAL: return PcKeyAction::PlayerVolumeUp;
            default: return PcKeyAction::None;
        }
    }

    // 非播放器（菜单 / 列表 / 对话框）上下文。
    switch (key) {
        case BRLS_KBD_KEY_TAB:
            return shift ? PcKeyAction::PrevTab : PcKeyAction::NextTab;
        case BRLS_KBD_KEY_Q: return PcKeyAction::PrevTab;
        case BRLS_KBD_KEY_E: return PcKeyAction::NextTab;
        case BRLS_KBD_KEY_UP:
        case BRLS_KBD_KEY_W: return PcKeyAction::NavigateUp;
        case BRLS_KBD_KEY_DOWN:
        case BRLS_KBD_KEY_S: return PcKeyAction::NavigateDown;
        case BRLS_KBD_KEY_LEFT:
        case BRLS_KBD_KEY_A: return PcKeyAction::NavigateLeft;
        case BRLS_KBD_KEY_RIGHT:
        case BRLS_KBD_KEY_D: return PcKeyAction::NavigateRight;
        case BRLS_KBD_KEY_ENTER:
        case BRLS_KBD_KEY_KP_ENTER:
        case BRLS_KBD_KEY_SPACE: return PcKeyAction::Activate;
        case BRLS_KBD_KEY_ESCAPE:
        case BRLS_KBD_KEY_BACKSPACE: return PcKeyAction::Back;
        case BRLS_KBD_KEY_X: return PcKeyAction::ButtonX;
        case BRLS_KBD_KEY_Y: return PcKeyAction::ButtonY;
        default: return PcKeyAction::None;
    }
}

} // namespace muvik
