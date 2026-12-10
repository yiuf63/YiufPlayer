#pragma once

// 手柄可操作的屏幕软键盘对话框。
//
// 为什么需要（Steam Deck Verified 的硬性条件）：
//   Valve 的「完全支持控制器」要求：任何需要文本输入的场景都必须能
//   **纯手柄完成**，「不得卡在桌面输入法」。
//
//   而 borealis 桌面平台的 DesktopImeManager 实现是：
//
//       static std::string terminalInput(...) {
//           std::getline(std::cin, line);      // ← 从终端读
//       }
//
//   在 Steam 游戏模式下没有终端可读，std::getline 会**永久阻塞**：
//   用户在搜索框按 A，界面直接冻住，只能强制退出。这不是观感问题，
//   是 Deck Verified 会卡住的一项。
//
// 设计取舍：
//   · 不做九宫格 T9 —— 用户要输 URL、密码、搜索词，字符集要全
//   · 十字键在键位间移动，A 输入，X 退格，Y 切换大小写/符号页，
//     B 取消，LB/RB 左右移光标
//   · 布局用「全键盘」而不是手机 T9：掌机屏幕 1280×720 放得下，
//     且减少跨页次数（输 URL 时高频用到 / : . - 等符号）
//
// 不做 IME 候选词：中文输入需要词库与组词引擎，属于另一个量级的工程。
// 本键盘覆盖 ASCII，中文搜索请用英文片名或已刮削的标题。

#include <borealis.hpp>
#include <functional>
#include <string>
#include <vector>

namespace muvik::view {

class VirtualKeyboard : public brls::Box {
public:
    // 弹出键盘。完成时回调 (result, confirmed)。
    // confirmed=false 表示用户按 B 取消。
    static void show(const std::string& header, const std::string& initial,
                     std::function<void(std::string, bool)> onDone,
                     int maxLength = 128);

private:
    VirtualKeyboard(std::string header, std::string initial, int maxLength);

    struct Key {
        std::string label;   // 显示文字
        std::string insert;  // 实际插入的字符（空表示功能键）
        int action = 0;      // 0=输入 1=退格 2=切换页 3=确认 4=取消 5=左移 6=右移
    };

    void buildLayout(int page);
    void refreshLabel();
    void moveFocus(int dx, int dy);

    void onKey(brls::View* view);
    void bindKeyActions(brls::Box* btn);

    std::string header_;
    std::string text_;
    std::string initial_;
    int max_length_;
    int page_ = 0;              // 0=小写 1=大写 2=符号
    int focus_idx_ = 0;
    std::vector<Key> keys_;
    std::vector<brls::Box*> rows_;
    class brls::Label* input_label_ = nullptr;
    std::function<void(std::string, bool)> on_done_;
};

} // namespace muvik::view
