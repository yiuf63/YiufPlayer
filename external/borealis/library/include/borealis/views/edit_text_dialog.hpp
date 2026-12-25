#pragma once
#include <chrono>
#include <string>
#include <vector>
#include <borealis/core/application.hpp>
#include <borealis/core/box.hpp>
#include <borealis/views/label.hpp>
#include <borealis/core/bind.hpp>
#include <borealis/views/hint.hpp>
#include <borealis/views/keyboard_layout.hpp>

namespace brls
{
// 输入场景：搜索（媒体库）与 URL（WebDAV 地址）使用不同的符号行与反馈语义。
enum class KeyboardInputKind
{
    Generic = 0,
    Search  = 1,
    Url     = 2,
};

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
    // Muvik 补丁：搜索反馈（数量行 + 首项名称）；无结果用警示色，空状态自动收起。
    void setSearchStatus(const std::string& countText, const std::string& titleText,
                         bool is_error = false);
    // Muvik 补丁：动态改写主提交键（完成 / 查看结果（N））。
    void setSubmitLabel(const std::string& label);
    // Muvik 补丁：无匹配时禁用提交（保留继续编辑能力）。
    void setSubmitEnabled(bool enabled);
    // Muvik 补丁：场景化键盘布局（搜索符号行不出现域名快捷键，URL 保留协议键）。
    void setInputKind(KeyboardInputKind kind);
    KeyboardInputKind getInputKind() const { return inputKind_; }
    // Muvik 补丁：空输入时禁用「清空」键，并跳过不可用按钮的焦点导航。
    void setClearEnabled(bool enabled);
    void setCursor(int cursor);
    // Muvik 补丁：提交 / 取消统一入口（手柄 START/B、键盘 Enter/Esc、
    // 软键盘「完成」按钮都走这里），保证文本输入态及时释放。
    void requestSubmit();
    void requestCancel();
    void requestDismiss();
    // Muvik 补丁：reduced motion 时关闭键盘上滑动效（由调用方读取环境/系统设置传入）。
    void setReducedMotion(bool reduced) { reducedMotion_ = reduced; }
    // Muvik 补丁：切换屏幕键盘布局（0=字母 / 1=大写 / 2=符号）。
    // 供测试与截图钩子使用；切换后重建按键并回到该布局的默认焦点行。
    void setKeyboardMode(int mode);
    // Muvik 补丁：测试/自检时在日志里输出当前焦点按键的屏幕矩形。
    void setDebugKeyFocus(bool enabled);
    // P0-1 三层焦点：默认落在输入框（2px #62C7F2 外描边 + 轻发光），
    // 虚拟键盘默认不显示任何键的焦点环。手柄 A 从输入框进入键盘左上角，
    // B/Esc 返回输入框、第二次才关闭弹窗；物理键盘输入进入文本焦点。
    void notifyPhysicalTextInput();
    // 供测试/截图钩子主动进入键盘焦点（等同手柄按 A）。
    void enterKeyboardFocus();
    void focusInputField();
    void setDismissPreservesText(bool preserves) { dismissPreservesText_ = preserves; }
    bool isKeyboardClosed() const { return keyboardClosed_; }
    bool isInputFocused() const { return inputFocused_; }
    bool isTranslucent() override;
    void onLayout() override;
    // Muvik 补丁：三层浮层（遮罩 / 悬浮编辑条 / 悬浮键盘外壳）的绘制与动效。
    void draw(NVGcontext* vg, float x, float y, float width, float height,
              Style style, FrameContext* ctx) override;
    void willAppear(bool resetState) override;
    void onWindowSizeChanged() override;
    Event<Point>* getLayoutEvent();
    Event<>* getBackspaceEvent();
    Event<>* getCancelEvent();
    Event<>* getSubmitEvent();
    Event<std::string>* getClipboardEvent();
    Event<std::string>* getInsertTextEvent();
    Event<std::string>* getReplaceTextEvent();
    Event<>* getClearEvent();
    Event<int>* getCursorMoveEvent();
    void updateUI();
  private:
    std::string content;
    std::string hint;
    Event<Point> layoutEvent;
    Event<> backspaceEvent, cancelEvent, summitEvent, clearEvent;
    Event<std::string> clipboardEvent, insertTextEvent, replaceTextEvent;
    Event<int> cursorMoveEvent;
    int keyboardMode = 0;
    bool debugKeyFocus = false;
    bool init = false;

