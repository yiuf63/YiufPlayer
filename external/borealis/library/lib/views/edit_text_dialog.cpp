#include <borealis/views/edit_text_dialog.hpp>
#include <borealis/views/keyboard_layout.hpp>
#include <borealis/core/i18n.hpp>
#include <borealis/core/touch/tap_gesture.hpp>
#include <borealis/core/application.hpp>
#include <borealis/core/logger.hpp>
#include <borealis/core/theme.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>

#ifdef __PSV__
#define EDIT_TEXT_DIALOG_POP_ANIMATION TransitionAnimation::NONE
#define EDIT_TEXT_DIALOG_BACKGROUND_TRANSLUCENT false
#include <SDL2/SDL.h>
#include "borealis/platforms/sdl/sdl_video.hpp"
#else
#define EDIT_TEXT_DIALOG_POP_ANIMATION TransitionAnimation::FADE
#define EDIT_TEXT_DIALOG_BACKGROUND_TRANSLUCENT true
#endif

namespace brls
{

namespace
{
// 读取主题键；旧主题缺少 `brls/highlight/text` 时给出安全兜底，
// 不能因为一个颜色键让整个键盘绘制中断。
NVGcolor themeColorOr(const char* key, NVGcolor fallback)
{
    try
    {
        return Application::getTheme()[key];
    }
    catch (...)
    {
        return fallback;
    }
}

float keyboardLayoutHeight(float screenH)
{
    return keyboard_layout::dockHeight(screenH);
}

// Muvik 补丁：屏幕键盘按键。
//
// 原实现是裸 Box + 固定 `brls/text` 的 Label。焦点高亮由 borealis 画
// `brls/highlight/background`，在深色主题是近白底 —— 白底白字完全不可见；
// 浅色主题是强调蓝底，深色字对比也不足。
// 这里每帧按「是否聚焦 + 是否主按钮（完成）」从主题取文字颜色：
//   · 聚焦：brls/highlight/text（与高亮底成对）
//   · 未聚焦且主按钮：brls/button/primary_enabled_text（强调底上的字）
//   · 其他：brls/text
// 主题切换时下一帧自动更新，不依赖 onFocusGained 的一次性赋值。
// 弹窗右上角 40dp 圆形关闭按钮（距边缘 16dp）。
class CloseCircle : public Box
{
  public:
    explicit CloseCircle(std::function<void()> on_click)
        : on_click_(std::move(on_click))
    {
        this->setFocusable(true);
        this->setHideHighlight(true);
        this->setWidth(44.0f);
        this->setHeight(44.0f);
        this->registerAction("hints/ok"_i18n, BUTTON_A, [this](View*) {
            if (on_click_) on_click_();
            return true;
        }, true);
        this->addGestureRecognizer(new TapGestureRecognizer(this));
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height,
              Style style, FrameContext* ctx) override
    {
        const bool focused = isFocused();
        const bool hovered = Application::getInputType() == InputType::MOUSE &&
                             Application::getHoveredView() == this;
        const float cx = x + width * 0.5f;
        const float cy = y + height * 0.5f;
        const float r = width * 0.5f;
        nvgBeginPath(vg);
        nvgCircle(vg, cx, cy, r);
        nvgFillColor(vg, nvgRGBA(255, 255, 255, focused ? 28 : (hovered ? 20 : 12)));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, cx, cy, r - 0.75f);
        nvgStrokeColor(vg, focused ? themeColorOr("brls/highlight/color1", nvgRGB(111, 199, 255))
                                   : themeColorOr("brls/header/border", nvgRGB(80, 90, 100)));
        nvgStrokeWidth(vg, focused ? 2.0f : 1.0f);
        nvgStroke(vg);
        const float d = 6.5f;
        nvgBeginPath(vg);
        nvgMoveTo(vg, cx - d, cy - d);
        nvgLineTo(vg, cx + d, cy + d);
        nvgMoveTo(vg, cx + d, cy - d);
        nvgLineTo(vg, cx - d, cy + d);
        nvgStrokeColor(vg, themeColorOr("brls/text", nvgRGB(235, 240, 245)));
        nvgStrokeWidth(vg, 2.0f);
        nvgStroke(vg);
        Box::draw(vg, x, y, width, height, style, ctx);
    }

  private:
    std::function<void()> on_click_;
};

class KeyboardKey : public Box
{
  public:
    KeyboardKey(std::string text, bool primary, bool debugFocus)
        : text_(std::move(text)), primary_(primary), debugFocus_(debugFocus)
    {
    }

