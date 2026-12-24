#pragma once
#include <borealis/core/box.hpp>
#include <borealis/views/label.hpp>
#include <borealis/core/bind.hpp>

namespace brls
{
class EditTextDialog : public Box
{
  public:
    EditTextDialog();
    ~EditTextDialog() override;
    void open();
    void setText(const std::string& value);
    // 取当前文本。
    //
    // 为什么需要加这个：submitEvent 是 Event<>（不带参数），
    // 提交时调用方拿不到用户输入的字符串，只能自己再管一份状态。
    // 上游没提供 getter，而 content 是 private，所以必须在本类内暴露。
    const std::string& getText() const { return this->content; }
    void setHeaderText(const std::string& value);
    void setHintText(const std::string& value);
    void setCountText(const std::string& value);
    // Muvik 补丁：输入框下方的实时状态行（搜索命中数/片名等）。
    void setStatusText(const std::string& value);
    // Muvik 补丁：搜索反馈（数量行 + 首项名称），固定 38dp 高度不撑动键盘。
    void setSearchStatus(const std::string& countText, const std::string& titleText);
    // Muvik 补丁：动态改写主提交键（完成 / 查看结果（N））。
    void setSubmitLabel(const std::string& label);
    // Muvik 补丁：无匹配时禁用提交（保留继续编辑能力）。
    void setSubmitEnabled(bool enabled);
    void setCursor(int cursor);
    // Muvik 补丁：提交 / 取消统一入口（手柄 START/B、键盘 Enter/Esc、
    // 软键盘「完成」按钮都走这里），保证文本输入态及时释放。
    void requestSubmit();
    void requestCancel();
    // Muvik 补丁：切换屏幕键盘布局（0=字母 / 1=大写 / 2=符号）。
    // 供测试与截图钩子使用；切换后重建按键并回到该布局的默认焦点行。
    void setKeyboardMode(int mode);
    // Muvik 补丁：测试/自检时在日志里输出当前焦点按键的屏幕矩形。
    void setDebugKeyFocus(bool enabled);
    bool isTranslucent() override;
    void onLayout() override;
    Event<Point>* getLayoutEvent();
    Event<>* getBackspaceEvent();
    Event<>* getCancelEvent();
    Event<>* getSubmitEvent();
    Event<std::string>* getClipboardEvent();
    Event<std::string>* getInsertTextEvent();
    Event<>* getClearEvent();
    Event<int>* getCursorMoveEvent();
    void updateUI();
  private:
    std::string content;
    std::string hint;
    Event<Point> layoutEvent;
    Event<> backspaceEvent, cancelEvent, summitEvent, clearEvent;
    Event<std::string> clipboardEvent, insertTextEvent;
    Event<int> cursorMoveEvent;
    int keyboardMode = 0;
    bool debugKeyFocus = false;
    bool init = false;

    void buildKeyboard();
    void releaseTextInput();
    bool textInputCaptured = false;
    bool closing = false;
    std::string submit_label_ = "\xE5\xAE\x8C\xE6\x88\x90"; // 完成
    Box* submit_key_ = nullptr;
    bool submit_enabled_ = true;

    BRLS_BIND(brls::Label, header, "brls/dialog/header");
    BRLS_BIND(brls::Label, label, "brls/dialog/label");
    BRLS_BIND(brls::Label, count, "brls/dialog/count");
    BRLS_BIND(brls::Box, status_box, "brls/dialog/status");
    BRLS_BIND(brls::Label, status_count, "brls/dialog/status_count");
    BRLS_BIND(brls::Label, status_title, "brls/dialog/status_title");
    BRLS_BIND(brls::Box, keyboardBox, "brls/dialog/keyboard");
    BRLS_BIND(brls::Box, container, "brls/container");
};
}