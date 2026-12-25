#include "view/virtual_keyboard.hpp"

#include <borealis/core/application.hpp>
#include <borealis/core/input.hpp>
#include <borealis/views/edit_text_dialog.hpp>
#include "utils/i18n.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>

namespace muvik::view {

namespace {

// ── UTF-8 与「光标 = 码点索引」的小工具 ──
//
// Label::setCursor / nvgTextWithCursor 用的是字形（码点）索引，
// 而 std::string 是 UTF-8 字节串；直接拿字节下标会让中文/emoji 光标错位。

size_t utf8CpLen(unsigned char c) {
    if (c < 0x80) return 1;
    if ((c >> 5) == 0x6) return 2;
    if ((c >> 4) == 0xE) return 3;
    if ((c >> 3) == 0x1E) return 4;
    return 1;
}

int cpCount(const std::string& s) {
    int n = 0;
    for (size_t i = 0; i < s.size();) {
        size_t len = utf8CpLen(static_cast<unsigned char>(s[i]));
        if (i + len > s.size()) len = 1;
        i += len;
        ++n;
    }
    return n;
}

size_t byteOffsetForCp(const std::string& s, int cp) {
    if (cp <= 0) return 0;
    int n = 0;
    for (size_t i = 0; i < s.size();) {
        if (n >= cp) return i;
        size_t len = utf8CpLen(static_cast<unsigned char>(s[i]));
        if (i + len > s.size()) len = 1;
        i += len;
        ++n;
    }
    return s.size();
}

std::string trimToCp(const std::string& s, int maxCp) {
    if (maxCp <= 0) return {};
    return s.substr(0, byteOffsetForCp(s, maxCp));
}

void appendCodepoint(std::string& out, unsigned int cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x110000) {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

} // namespace

// 手柄文本输入。
//
// **这里用 borealis 自带的 EditTextDialog，不再自己画键盘。**
//
// 它的核心编辑事件（insertTextEvent / backspaceEvent / cursorMoveEvent /
// clipboardEvent）在 GLFWImeManager::openInputDialog 里接线，但项目走的是
// VirtualKeyboard（为了不触发桌面终端输入法阻塞）。此前这里只订阅了
// submit/cancel，结果**软键盘按键点了也不会改文本**；物理键盘字符也没接。
// 现在把完整编辑状态机与物理键盘字符事件都接到同一个对话框上：
//   · 屏幕软键盘：鼠标/触摸点击或手柄 A 都可输入
//   · 物理键盘：直接输入（含 Unicode codepoint）、退格、方向键、
//     Home/End、Ctrl/Cmd+V 粘贴、Enter 提交、Esc 取消
//   · 与手柄模式共存：不抢 B/X/Y 等手柄按键语义

void openForText(std::function<void(std::string)> f, const std::string& headerText,
                 const std::string& subText, int maxStringLength,
                 const std::string& initialText, InputKind kind) {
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
        maxStringLength, std::string(), {}, kind);
}

void VirtualKeyboard::show(const std::string& header, const std::string& initial,
                           std::function<void(std::string, bool)> onDone, int maxLength,
                           const std::string& hint,
                           std::function<Status(const std::string&)> statusProvider,
                           InputKind kind) {
    if (maxLength <= 0) maxLength = 128;

    auto* dialog = new brls::EditTextDialog();
    dialog->setHeaderText(header);
    dialog->setHintText(hint);   // 空串时回退到框架默认提示「请输入...」
    dialog->setInputKind(kind == InputKind::MediaSearch
                             ? brls::KeyboardInputKind::Search
                             : (kind == InputKind::Url ? brls::KeyboardInputKind::Url
                                                       : brls::KeyboardInputKind::Generic));
    if (kind == InputKind::Url)
        dialog->setSubmitLabel(i18n::tr("keyboard.confirm_url", "确认地址"));
    // 点击遮罩：搜索保留当前查询词（只关闭弹窗），其余输入按取消处理。
    dialog->setDismissPreservesText(kind == InputKind::MediaSearch);
    dialog->setText(trimToCp(initial, maxLength));

    struct State {
        std::string text;
        int cursor = 0;
        int maxLength = 128;
        bool done = false;
        bool charSubscribed = false;
        brls::Event<unsigned int>::Subscription charSub {};
    };
    auto state = std::make_shared<State>();
    state->text = trimToCp(initial, maxLength);
    state->cursor = cpCount(state->text);
    state->maxLength = maxLength;

    auto alive = std::make_shared<std::atomic<bool>>(true);

    // 用一个共享状态保证回调只触发一次：提交与取消是两条独立的
    // 事件路径，且都会 popActivity。若都触发，业务侧会收到两次结果。
    auto fired = std::make_shared<bool>(false);

    auto refresh = [state, dialog, alive, statusProvider, kind]() {
        if (!alive->load() || brls::Application::isViewDead(dialog)) return;
        dialog->setText(state->text);
        dialog->setCursor(state->cursor);
        dialog->setCountText(std::to_string(cpCount(state->text)) + "/" +
                             std::to_string(state->maxLength));
        dialog->setClearEnabled(!state->text.empty());
        if (statusProvider) {
            Status st = statusProvider(state->text);
            // 搜索模式固定预留反馈行：空输入显示搜索提示，不收缩编辑条（避免跳动）。
            if (!st.has_input && st.count.empty() && st.title.empty()) {
                st.title = i18n::tr("keyboard.search_feedback_hint",
                                    "支持拼音和首字母，例如 lxh");
            }
            dialog->setSearchStatus(st.count, st.title, st.no_results);
            // P0-1：保持提交语义，不再用「关闭搜索」替代；无结果（含空输入）
            // 时按钮置灰但文案仍明确显示「查看结果（0）」与结果数一致。
            if (st.result_count > 0) {
                dialog->setSubmitLabel(
                    i18n::tr("keyboard.view_results", "查看结果") +
                    "（" + std::to_string(st.result_count) + "）");
                dialog->setSubmitEnabled(true);
            } else {
                dialog->setSubmitLabel(
                    i18n::tr("keyboard.view_results", "查看结果") + "（0）");
                dialog->setSubmitEnabled(false);
            }
        } else if (kind == InputKind::Url) {
            const std::string& t = state->text;
            const bool valid = t.rfind("http://", 0) == 0 || t.rfind("https://", 0) == 0;
            if (!t.empty() && !valid) {
                dialog->setSearchStatus(
                    std::string(),
                    i18n::tr("keyboard.url_invalid", "地址需以 http:// 或 https:// 开头"),
                    true);
            } else {
                // URL 模式也固定保留反馈行：空/合法时显示格式提示，不改变编辑条高度。
                dialog->setSearchStatus(
                    std::string(),
                    i18n::tr("net.url_hint", "支持 http:// 或 https://，含端口与路径"),
                    false);
            }
            dialog->setSubmitLabel(i18n::tr("keyboard.confirm_url", "确认地址"));
            dialog->setSubmitEnabled(!t.empty() && valid);
        } else {
            dialog->setStatusText(std::string());
        }
    };

    auto insertText = [state, dialog, alive, refresh](const std::string& raw) {
        if (state->done || !alive->load() || brls::Application::isViewDead(dialog)) return;
        const int room = state->maxLength - cpCount(state->text);
        if (room <= 0 || raw.empty()) return;
        // 超过长度限制时拒绝整段插入（多字符快捷/粘贴不会只塞进半截）。
        const int addCp = cpCount(raw);
        if (addCp > room) return;
        const std::string add = raw;
        if (add.empty()) return;
        const size_t off = byteOffsetForCp(state->text, state->cursor);
        state->text.insert(off, add);
        state->cursor = std::clamp(state->cursor + addCp, 0, cpCount(state->text));
        refresh();
    };

    auto backspace = [state, dialog, alive, refresh]() {
        if (state->done || !alive->load() || brls::Application::isViewDead(dialog)) return;
        if (state->cursor <= 0 || state->text.empty()) return;
        const size_t from = byteOffsetForCp(state->text, state->cursor - 1);
        const size_t to   = byteOffsetForCp(state->text, state->cursor);
        if (to > from) state->text.erase(from, to - from);
        state->cursor = std::clamp(state->cursor - 1, 0, cpCount(state->text));
        refresh();
    };

    auto moveCursor = [state, alive](int delta) {
        if (!alive->load()) return;
        state->cursor = std::clamp(state->cursor + delta, 0, cpCount(state->text));
    };

    auto clearAll = [state, dialog, alive, refresh]() {
        if (state->done || !alive->load() || brls::Application::isViewDead(dialog)) return;
        state->text.clear();
        state->cursor = 0;
        refresh();
    };

    auto finish = [onDone, fired, dialog, alive, state](bool ok) {
        if (*fired) return;
        *fired = true;
        state->done = true;
        alive->store(false);
        if (state->charSubscribed) {
            if (auto* platform = brls::Application::getPlatform()) {
                if (auto* im = platform->getInputManager())
                    im->getKeyboardCharInputEvent()->unsubscribe(state->charSub);
            }
            state->charSubscribed = false;
        }
        const std::string text = brls::Application::isViewDead(dialog)
                                     ? state->text
                                     : dialog->getText();
        if (onDone) onDone(text, ok);
    };

    dialog->getSubmitEvent()->subscribe([finish](...) { finish(true); });
    dialog->getCancelEvent()->subscribe([finish](...) { finish(false); });
    dialog->getInsertTextEvent()->subscribe(
        [insertText](const std::string& s) { insertText(s); });
    dialog->getClipboardEvent()->subscribe(
        [insertText](const std::string& s) { insertText(s); });
    dialog->getReplaceTextEvent()->subscribe(
        [state, refresh, alive, dialog, maxLength](const std::string& s) {
            if (!alive->load() || state->done || brls::Application::isViewDead(dialog)) return;
            state->text = trimToCp(s, maxLength);
            state->cursor = cpCount(state->text);
            refresh();
        });
    dialog->getBackspaceEvent()->subscribe(
        [backspace]() { backspace(); });
    dialog->getClearEvent()->subscribe(
        [clearAll]() { clearAll(); });
    dialog->getCursorMoveEvent()->subscribe(
        [moveCursor](int delta) { moveCursor(delta); });

    // 物理键盘字符事件（GLFW char callback 转发过来的 Unicode codepoint）。
    if (auto* platform = brls::Application::getPlatform()) {
        if (auto* im = platform->getInputManager()) {
            auto* ev = im->getKeyboardCharInputEvent();
            state->charSub = ev->subscribe([insertText, alive, dialog, state](unsigned int cp) {
                if (!alive->load() || state->done || brls::Application::isViewDead(dialog)) return;
                // P0-1：物理键盘输入时进入文本焦点层，不移动虚拟键盘焦点环。
                dialog->notifyPhysicalTextInput();
                std::string s;
                appendCodepoint(s, cp);
                insertText(s);
            });
            state->charSubscribed = true;
        }
    }

    // reduced motion：关闭键盘上滑过渡（0ms 直接显示）。
    if (const char* rm = std::getenv("MUVIK_REDUCED_MOTION")) {
        if (*rm && std::strcmp(rm, "0") != 0)
            dialog->setReducedMotion(true);
    }

    // 自检/截图钩子：在打开前切换屏幕键盘布局（0=字母 / 1=大写 / 2=符号）
    // 并选择性输出焦点按键矩形，供 verify_ui 做高亮文字对比度检查。
    if (const char* mode = std::getenv("MUVIK_KEYBOARD_MODE")) {
        int m = std::atoi(mode);
        if (m >= 0 && m <= 2) dialog->setKeyboardMode(m);
    }
    if (std::getenv("MUVIK_KEYBOARD_DEBUG")) dialog->setDebugKeyFocus(true);

    refresh();
    dialog->open();
    // 测试/截图钩子：按需在打开后直接把焦点送进键盘（等同手柄按 A）。
    if (const char* focus = std::getenv("MUVIK_KEYBOARD_FOCUS")) {
        if (std::strcmp(focus, "keyboard") == 0)
            dialog->enterKeyboardFocus();
    }
}

} // namespace muvik::view