    void setKeyLabel(Label* label)
    {
        label_ = label;
    }

    void setKeyText(const std::string& text)
    {
        text_ = text;
        if (label_)
            label_->setText(text);
    }

    void setKeyEnabled(bool enabled)
    {
        enabled_ = enabled;
        this->setActionAvailable(BUTTON_A, enabled);
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height,
              Style style, FrameContext* ctx) override
    {
        const bool hovered = Application::getInputType() == InputType::MOUSE &&
                             Application::getHoveredView() == this;
        if (label_)
        {
            if (!enabled_)
            {
                NVGcolor c = themeColorOr("brls/text_disabled", nvgRGB(140, 146, 156));
                c.a = 0.55f;
                label_->setTextColor(c);
            }
            else if (isFocused())
                label_->setTextColor(themeColorOr("brls/highlight/text", nvgRGB(255, 255, 255)));
            else if (hovered)
                label_->setTextColor(themeColorOr("brls/highlight/color1", nvgRGB(111, 199, 255)));
            else if (primary_)
                label_->setTextColor(themeColorOr("brls/button/primary_enabled_text", nvgRGB(255, 255, 255)));
            else
                label_->setTextColor(themeColorOr("brls/text", nvgRGB(255, 255, 255)));
        }

        const bool rect_changed = std::fabs(x - lastFocusX_) > 0.5f ||
                                  std::fabs(y - lastFocusY_) > 0.5f ||
                                  std::fabs(width - lastFocusW_) > 0.5f ||
                                  std::fabs(height - lastFocusH_) > 0.5f;
        if (debugFocus_ && isFocused() && (!focusLogged_ || rect_changed))
        {
            focusLogged_ = true;
            lastFocusX_ = x;
            lastFocusY_ = y;
            lastFocusW_ = width;
            lastFocusH_ = height;
            Logger::info("软键盘焦点键: {} x={:.0f} y={:.0f} w={:.0f} h={:.0f}",
                         text_, x, y, width, height);
        }
        else if (!isFocused())
        {
            focusLogged_ = false;
        }
        if (debugFocus_ && hovered && !hoverLogged_)
        {
            hoverLogged_ = true;
            Logger::info("软键盘悬停键: {} x={:.0f} y={:.0f} w={:.0f} h={:.0f}",
                         text_, x, y, width, height);
        }
        else if (!hovered)
        {
            hoverLogged_ = false;
        }

        if (!enabled_)
        {
            // 禁用键（如无匹配时的「查看结果」）：覆盖禁用底色。
            NVGcolor fill = themeColorOr(
                primary_ ? "brls/button/primary_disabled_background"
                         : "brls/button/default_disabled_background",
                nvgRGBA(42, 52, 63, 255));
            nvgBeginPath(vg);
            nvgRoundedRect(vg, x, y, width, height, 8.0f);
            nvgFillColor(vg, fill);
            nvgFill(vg);
        }

        Box::draw(vg, x, y, width, height, style, ctx);
        if (hovered && !isFocused() && enabled_)
        {
            // 鼠标悬停 1.5dp 强调色描边（不改变焦点）。
            NVGcolor accent = themeColorOr("brls/highlight/color1", nvgRGB(111, 199, 255));
            nvgBeginPath(vg);
            nvgRoundedRect(vg, x + 0.75f, y + 0.75f, width - 1.5f, height - 1.5f, 8.0f);
            nvgStrokeColor(vg, accent);
            nvgStrokeWidth(vg, 1.5f);
            nvgStroke(vg);
        }
    }