    void buildKeyboard();
    void applyMetrics();
    void applyEditorMetrics();
    void updateStatusVisibility();
    void startDockAnimation();
    void logLayoutIfSettled(float width, float height);
    void releaseTextInput();
    void updateFocusAppearance();
    void syncFocusLayer();
    void closeKeyboardToInput();
    void reopenKeyboard();
    void focusKeyboardKey(View* key);
    void popNow(bool submit);
    bool textInputCaptured = false;
    bool closing = false;
    bool closeAnimating_ = false;
    bool closeSubmit_ = false;
    std::chrono::steady_clock::time_point closeT0_{};
    float closeProgress_ = 1.0f;
    bool inputFocused_ = false;
    bool keyboardClosed_ = false;
    bool dismissPreservesText_ = false;
    View* lastKeyboardFocus_ = nullptr;
    std::vector<View*> keyboardKeys_;
    Event<InputType>::Subscription inputTypeSub_{};
    bool inputTypeSubscribed_ = false;
    std::string submit_label_ = "\xE5\xAE\x8C\xE6\x88\x90"; // 完成
    Box* submit_key_ = nullptr;
    Box* clear_key_ = nullptr;
    bool submit_enabled_ = true;
    bool clear_enabled_ = false;
    KeyboardInputKind inputKind_ = KeyboardInputKind::Generic;
    View* hiddenFooter_ = nullptr;
    Visibility hiddenFooterPrev_ = Visibility::VISIBLE;
    void restoreFooter();
    void hideUnderlyingFooter();

    // 三层浮层动效：键盘外壳 160ms 上移 16px + 淡入；编辑条 180ms；
    // MUVIK_REDUCED_MOTION=1 时两者均 0ms。
    bool slide_started_ = false;
    bool reducedMotion_ = false;
    bool animating_ = false;
    float editor_progress_ = 1.0f;
    float shell_progress_ = 1.0f;
    std::chrono::steady_clock::time_point anim_t0_{};
    std::string last_layout_sig_;

    keyboard_layout::Metrics metrics_{};
    float uiScale_ = 1.0f; // 物理像素 → 逻辑坐标（1 / windowScale）
    bool statusVisible_ = false;
    bool statusError_ = false;
    Box* close_btn_ = nullptr;
    bool metricsReady_ = false;

    BRLS_BIND(brls::Label, header, "brls/dialog/header");
    BRLS_BIND(brls::Box, inputCard, "brls/dialog/applet");
    BRLS_BIND(brls::Box, inputBox, "brls/dialog/input");
    BRLS_BIND(brls::Box, headerRow, "brls/dialog/header_row");
    BRLS_BIND(brls::Box, keyboardPanel, "brls/dialog/keyboard_panel");
    BRLS_BIND(brls::Label, label, "brls/dialog/label");
    BRLS_BIND(brls::Label, count, "brls/dialog/count");
    BRLS_BIND(brls::Box, status_box, "brls/dialog/status");
    BRLS_BIND(brls::Label, status_count, "brls/dialog/status_count");
    BRLS_BIND(brls::Label, status_title, "brls/dialog/status_title");
    BRLS_BIND(brls::Box, keyboardBox, "brls/dialog/keyboard");
    BRLS_BIND(brls::Hints, hintsBar, "brls/dialog/hints");
    BRLS_BIND(brls::Box, container, "brls/container");
};
}