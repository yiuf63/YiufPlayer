#include "view/virtual_keyboard.hpp"

#include <borealis/views/edit_text_dialog.hpp>

#include <functional>
#include <memory>
#include <string>

namespace muvik::view {

// 手柄文本输入。
//
// **这里用 borealis 自带的 EditTextDialog，不再自己画键盘。**
//
// 为什么改：本文件最初是自建的键盘实现（约 300 行，三页布局 + 十字键
// 导航 + 功能行）。写完才发现 external/borealis/library/lib/views/
// edit_text_dialog.cpp 里早有一个 446 行的完整实现，而且比自建的更全：
//   · B 取消、X 退格、Y 空格、LB/RB 移光标、START 提交
//   · 三种布局（字母 / 大写 / 符号）
//   · 内置 http:// https:// .com .cn 快捷短语（输 WebDAV 地址不必逐字拼）
//
// 它唯一的问题是**没接线**：DesktopPlatform::getImeManager() 返回的是
// DesktopImeManager，而后者 openForText 的实现是 std::getline(std::cin)
// ——在 Steam 游戏模式下没终端可读，会永久阻塞。EditTextDialog 因此
// 成了从不被调用的死代码。
//
// 所以正确做法不是重写一遍，而是把它接上。
//
// 下游为它补了一个 getText()：submitEvent 是 Event<> 不带参数，
// 提交时拿不到用户输入。见 external/borealis/PATCHES.md。

void openForText(std::function<void(std::string)> f, const std::string& headerText,
                 const std::string& subText, int maxStringLength,
                 const std::string& initialText) {
    // subText 不用：EditTextDialog 的 hint 位留空更清爽，标题已说明用途。
    (void)subText;
    VirtualKeyboard::show(
        headerText, initialText,
        [f](std::string text, bool confirmed) {
            // 取消时**不回调**。
            //
            // 与 borealis 的 openForText 语义一致：那个实现只在用户输入
            // 后调用一次。若取消也回调，调用方会把空串当成「用户清空了」，
            // 于是取消操作反而覆盖了原值。
            if (confirmed && f) f(std::move(text));
        },
        maxStringLength);
}

void VirtualKeyboard::show(const std::string& header, const std::string& initial,
                           std::function<void(std::string, bool)> onDone, int maxLength) {
    auto* dialog = new brls::EditTextDialog();
    dialog->setHeaderText(header);
    if (!initial.empty()) dialog->setText(initial);
    dialog->setHintText(std::string());   // 不显示额外提示，标题已说明用途
    (void)maxLength;                      // 长度上限由 EditTextDialog 内部管理

    // 用一个共享状态保证回调只触发一次：提交与取消是两条独立的
    // 事件路径，且都会 popActivity。若都触发，业务侧会收到两次结果。
    auto fired = std::make_shared<bool>(false);
    auto finish = [onDone, fired, dialog](bool ok) {
        if (*fired) return;
        *fired = true;
        const std::string text = dialog->getText();
        if (onDone) onDone(text, ok);
    };

    dialog->getSubmitEvent()->subscribe([finish](...) { finish(true); });
    dialog->getCancelEvent()->subscribe([finish](...) { finish(false); });

    dialog->open();
}

} // namespace muvik::view