  private:
    std::string text_;
    bool primary_ = false;
    bool debugFocus_ = false;
    bool focusLogged_ = false;
    bool hoverLogged_ = false;
    float lastFocusX_ = -1.0f;
    float lastFocusY_ = -1.0f;
    float lastFocusW_ = -1.0f;
    float lastFocusH_ = -1.0f;
    bool enabled_ = true;
    Label* label_ = nullptr;
};

} // namespace

    const std::string editTextDialogXML = R"xml(
    <brls:Box
        id="brls/container"
        width="100%"
        height="100%"
        axis="column"
        justifyContent="flexStart"
        alignItems="center"
        focusable="false"
        hideHighlight="true">

        <brls:Box
            id="brls/dialog/top_area"
            width="100%"
            height="auto"
            axis="column"
            alignItems="center"
            paddingTop="24"
            paddingLeft="48"
            paddingRight="48"
            focusable="false"
            hideHighlight="true">

            <brls:Box
                id="brls/dialog/applet"
                width="100%"
                height="auto"
                cornerRadius="18"
                borderThickness="1"
                borderColor="@theme/brls/header/border"
                backgroundColor="@theme/brls/dialog/background"
                axis="column"
                alignItems="center"
                paddingTop="12"
                paddingBottom="10"
                paddingLeft="20"
                paddingRight="20"
                focusable="false"
                hideHighlight="true">

                <brls:Box
                    id="brls/dialog/header_row"
                    width="100%"
                    height="44"
                    axis="row"
                    alignItems="center"
                    focusable="false"
                    hideHighlight="true">

                    <brls:Label
                        id="brls/dialog/header"
                        grow="1"
                        width="0"
                        horizontalAlign="left"
                        fontSize="24"
                        textColor="@theme/brls/text"/>
                </brls:Box>

                <brls:Box
                    id="brls/dialog/input"
                    width="100%"
                    height="64"
                    axis="row"
                    alignItems="center"
                    cornerRadius="12"
                    borderThickness="1"
                    borderColor="@theme/brls/header/border"
                    backgroundColor="@theme/brls/sidebar/background"
                    marginTop="6"
                    paddingLeft="20"
                    paddingRight="16">

                    <brls:Label
                        id="brls/dialog/label"
                        grow="1"
                        width="auto"
                        height="auto"
                        cursor="-1"
                        minHeight="40"
                        fontSize="24"
                        autoAnimate="false"
                        verticalAlign="center"/>

                    <brls:Label
                        id="brls/dialog/count"
                        width="64"
                        horizontalAlign="right"
                        fontSize="14"
                        textColor="@theme/brls/header/subtitle"
                        marginLeft="12"/>
                </brls:Box>

                <brls:Box
                    id="brls/dialog/status"
                    width="100%"
                    height="34"
                    axis="row"
                    alignItems="center"
                    marginTop="4"
                    paddingLeft="4"
                    paddingRight="4"
                    focusable="false"
                    hideHighlight="true">

                    <brls:Label
                        id="brls/dialog/status_count"
                        width="auto"
                        horizontalAlign="left"
                        fontSize="14"
                        textColor="@theme/brls/highlight/color1"
                        marginRight="10"
                        singleLine="true"/>

                    <brls:Label
                        id="brls/dialog/status_title"
                        grow="1"
                        width="0"
                        horizontalAlign="left"
                        fontSize="14"
                        textColor="@theme/brls/text"
                        singleLine="true"/>
                </brls:Box>
            </brls:Box>
        </brls:Box>

        <brls:Box
            id="brls/dialog/spacer"
            width="100%"
            height="auto"
            grow="1"
            focusable="false"
            hideHighlight="true"/>

        <brls:Box
            id="brls/dialog/keyboard_panel"
            width="100%"
            height="376"
            axis="column"
            alignItems="center"
            focusable="false"
            hideHighlight="true">

            <brls:Box
                width="100%"
                height="1"
                backgroundColor="@theme/brls/sidebar/separator"
                focusable="false"
                hideHighlight="true"/>

            <brls:Box
                id="brls/dialog/keyboard"
                width="100%"
                axis="column"
                alignItems="center"
                marginTop="8"/>

            <brls:Hints
                allowAButtonTouch="true"
                forceShown="true"
                addBaseAction="false"
                width="auto"
                height="36"
                marginTop="4"
                marginBottom="8"/>
        </brls:Box>
    </brls:Box>
    )xml";

    EditTextDialog::EditTextDialog()
    {
        this->inflateFromXMLString(editTextDialogXML);

        // 输入区卡片右上角 44×44 关闭按钮（与标题同一行）。
        if (headerRow)
        {
            auto* close = new CloseCircle([this]() { this->requestCancel(); });
            headerRow->addView(close);
        }

        // 根布局子项顺序：输入区 / 弹性间隔 / 键盘面板。
        // 默认焦点固定落在键盘字母区（g），不因标题栏加入关闭按钮而漂移。
        this->setDefaultFocusedIndex(2);

        // 初始按当前逻辑屏高设置底部键盘面板高度；窗口大小变化时再重排。
        if (keyboardPanel)
        {
            const float h = Application::contentHeight > 0.0f
                                ? Application::contentHeight : 720.0f;
            keyboardPanel->setHeight(keyboardLayoutHeight(h));
        }

        this->buildKeyboard();

        // Muvik 补丁：进入文本输入态，全局键盘快捷键让路给文本编辑。
        Application::pushTextInput();
        textInputCaptured = true;

        // 提交完成 (手柄 START 键 / ☰ / 键盘 Enter)
        this->registerAction(
            "hints/submit"_i18n, BUTTON_START, [this](...)
            {
                this->requestSubmit();
                return true; }, false);
        this->registerAction(
            { BRLS_KBD_KEY_ENTER }, [this](...)
            {
                this->requestSubmit();
                return true;
            });
        this->registerAction(
            { BRLS_KBD_KEY_KP_ENTER }, [this](...)
            {
                this->requestSubmit();
                return true;
            });

        // 取消退出 (手柄 B 键 / 键盘 Esc)
        this->registerAction(
            "hints/back"_i18n, BUTTON_B, [this](...)
            {
                this->requestCancel();
                return true; });
        this->registerAction(
            { BRLS_KBD_KEY_ESCAPE }, [this](...)
            {
                this->requestCancel();
                return true;
            });

        // 物理键盘光标移动 / 首尾跳转（文本输入态由对话框自己处理）
        this->registerAction({ BRLS_KBD_KEY_LEFT }, [this](...)
            {
                this->cursorMoveEvent.fire(-1);
                return true;
            }, true);
        this->registerAction({ BRLS_KBD_KEY_RIGHT }, [this](...)
            {
                this->cursorMoveEvent.fire(1);
                return true;
            }, true);
        this->registerAction({ BRLS_KBD_KEY_HOME }, [this](...)
            {
                this->cursorMoveEvent.fire(-100000);
                return true;
            });
        this->registerAction({ BRLS_KBD_KEY_END }, [this](...)
            {
                this->cursorMoveEvent.fire(100000);
                return true;
            });

        // 快捷退格 (手柄 X 键)
        this->registerAction("hints/delete"_i18n, BUTTON_X, [this](...)
            {
                this->backspaceEvent.fire();
                return true; }, false, true);

        // 快捷空格 (手柄 Y 键)
        this->registerAction("空格", BUTTON_Y, [this](...)
            {
                this->insertTextEvent.fire(" ");
                return true; }, true, true);

        // 光标左移 (手柄 LB 键)
        this->registerAction("光标←", BUTTON_LB, [this](...)
            {
                this->cursorMoveEvent.fire(-1);
                return true; }, true, true);

        // 光标右移 (手柄 RB 键)
        this->registerAction("光标→", BUTTON_RB, [this](...)
            {
                this->cursorMoveEvent.fire(1);
                return true; }, true, true);

        // register paste action
        int pasteKey = BRLS_KBD_MODIFIER_CTRL;
#ifdef __APPLE__
        pasteKey = BRLS_KBD_MODIFIER_META;
#endif
        this->registerAction({ BRLS_KBD_KEY_V, pasteKey }, [this](...)
        {
            this->clipboardEvent.fire(Application::getPlatform()->pasteFromClipboard());
            return true;
        });

        // register delete action
        this->registerAction({ BRLS_KBD_KEY_DELETE }, [this](...)
        {
            // This is to ensure that the delete operation of the PSV ime will not be ignored
            this->backspaceEvent.fire();
            return true;
        }, true);
        this->registerAction({ BRLS_KBD_KEY_BACKSPACE }, [this](...)
        {
            this->backspaceEvent.fire();
            return true;
        }, true);

        this->registerAction("hints/delete"_i18n, BUTTON_BACK, [this](...)
            {
                this->backspaceEvent.fire();
                return true; }, true, true);

#if defined(__PSV__) and !defined(BOREALIS_USE_GXM)
        // After turning off the on-screen keyboard, tap on the input area to reopen
        this->addGestureRecognizer(new brls::TapGestureRecognizer([](brls::TapGestureStatus status, brls::Sound*) {
            if (status.state == brls::GestureState::END) {
                auto* videoContext = (SDLVideoContext*)Application::getPlatform()->getVideoContext();
                if (!SDL_IsScreenKeyboardShown(videoContext->getSDLWindow()))
                {
                    SDL_StopTextInput();
                    SDL_StartTextInput();
                }
                Application::setInputType(InputType::GAMEPAD);
            }
        }));
        // Force to set to gamepad mode to avoid missing the `Enter` keyboard event
        Application::setInputType(InputType::GAMEPAD);
#endif

        this->init = true;
    }

    EditTextDialog::~EditTextDialog()
    {
        this->releaseTextInput();
    }

    void EditTextDialog::releaseTextInput()
    {
        if (!textInputCaptured) return;
        textInputCaptured = false;
        Application::popTextInput();
    }

    void EditTextDialog::requestSubmit()
    {
        if (closing || !submit_enabled_) return;
        closing = true;
        releaseTextInput();
        Application::popActivity(EDIT_TEXT_DIALOG_POP_ANIMATION, [this]() {
            this->summitEvent.fire();
        });
    }

    void EditTextDialog::requestCancel()
    {
        if (closing) return;
        closing = true;
        releaseTextInput();
        Application::popActivity(EDIT_TEXT_DIALOG_POP_ANIMATION, [this]() {
            this->cancelEvent.fire();
        });
    }

    void EditTextDialog::buildKeyboard()
    {
        if (!this->keyboardBox) return;
        this->keyboardBox->clearViews();

        const float screenW = Application::contentWidth > 0.0f
                                  ? Application::contentWidth : 1280.0f;
        const float screenH = Application::contentHeight > 0.0f
                                  ? Application::contentHeight : 720.0f;
        const float rowH = keyboard_layout::keyRowHeight(screenH);
        const float rowGap = keyboard_layout::kRowGap;
        const float keyGap = std::clamp(screenW * 0.0065f, 6.0f, 10.0f);
        const float sidePad = std::clamp(screenW * 0.025f, 16.0f, 32.0f);
        const float rowInnerW = std::max(320.0f, screenW - sidePad * 2.0f);
        const float keyFont = std::clamp(rowH * 0.30f, 16.0f, 20.0f);

        auto makeKey = [&](const std::string& text, float width, bool primary,
                           std::function<void()> cb) -> KeyboardKey* {
            auto* key = new KeyboardKey(text, primary, debugKeyFocus);
            key->setFocusable(true);
            key->setWidth(width);
            key->setHeight(rowH);
            key->setMarginLeft(keyGap * 0.5f);
            key->setMarginRight(keyGap * 0.5f);
            key->setCornerRadius(8.0f);
            key->setJustifyContent(JustifyContent::CENTER);
            key->setAlignItems(AlignItems::CENTER);
            key->setBackgroundColor(Application::getTheme().getColor("brls/sidebar/separator"));

            auto* lbl = new Label();
            lbl->setText(text);
            lbl->setFontSize(keyFont);
            lbl->setTextColor(Application::getTheme().getColor("brls/text"));
            lbl->setHorizontalAlign(HorizontalAlign::CENTER);
            lbl->setVerticalAlign(VerticalAlign::CENTER);
            key->setKeyLabel(lbl);
            key->addView(lbl);

            key->registerAction("hints/type"_i18n, BUTTON_A, [cb](View*) {
                if (cb) cb();
                return true;
            }, false, false, SOUND_CLICK);
            // Muvik 补丁：屏幕键盘的按键是普通 Box，必须挂 TapGestureRecognizer
            // 才能被鼠标/触摸点击（原来只能用手柄 A 键操作）。
            key->addGestureRecognizer(new TapGestureRecognizer(key));
            return key;
        };

        std::vector<std::vector<std::string>> layout;
        if (keyboardMode == 0) {
            layout = {
                { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", ".", "/" },
                { "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", ":", "_" },
                { "a", "s", "d", "f", "g", "h", "j", "k", "l", "@", "?", "&" },
                { "Shift", "z", "x", "c", "v", "b", "n", "m", ",", "=", "退格" },
                { "符号", "空格", "清空", "完成" }
            };
        } else if (keyboardMode == 1) {
            layout = {
                { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", ".", "/" },
                { "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", ":", "_" },
                { "A", "S", "D", "F", "G", "H", "J", "K", "L", "@", "?", "&" },
                { "小写", "Z", "X", "C", "V", "B", "N", "M", ",", "=", "退格" },
                { "符号", "空格", "清空", "完成" }
            };
        } else {
            layout = {
                { "!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "+", "~", "\\" },
                { "[", "]", "{", "}", "<", ">", ";", "'", "\"", "|", "?", "/" },
                { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "_" },
                { "字母", "http://", "https://", ".com", ".cn", "退格" },
                { "字母", "空格", "清空", "完成" }
            };
        }

        auto weightOf = [](const std::string& k) -> float {
            if (k == "Shift" || k == "小写" || k == "退格") return 1.5f;
            if (k == "符号" || k == "字母") return 1.4f;
            if (k == "空格") return 5.2f;
            if (k == "清空") return 1.5f;
            if (k == "完成") return 2.0f;
            if (k == "http://") return 1.8f;
            if (k == "https://") return 2.0f;
            if (k == ".com") return 1.3f;
            if (k == ".cn") return 1.2f;
            return 1.0f;
        };

        for (size_t r = 0; r < layout.size(); r++) {
            auto* rowBox = new Box();
            rowBox->setAxis(Axis::ROW);
            rowBox->setJustifyContent(JustifyContent::CENTER);
            rowBox->setAlignItems(AlignItems::CENTER);
            rowBox->setWidthPercentage(100.0f);
            rowBox->setHeight(rowH);
            if (r + 1 < layout.size())
                rowBox->setMarginBottom(rowGap);

            float totalWeight = 0.0f;
            for (const auto& k : layout[r]) totalWeight += weightOf(k);
            const float usable = std::max(120.0f,
                rowInnerW - keyGap * static_cast<float>(layout[r].size()));
            const float unit = usable / std::max(0.01f, totalWeight);

            for (size_t c = 0; c < layout[r].size(); c++) {
                const std::string& keyStr = layout[r][c];
                float w = unit * weightOf(keyStr);
                std::function<void()> onClick;

                if (keyStr == "Shift") {
                    onClick = [this]() {
                        this->keyboardMode = 1;
                        this->buildKeyboard();
                    };
                } else if (keyStr == "小写") {
                    onClick = [this]() {
                        this->keyboardMode = 0;
                        this->buildKeyboard();
                    };
                } else if (keyStr == "符号") {
                    onClick = [this]() {
                        this->keyboardMode = 2;
                        this->buildKeyboard();
                    };
                } else if (keyStr == "字母") {
                    onClick = [this]() {
                        this->keyboardMode = 0;
                        this->buildKeyboard();
                    };
                } else if (keyStr == "退格") {
                    onClick = [this]() {
                        this->backspaceEvent.fire();
                    };
                } else if (keyStr == "空格") {
                    onClick = [this]() {
                        this->insertTextEvent.fire(" ");
                    };
                } else if (keyStr == "清空") {
                    onClick = [this]() {
                        this->clearEvent.fire();
                    };
                } else if (keyStr == "完成") {
                    onClick = [this]() {
                        this->requestSubmit();
                    };
                } else if (keyStr == "http://") {
                    onClick = [this]() { this->insertTextEvent.fire("http://"); };
                } else if (keyStr == "https://") {
                    onClick = [this]() { this->insertTextEvent.fire("https://"); };
                } else if (keyStr == ".com") {
                    onClick = [this]() { this->insertTextEvent.fire(".com"); };
                } else if (keyStr == ".cn") {
                    onClick = [this]() { this->insertTextEvent.fire(".cn"); };
                } else {
                    std::string s = keyStr;
                    onClick = [this, s]() {
                        this->insertTextEvent.fire(s);
                    };
                }

                const bool primary = (keyStr == "完成");
                const std::string label = primary ? submit_label_ : keyStr;
                KeyboardKey* k = makeKey(label, w, primary, onClick);
                if (primary) {
                    k->setBackgroundColor(Application::getTheme().getColor("brls/button/primary_enabled_background"));
                    submit_key_ = k;
                }
                rowBox->addView(k);
            }

            if (r == 2) {
                rowBox->setDefaultFocusedIndex(4);
            }
            this->keyboardBox->addView(rowBox);
        }

        this->keyboardBox->setHeight(keyboard_layout::keyboardHeight(screenH));
        this->keyboardBox->setDefaultFocusedIndex(2);
    }

    void EditTextDialog::setKeyboardMode(int mode)
    {
        if (mode < 0 || mode > 2) return;
        if (keyboardMode == mode) return;
        keyboardMode = mode;
        this->buildKeyboard();
    }

    void EditTextDialog::setDebugKeyFocus(bool enabled)
    {
        if (debugKeyFocus == enabled) return;
        debugKeyFocus = enabled;
        // 构造函数已按默认开关建过键盘；这里按新开关重建，让按键实例
        // 带着调试标记绘制焦点矩形。
        if (init) this->buildKeyboard();
    }

    void EditTextDialog::open()
    {
        Application::pushActivity(new Activity(this));
        if (this->getDefaultFocus()) {
            Application::giveFocus(this->getDefaultFocus());
        }
    }

    void EditTextDialog::setText(const std::string& value)
    {
        this->content = value;
        this->updateUI();
    }

    void EditTextDialog::setHeaderText(const std::string& value)
    {
        this->header->setText(value);
    }

    void EditTextDialog::setHintText(const std::string& value)
    {
        if (value.empty())
        {
            this->hint = "hints/input"_i18n;
        }
        else
        {
            this->hint = value;
        }
        this->updateUI();
    }

    void EditTextDialog::setCountText(const std::string& value)
    {
        this->count->setText(value);
    }

    void EditTextDialog::setStatusText(const std::string& value)
    {
        if (this->status_count)
            this->status_count->setText(value);
        if (this->status_title)
            this->status_title->setText("");
    }

    void EditTextDialog::setSearchStatus(const std::string& countText, const std::string& titleText)
    {
        if (this->status_count)
            this->status_count->setText(countText);
        if (this->status_title)
            this->status_title->setText(titleText);
    }

    void EditTextDialog::setSubmitLabel(const std::string& label)
    {
        if (label.empty()) return;
        const bool changed = (label != submit_label_);
        submit_label_ = label;
        if (changed && submit_key_)
            static_cast<KeyboardKey*>(submit_key_)->setKeyText(label);
        // 底部 Start 提示与主按钮措辞一致（「查看结果（1）」→「查看结果」）。
        std::string hint = label;
        const size_t paren = hint.find("（");
        if (paren != std::string::npos) hint = hint.substr(0, paren);
        this->updateActionHint(BUTTON_START, hint);
    }

    void EditTextDialog::setSubmitEnabled(bool enabled)
    {
        if (submit_enabled_ == enabled) return;
        submit_enabled_ = enabled;
        if (submit_key_)
            static_cast<KeyboardKey*>(submit_key_)->setKeyEnabled(enabled);
    }

    void EditTextDialog::startDockAnimation()
    {
        slide_started_ = true;
        slide_reduced_ = reducedMotion_;
        slide_duration_ms_ = keyboard_layout::slideMs(slide_reduced_);
        if (slide_duration_ms_ <= 0.0f)
        {
            slide_progress_ = 1.0f;
            slide_animating_ = false;
        }
        else
        {
            slide_progress_ = 0.0f;
            slide_animating_ = true;
            slide_t0_ = std::chrono::steady_clock::now();
        }
    }

    void EditTextDialog::willAppear(bool resetState)
    {
        Box::willAppear(resetState);
        if (!slide_started_)
            startDockAnimation();
    }

    void EditTextDialog::onWindowSizeChanged()
    {
        Box::onWindowSizeChanged();
        if (keyboardPanel)
        {
            const float h = Application::contentHeight > 0.0f
                                ? Application::contentHeight : 720.0f;
            keyboardPanel->setHeight(keyboardLayoutHeight(h));
        }
        if (init)
            this->buildKeyboard();
        last_layout_sig_.clear();
    }

    void EditTextDialog::logLayoutIfSettled(float width, float height)
    {
        if (slide_progress_ < 0.999f || !inputCard || !inputBox || !keyboardPanel)
            return;
        auto rectOf = [](View* v) -> keyboard_layout::Rect {
            if (!v) return {};
            const Rect f = v->getFrame();
            return { f.origin.x, f.origin.y, f.size.width, f.size.height };
        };
        const keyboard_layout::Rect card = rectOf(inputCard);
        const keyboard_layout::Rect box = rectOf(inputBox);
        const keyboard_layout::Rect panel = rectOf(keyboardPanel);
        const float keyGap = std::clamp(width * 0.0065f, 6.0f, 10.0f);
        const float rowH = keyboard_layout::keyRowHeight(height);
        const float animMs = keyboard_layout::slideMs(slide_reduced_);
        const std::string sig = fmt::format(
            "{:.1f}x{:.1f}|{:.1f},{:.1f},{:.1f},{:.1f}|{:.1f},{:.1f},{:.1f},{:.1f}|{:.1f},{:.1f},{:.1f},{:.1f}",
            width, height, card.x, card.y, card.w, card.h,
            box.x, box.y, box.w, box.h, panel.x, panel.y, panel.w, panel.h);
        if (sig == last_layout_sig_)
            return;
        last_layout_sig_ = sig;
        Logger::info(
            "软键盘布局: 屏幕={:.1f}x{:.1f} 输入区=x{:.1f} y{:.1f} w{:.1f} h{:.1f} 输入框=x{:.1f} y{:.1f} w{:.1f} h{:.1f} 键盘面板=x{:.1f} y{:.1f} w{:.1f} h{:.1f} 底部={:.1f} 键高={:.1f} 键距={:.1f} 动画={:.0f}ms",
            width, height,
            card.x, card.y, card.w, card.h,
            box.x, box.y, box.w, box.h,
            panel.x, panel.y, panel.w, panel.h,
            panel.y + panel.h, rowH, keyGap, animMs);
    }

    void EditTextDialog::draw(NVGcontext* vg, float x, float y, float width, float height,
                              Style style, FrameContext* ctx)
    {
        const float dockH = keyboard_layout::dockHeight(height);
        if (slide_animating_)
        {
            const float elapsed = std::chrono::duration<float, std::milli>(
                std::chrono::steady_clock::now() - slide_t0_).count();
            const float t = slide_duration_ms_ > 0.0f
                                ? std::clamp(elapsed / slide_duration_ms_, 0.0f, 1.0f)
                                : 1.0f;
            slide_progress_ = keyboard_layout::easeOut(t);
            if (t >= 1.0f)
            {
                slide_progress_ = 1.0f;
                slide_animating_ = false;
            }
        }
        const float p = std::clamp(slide_progress_, 0.0f, 1.0f);
        const float panelOffset = (1.0f - p) * dockH;

        if (keyboardPanel)
            keyboardPanel->setTranslationY(panelOffset);
        if (topArea)
            topArea->setTranslationY(-(1.0f - p) * 12.0f);

        // 轻微压暗底层页面：保留上下文而不是整屏遮死。
        NVGcolor scrim = themeColorOr("brls/backdrop", nvgRGBA(0, 0, 0, 190));
        scrim.a = 0.38f * p;
        nvgBeginPath(vg);
        nvgRect(vg, x, y, width, height);
        nvgFillColor(vg, scrim);
        nvgFill(vg);

        // 底部键盘面板：通栏贴底，顶部 20dp 圆角，上方一层柔和阴影。
        const float panelY = y + height - dockH + panelOffset;
        if (panelY > y)
        {
            const float shadowH = std::min(20.0f, panelY - y);
            NVGpaint shadow = nvgLinearGradient(vg, 0.0f, panelY - shadowH, 0.0f, panelY,
                                                nvgRGBA(0, 0, 0, 0), nvgRGBA(0, 0, 0, 90));
            nvgBeginPath(vg);
            nvgRect(vg, x, panelY - shadowH, width, shadowH);
            nvgFillPaint(vg, shadow);
            nvgFill(vg);
        }
        const NVGcolor panelBg = themeColorOr("brls/dialog/background", nvgRGB(26, 36, 48));
        nvgBeginPath(vg);
        nvgRoundedRectVarying(vg, x, panelY, width, dockH,
                              keyboard_layout::kTopRadius, keyboard_layout::kTopRadius, 0.0f, 0.0f);
        nvgFillColor(vg, panelBg);
        nvgFill(vg);

        Box::draw(vg, x, y, width, height, style, ctx);
        if (!slide_animating_)
            logLayoutIfSettled(width, height);
    }

    bool EditTextDialog::isTranslucent()
    {
        return EDIT_TEXT_DIALOG_BACKGROUND_TRANSLUCENT;
    }

    void EditTextDialog::onLayout()
    {
        if (!init)
            return;
        this->layoutEvent.fire(Point { this->label->getX(),
            this->label->getY() + this->label->getHeight() });
    }

    Event<Point>* EditTextDialog::getLayoutEvent()
    {
        return &this->layoutEvent;
    }

    Event<>* EditTextDialog::getBackspaceEvent()
    {
        return &this->backspaceEvent;
    }

    Event<>* EditTextDialog::getCancelEvent()
    {
        return &this->cancelEvent;
    }

    Event<>* EditTextDialog::getSubmitEvent()
    {
        return &this->summitEvent;
    }

    Event<std::string>* EditTextDialog::getClipboardEvent()
    {
        return &this->clipboardEvent;
    }

    Event<std::string>* EditTextDialog::getInsertTextEvent()
    {
        return &this->insertTextEvent;
    }

    Event<>* EditTextDialog::getClearEvent()
    {
        return &this->clearEvent;
    }

    Event<int>* EditTextDialog::getCursorMoveEvent()
    {
        return &this->cursorMoveEvent;
    }

    void EditTextDialog::updateUI()
    {
        if (content.empty())
        {
            label->setTextColor(Application::getTheme().getColor("brls/text_disabled"));
            label->setText(hint);
            label->setCursor((int)CursorPosition::START);
        }
        else
        {
            label->setTextColor(Application::getTheme().getColor("brls/text"));
            label->setText(content);
        }
    }

    void EditTextDialog::setCursor(int cursor) {
        label->setCursor(cursor);
    }
}
