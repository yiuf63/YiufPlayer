#include <borealis/views/edit_text_dialog.hpp>
#include <borealis/views/keyboard_layout.hpp>
#include <borealis/core/i18n.hpp>
#include <borealis/core/touch/tap_gesture.hpp>
#include <borealis/core/application.hpp>
#include <borealis/core/logger.hpp>
#include <borealis/core/theme.hpp>
#include <borealis/core/notification_manager.hpp>
#include <borealis/views/applet_frame.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <cstring>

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
// 读取主题键；旧主题缺少 `muvik/keyboard/*` 时给出安全兜底，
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

NVGcolor mixColor(NVGcolor c, float factor)
{
    c.r = std::clamp(c.r * factor, 0.0f, 1.0f);
    c.g = std::clamp(c.g * factor, 0.0f, 1.0f);
    c.b = std::clamp(c.b * factor, 0.0f, 1.0f);
    return c;
}

// 弹窗编辑条右上角圆形关闭按钮（尺寸由 EditTextDialog 按物理像素设置）。
class CloseCircle : public Box
{
  public:
    explicit CloseCircle(std::function<void()> on_click)
        : on_click_(std::move(on_click))
    {
        this->setFocusable(true);
        this->setHideHighlight(true);
        this->setWidth(36.0f);
        this->setHeight(36.0f);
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
        const float s = std::max(0.65f, width / 36.0f);

        NVGcolor fill = themeColorOr("muvik/keyboard/func_fill", nvgRGB(34, 49, 64));
        NVGcolor border = themeColorOr("muvik/keyboard/func_border", nvgRGB(53, 73, 91));
        NVGcolor fg = themeColorOr("muvik/keyboard/key_text", nvgRGB(232, 237, 242));
        if (focused)
        {
            fill = themeColorOr("muvik/keyboard/focus_fill", nvgRGB(60, 142, 187));
            border = themeColorOr("muvik/keyboard/focus_ring", nvgRGB(98, 199, 245));
            fg = themeColorOr("muvik/keyboard/focus_text", nvgRGB(255, 255, 255));
        }
        else if (hovered)
        {
            border = themeColorOr("muvik/keyboard/hover_border", nvgRGB(127, 169, 194));
        }
        nvgBeginPath(vg);
        nvgCircle(vg, cx, cy, r);
        nvgFillColor(vg, fill);
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, cx, cy, r - (focused ? 1.0f * s : 0.5f * s));
        nvgStrokeColor(vg, border);
        nvgStrokeWidth(vg, focused ? 2.0f * s : 1.0f * s);
        nvgStroke(vg);
        const float d = width * 0.18f;
        nvgBeginPath(vg);
        nvgMoveTo(vg, cx - d, cy - d);
        nvgLineTo(vg, cx + d, cy + d);
        nvgMoveTo(vg, cx + d, cy - d);
        nvgLineTo(vg, cx - d, cy + d);
        nvgStrokeColor(vg, fg);
        nvgStrokeWidth(vg, std::max(1.5f, width * 0.055f));
        nvgStroke(vg);
        Box::draw(vg, x, y, width, height, style, ctx);
    }

  private:
    std::function<void()> on_click_;
};

enum class KeyRole
{
    Normal,   // 字符 / 数字 / 空格
    Function, // Shift / 退格 / 符号 / 字母 / URL 快捷
    Primary,  // 完成 / 查看结果
    Clear,    // 清空（次级描边）
};

// 屏幕键盘按键：自绘主题角色色 + 统一蓝色焦点（#3C8EBB + 2px #8BD8FF）
// + 按下 0.97 缩放反馈；不使用纯白反色焦点。
class KeyboardKey : public Box
{
  public:
    KeyboardKey(std::string text, KeyRole role, bool debugFocus, float uiScale)
        : text_(std::move(text))
        , role_(role)
        , debugFocus_(debugFocus)
        , uiScale_(uiScale)
    {
        this->setHideHighlight(true);
        this->setHideHighlightBackground(true);
        this->setHideHighlightBorder(true);
        this->setFocusable(true);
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
        // 不可用按钮（空输入时的清空 / 无结果时的提交）不进入焦点导航。
        this->setFocusable(enabled);
    }

    bool isKeyEnabled() const { return enabled_; }
    void setDimmed(bool dimmed) { dimmed_ = dimmed; }
    void setKeyRadius(float radius) { radius_ = radius; }
    void setKeyFontSize(float fontSize) { font_size_ = fontSize; }
    void setKeyStrong(bool strong) { strong_ = strong; }
    void setPressed(bool pressed)
    {
        pressed_ = pressed;
        if (pressed)
            pressUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(110);
        else
            pressUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(110);
    }
    void triggerPress()
    {
        pressUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(110);
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height,
              Style style, FrameContext* ctx) override
    {
        const bool hovered = Application::getInputType() == InputType::MOUSE &&
                             Application::getHoveredView() == this;
        const bool focused = isFocused();
        const bool pressed = pressed_ || std::chrono::steady_clock::now() < pressUntil_;

        // 主题角色色
        NVGcolor fill = themeColorOr("muvik/keyboard/key_fill", nvgRGB(41, 57, 74));
        NVGcolor border = nvgRGB(0, 0, 0);
        NVGcolor fg = themeColorOr("muvik/keyboard/key_text", nvgRGB(232, 237, 242));
        bool hasBorder = false;
        float borderW = 1.0f * uiScale_;
        float ringW = 0.0f;

        if (!enabled_)
        {
            fill = themeColorOr(role_ == KeyRole::Primary
                                    ? "muvik/keyboard/primary_disabled_fill"
                                    : "muvik/keyboard/func_fill",
                                nvgRGB(24, 33, 43));
            border = themeColorOr("muvik/keyboard/primary_disabled_border", nvgRGB(83, 97, 113));
            fg = themeColorOr("muvik/keyboard/primary_disabled_text", nvgRGB(83, 97, 113));
            hasBorder = true;
        }
        else if (dimmed_)
        {
            // 文本焦点层：虚拟键盘整体降权（#243447），只有逻辑焦点键
            // 用 #2D9BCB 填充提示位置，不画 #62C7F5 焦点描边（避免双焦点）。
            if (role_ == KeyRole::Primary)
            {
                // 文本焦点层：提交键也随键盘整体降权（#243447），仅文字保留强调色。
                fill = themeColorOr("muvik/keyboard/dim_key", nvgRGB(36, 52, 71));
                fg = themeColorOr("muvik/keyboard/input_border", nvgRGB(98, 199, 245));
            }
            else if (focused)
            {
                fill = themeColorOr("muvik/keyboard/dim_key_focus", nvgRGB(45, 155, 203));
                fg = themeColorOr("muvik/keyboard/dim_key_text", nvgRGB(255, 255, 255));
            }
            else
            {
                fill = themeColorOr("muvik/keyboard/dim_key", nvgRGB(36, 52, 71));
                fg = themeColorOr("muvik/keyboard/text_muted", nvgRGB(158, 173, 188));
            }
        }
        else if (focused)
        {
            // 任意时刻只有一个组件使用 2px #62C7F5 焦点描边。
            if (role_ == KeyRole::Primary)
            {
                fill = themeColorOr("muvik/keyboard/primary_fill", nvgRGB(103, 188, 235));
                border = themeColorOr("muvik/keyboard/focus_ring", nvgRGB(98, 199, 245));
                fg = themeColorOr("muvik/keyboard/primary_text", nvgRGB(7, 19, 29));
                ringW = 2.0f * uiScale_;
            }
            else
            {
                fill = themeColorOr("muvik/keyboard/focus_fill", nvgRGB(39, 127, 168));
                border = themeColorOr("muvik/keyboard/focus_ring", nvgRGB(98, 199, 245));
                fg = themeColorOr("muvik/keyboard/focus_text", nvgRGB(255, 255, 255));
                ringW = 2.0f * uiScale_;
            }
        }
        else
        {
            switch (role_)
            {
                case KeyRole::Primary:
                    fill = themeColorOr("muvik/keyboard/primary_fill", nvgRGB(103, 188, 235));
                    fg = themeColorOr("muvik/keyboard/primary_text", nvgRGB(8, 32, 45));
                    if (pressed)
                        fill = themeColorOr("muvik/keyboard/primary_pressed", nvgRGB(62, 147, 196));
                    break;
                case KeyRole::Clear:
                    fill = themeColorOr("muvik/keyboard/clear_fill", nvgRGB(24, 35, 48));
                    border = themeColorOr("muvik/keyboard/clear_border", nvgRGB(53, 73, 91));
                    fg = themeColorOr("muvik/keyboard/clear_text", nvgRGB(232, 237, 242));
                    hasBorder = true;
                    break;
                case KeyRole::Function:
                    fill = themeColorOr("muvik/keyboard/func_fill", nvgRGB(34, 49, 64));
                    border = themeColorOr("muvik/keyboard/func_border", nvgRGB(53, 73, 91));
                    fg = themeColorOr("muvik/keyboard/key_text", nvgRGB(232, 237, 242));
                    hasBorder = true;
                    break;
                case KeyRole::Normal:
                default:
                    break;
            }
            if (hovered)
            {
                border = themeColorOr("muvik/keyboard/hover_border", nvgRGB(127, 169, 194));
                hasBorder = true;
                borderW = 1.5f * uiScale_;
                fill = mixColor(fill, 1.08f);
            }
            if (pressed)
                fill = mixColor(fill, 0.90f);
        }

        if (label_)
            label_->setTextColor(fg);

        const bool rect_changed = std::fabs(x - lastFocusX_) > 0.5f ||
                                  std::fabs(y - lastFocusY_) > 0.5f ||
                                  std::fabs(width - lastFocusW_) > 0.5f ||
                                  std::fabs(height - lastFocusH_) > 0.5f;
        if (debugFocus_ && focused && (!focusLogged_ || rect_changed))
        {
            focusLogged_ = true;
            lastFocusX_ = x;
            lastFocusY_ = y;
            lastFocusW_ = width;
            lastFocusH_ = height;
            Logger::info("软键盘焦点键: {} x={:.0f} y={:.0f} w={:.0f} h={:.0f}",
                         text_, x, y, width, height);
        }
        else if (!focused)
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

        // 按下 80–120ms 缩放至 0.97（围绕键中心）。
        const float scale = pressed ? 0.97f : 1.0f;
        if (pressed)
        {
            nvgSave(vg);
            nvgTranslate(vg, x + width * 0.5f, y + height * 0.5f);
            nvgScale(vg, scale, scale);
            nvgTranslate(vg, -(x + width * 0.5f), -(y + height * 0.5f));
        }

        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, radius_);
        nvgFillColor(vg, fill);
        nvgFill(vg);

        if (ringW > 0.0f)
        {
            nvgBeginPath(vg);
            nvgRoundedRect(vg, x + ringW * 0.5f, y + ringW * 0.5f,
                           width - ringW, height - ringW,
                           std::max(0.0f, radius_ - ringW * 0.5f));
            nvgStrokeColor(vg, border);
            nvgStrokeWidth(vg, ringW);
            nvgStroke(vg);
        }
        else if (hasBorder)
        {
            nvgBeginPath(vg);
            nvgRoundedRect(vg, x + borderW * 0.5f, y + borderW * 0.5f,
                           width - borderW, height - borderW,
                           std::max(0.0f, radius_ - borderW * 0.5f));
            nvgStrokeColor(vg, border);
            nvgStrokeWidth(vg, borderW);
            nvgStroke(vg);
        }

        Box::draw(vg, x, y, width, height, style, ctx);

        // 键帽文字：由键自身按实际字形边界水平/垂直居中绘制，
        // 不再依赖 Yoga 子 Label（后者没有约束宽高时会贴在键帽左上角）。
        if (!text_.empty())
        {
            nvgFontFaceId(vg, Application::getDefaultFont());
            nvgTextLetterSpacing(vg, 0.0f);
            nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
            nvgFillColor(vg, fg);
            float fs = font_size_;
            float b[4] = {0, 0, 0, 0};
            nvgFontSize(vg, fs);
            nvgTextBounds(vg, 0, 0, text_.c_str(), nullptr, b);
            const float maxW = width - 12.0f * uiScale_;
            const float tw = b[2] - b[0];
            if (tw > maxW && maxW > 1.0f && tw > 0.0f)
            {
                fs = std::max(9.0f * uiScale_, fs * maxW / tw);
            }
            // 主操作文字不再用 nvgFontDilate 模拟粗体（会像重复描字/糊成黑块）；
            // 缺少真实 Semibold 字体时保持常规字重，仅以字号/颜色区分。
            nvgFontSize(vg, fs);
            nvgText(vg, x + width * 0.5f, y + height * 0.5f + 0.5f * uiScale_,
                    text_.c_str(), nullptr);
            nvgFontDilate(vg, 0.0f);
        }

        if (pressed)
            nvgRestore(vg);
    }

  private:
    std::string text_;
    KeyRole role_ = KeyRole::Normal;
    bool debugFocus_ = false;
    bool focusLogged_ = false;
    bool hoverLogged_ = false;
    bool enabled_ = true;
    bool dimmed_ = false;
    bool pressed_ = false;
    std::chrono::steady_clock::time_point pressUntil_{};
    float uiScale_ = 1.0f;
    float radius_ = 9.0f;
    float font_size_ = 16.0f;
    bool strong_ = false;
    float lastFocusX_ = -1.0f;
    float lastFocusY_ = -1.0f;
    float lastFocusW_ = -1.0f;
    float lastFocusH_ = -1.0f;
    Label* label_ = nullptr;
};

} // namespace

    const std::string editTextDialogXML = R"xml(
    <brls:Box
        id="brls/container"
        width="100%"
        height="100%"
        focusable="false"
        hideHighlight="true">

        <brls:Box
            id="brls/dialog/applet"
            width="960"
            height="136"
            axis="column"
            justifyContent="flexStart"
            alignItems="stretch"
            focusable="false"
            hideHighlight="true">

            <brls:Box
                id="brls/dialog/header_row"
                width="100%"
                height="40"
                axis="row"
                alignItems="center"
                focusable="false"
                hideHighlight="true">

                <brls:Label
                    id="brls/dialog/header"
                    grow="1"
                    width="0"
                    horizontalAlign="left"
                    fontSize="20"
                    singleLine="true"
                    textColor="@theme/muvik/keyboard/text"/>
            </brls:Box>

            <brls:Box
                id="brls/dialog/input"
                width="100%"
                height="52"
                axis="row"
                alignItems="center"
                cornerRadius="10"
                borderThickness="1"
                borderColor="@theme/muvik/keyboard/input_border"
                backgroundColor="@theme/muvik/keyboard/input_bg"
                marginTop="2"
                paddingLeft="16"
                paddingRight="16">

                <brls:Label
                    id="brls/dialog/label"
                    grow="1"
                    width="0"
                    height="auto"
                    cursor="-1"
                    minHeight="28"
                    fontSize="22"
                    autoAnimate="false"
                    singleLine="true"
                    verticalAlign="center"
                    textColor="@theme/muvik/keyboard/text"/>

                <brls:Label
                    id="brls/dialog/count"
                    width="56"
                    horizontalAlign="right"
                    fontSize="14"
                    marginLeft="12"
                    singleLine="true"
                    textColor="@theme/muvik/keyboard/text_muted"/>
            </brls:Box>

            <brls:Box
                id="brls/dialog/status"
                width="100%"
                height="18"
                axis="row"
                alignItems="center"
                marginTop="4"
                focusable="false"
                hideHighlight="true">

                <brls:Label
                    id="brls/dialog/status_count"
                    width="auto"
                    horizontalAlign="left"
                    fontSize="17"
                    marginRight="12"
                    singleLine="true"
                    textColor="@theme/muvik/keyboard/status_success"/>

                <brls:Label
                    id="brls/dialog/status_title"
                    grow="1"
                    width="0"
                    horizontalAlign="left"
                    fontSize="15"
                    singleLine="true"
                    textColor="@theme/muvik/keyboard/text"/>
            </brls:Box>
        </brls:Box>

        <brls:Box
            id="brls/dialog/keyboard_panel"
            width="1232"
            height="332"
            axis="column"
            alignItems="center"
            focusable="false"
            hideHighlight="true">

            <brls:Box
                id="brls/dialog/keyboard"
                width="100%"
                axis="column"
                alignItems="center"/>

            <brls:Hints
                id="brls/dialog/hints"
                allowAButtonTouch="true"
                forceShown="true"
                addBaseAction="false"
                width="auto"
                height="28"
                alignItems="center"/>
        </brls:Box>
    </brls:Box>
    )xml";

    EditTextDialog::EditTextDialog()
    {
        this->inflateFromXMLString(editTextDialogXML);

        // 无搜索状态的非搜索输入（WebDAV/插件配置等）主按钮与底栏提示统一为「提交」；
        // 搜索场景由 VirtualKeyboard 的 statusProvider 改写为「完成 / 查看结果（N）」。
        submit_label_ = "hints/submit"_i18n;

        // 编辑条右上角圆形关闭按钮（与标题同一行）。
        if (headerRow)
        {
            auto* close = new CloseCircle([this]() { this->requestCancel(); });
            close_btn_ = close;
            headerRow->addView(close);
        }

        // 根布局子项顺序：悬浮编辑条 / 悬浮键盘外壳。
        // 默认焦点落在输入框（P0-1）：打开搜索后的第一反应是输入，
        // 键盘不默认高亮任何字母；手柄按 A 才进入键盘左上角。
        this->setDefaultFocusedIndex(0);
        if (inputCard)
            inputCard->setPositionType(PositionType::ABSOLUTE);
        if (keyboardPanel)
            keyboardPanel->setPositionType(PositionType::ABSOLUTE);

        inputFocused_ = true;
        metricsReady_ = true;
        this->applyMetrics();
        this->buildKeyboard();

        if (inputCard)
        {
            inputCard->setFocusable(true);
            inputCard->setHideHighlight(true);
            inputCard->registerAction("hints/ok"_i18n, BUTTON_A, [this](View*) {
                if (!inputFocused_)
                    return false;
                enterKeyboardFocus();
                return true;
            });
        }

        // 点击输入框 → 文本焦点（保留虚拟键盘但降权）；点击遮罩 → 关闭弹窗。
        this->addGestureRecognizer(new TapGestureRecognizer(
            [this](TapGestureStatus status, Sound*) {
                if (status.state != GestureState::END || closing) return;
                auto inside = [](View* v, Point p) -> bool {
                    if (!v || v->getVisibility() != Visibility::VISIBLE) return false;
                    Rect f = v->getFrame();
                    return p.x >= f.getMinX() && p.x <= f.getMaxX() &&
                           p.y >= f.getMinY() && p.y <= f.getMaxY();
                };
                if (inside(keyboardPanel, status.position)) return;
                if (inside(inputCard, status.position))
                {
                    // 鼠标点击输入框保留虚拟键盘，并把真实焦点交回输入框。
                    focusInputField();
                    return;
                }
                if (dismissPreservesText_)
                    this->requestDismiss();
                else
                    this->requestCancel();
            }));

        if (Application::getGlobalInputTypeChangeEvent() && !inputTypeSubscribed_)
        {
            inputTypeSubscribed_ = true;
            inputTypeSub_ = Application::getGlobalInputTypeChangeEvent()->subscribe(
                [this](InputType type) {
                    if (closing) return;
                    // 输入设备切换不强行改变当前焦点层：输入框仍是默认焦点，
                    // 只有实际焦点落在键帽上时才显示键盘焦点环。
                    (void)type;
                    syncFocusLayer();
                });
        }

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

        // 两段关闭（P0-1）：键盘焦点时第一段 B/Esc 返回输入框（键盘保留），
        // 焦点已在输入框时第二次 B/Esc 才关闭弹窗。
        auto stagedCancel = [this](...) {
            if (closing) return true;
            if (!inputFocused_)
            {
                focusInputField();
                return true;
            }
            this->requestCancel();
            return true;
        };
        this->registerAction("hints/back"_i18n, BUTTON_B, stagedCancel);
        this->registerAction({ BRLS_KBD_KEY_ESCAPE }, stagedCancel);

        // 物理键盘光标移动 / 首尾跳转（文本输入态由对话框自己处理）
        this->registerAction({ BRLS_KBD_KEY_LEFT }, [this](...)
            {
                notifyPhysicalTextInput();
                this->cursorMoveEvent.fire(-1);
                return true;
            }, true);
        this->registerAction({ BRLS_KBD_KEY_RIGHT }, [this](...)
            {
                notifyPhysicalTextInput();
                this->cursorMoveEvent.fire(1);
                return true;
            }, true);
        this->registerAction({ BRLS_KBD_KEY_HOME }, [this](...)
            {
                notifyPhysicalTextInput();
                this->cursorMoveEvent.fire(-100000);
                return true;
            });
        this->registerAction({ BRLS_KBD_KEY_END }, [this](...)
            {
                notifyPhysicalTextInput();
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
            notifyPhysicalTextInput();
            this->backspaceEvent.fire();
            return true;
        }, true);
        this->registerAction({ BRLS_KBD_KEY_BACKSPACE }, [this](...)
        {
            notifyPhysicalTextInput();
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
        if (inputTypeSubscribed_ && Application::getGlobalInputTypeChangeEvent())
        {
            Application::getGlobalInputTypeChangeEvent()->unsubscribe(inputTypeSub_);
            inputTypeSubscribed_ = false;
        }
        this->releaseTextInput();
        this->restoreFooter();
    }

    void EditTextDialog::releaseTextInput()
    {
        if (!textInputCaptured) return;
        textInputCaptured = false;
        Application::popTextInput();
    }

    void EditTextDialog::popNow(bool submit)
    {
        Application::popActivity(TransitionAnimation::NONE, [this, submit]() {
            if (submit)
                this->summitEvent.fire();
            else
                this->cancelEvent.fire();
        });
    }

    void EditTextDialog::requestSubmit()
    {
        if (closing || !submit_enabled_) return;
        closing = true;
        closeSubmit_ = true;
        releaseTextInput();
        if (reducedMotion_ || !init)
        {
            popNow(true);
            return;
        }
        closeAnimating_ = true;
        closeProgress_ = 1.0f;
        closeT0_ = std::chrono::steady_clock::now();
    }

    void EditTextDialog::requestCancel()
    {
        if (closing) return;
        closing = true;
        closeSubmit_ = false;
        releaseTextInput();
        if (reducedMotion_ || !init)
        {
            popNow(false);
            return;
        }
        closeAnimating_ = true;
        closeProgress_ = 1.0f;
        closeT0_ = std::chrono::steady_clock::now();
    }

    void EditTextDialog::requestDismiss()
    {
        if (closing) return;
        closing = true;
        closeSubmit_ = true;
        releaseTextInput();
        if (reducedMotion_ || !init)
        {
            popNow(true);
            return;
        }
        closeAnimating_ = true;
        closeProgress_ = 1.0f;
        closeT0_ = std::chrono::steady_clock::now();
    }

    void EditTextDialog::focusInputField()
    {
        if (closing) return;
        lastKeyboardFocus_ = nullptr;
        if (!inputFocused_)
            Logger::info("[keyboard] 焦点回到输入框，隐藏虚拟键焦点环");
        inputFocused_ = true;
        updateFocusAppearance();
        if (inputCard && !Application::isViewDead(inputCard))
            Application::giveFocus(inputCard);
    }

    void EditTextDialog::focusKeyboardKey(View* key)
    {
        if (closing || !key || Application::isViewDead(key)) return;
        if (inputFocused_)
            Logger::info("[keyboard] 焦点进入虚拟键盘，文本输入框降权");
        inputFocused_ = false;
        updateFocusAppearance();
        Application::giveFocus(key);
    }

    void EditTextDialog::enterKeyboardFocus()
    {
        if (closing) return;
        View* target = nullptr;
        if (!keyboardKeys_.empty() && !Application::isViewDead(keyboardKeys_.front()))
            target = keyboardKeys_.front();
        else if (keyboardBox)
            target = keyboardBox->getDefaultFocus();
        focusKeyboardKey(target);
    }

    void EditTextDialog::notifyPhysicalTextInput()
    {
        if (closing) return;
        if (!inputFocused_ || Application::getCurrentFocus() != inputCard)
            focusInputField();
    }

    void EditTextDialog::closeKeyboardToInput()
    {
        focusInputField();
    }

    void EditTextDialog::reopenKeyboard()
    {
        enterKeyboardFocus();
    }

    void EditTextDialog::syncFocusLayer()
    {
        if (closing || !inputCard) return;
        View* cur = Application::getCurrentFocus();
        const bool onInput = (cur == inputCard);
        if (onInput == inputFocused_) return;
        inputFocused_ = onInput;
        updateFocusAppearance();
    }

    void EditTextDialog::updateFocusAppearance()
    {
        if (!metricsReady_) return;
        const float s = uiScale_;
        if (inputBox)
        {
            const NVGcolor border = inputFocused_
                ? themeColorOr("muvik/keyboard/focus_ring", nvgRGB(0x62, 0xC7, 0xF2))
                : themeColorOr("muvik/keyboard/input_border_dim", nvgRGB(52, 72, 90));
            inputBox->setBorderColor(border);
            inputBox->setBorderThickness((inputFocused_ ? 2.0f : 1.0f) * s);
        }
        // 文本焦点层：键盘整体降权，且不默认高亮任何键帽。
        for (View* v : keyboardKeys_)
        {
            if (auto* key = dynamic_cast<KeyboardKey*>(v))
                key->setDimmed(inputFocused_);
        }
        if (keyboardPanel)
            keyboardPanel->setVisibility(Visibility::VISIBLE);
    }

    void EditTextDialog::buildKeyboard()
    {
        if (!this->keyboardBox) return;
        this->keyboardBox->clearViews();
        this->keyboardKeys_.clear();

        const keyboard_layout::Metrics& m = metrics_;
        const float ui = uiScale_;
        const float gap = m.key_gap * ui;
        const float keyH = m.key_h * ui;
        const float rowGap = m.row_gap * ui;
        const float radius = m.key_radius * ui;
        const float keyFont = m.key_font * ui;
        const float funcFont = m.func_font * ui;
        const float primaryW = keyboard_layout::primaryWidth(m) * ui;
        const bool url_kind = (inputKind_ == KeyboardInputKind::Url);

        struct KeySpec
        {
            std::string text;
            float units;
            KeyRole role;
        };

        std::vector<std::vector<KeySpec>> rows;
        std::vector<KeySpec> row5;
        if (keyboardMode == 2)
        {
            // 符号页每个符号只出现一次：第 1 行常用运算符，第 2 行括号/引号/标点，
            // 第 3 行数字与 -_，第 4 行放剩余 ~ / \ | ? `（URL 页保留协议快捷）。
            rows = {
                { {"!",1,KeyRole::Normal},{"@",1,KeyRole::Normal},{"#",1,KeyRole::Normal},
                  {"$",1,KeyRole::Normal},{"%",1,KeyRole::Normal},{"^",1,KeyRole::Normal},
                  {"&",1,KeyRole::Normal},{"*",1,KeyRole::Normal},{"(",1,KeyRole::Normal},
                  {")",1,KeyRole::Normal},{"+",1,KeyRole::Normal},{"=",1,KeyRole::Normal} },
                { {"[",1,KeyRole::Normal},{"]",1,KeyRole::Normal},{"{",1,KeyRole::Normal},
                  {"}",1,KeyRole::Normal},{"<",1,KeyRole::Normal},{">",1,KeyRole::Normal},
                  {";",1,KeyRole::Normal},{":",1,KeyRole::Normal},{"'",1,KeyRole::Normal},
                  {"\"",1,KeyRole::Normal},{",",1,KeyRole::Normal},{".",1,KeyRole::Normal} },
                { {"1",1,KeyRole::Normal},{"2",1,KeyRole::Normal},{"3",1,KeyRole::Normal},
                  {"4",1,KeyRole::Normal},{"5",1,KeyRole::Normal},{"6",1,KeyRole::Normal},
                  {"7",1,KeyRole::Normal},{"8",1,KeyRole::Normal},{"9",1,KeyRole::Normal},
                  {"0",1,KeyRole::Normal},{"-",1,KeyRole::Normal},{"_",1,KeyRole::Normal} },
                url_kind
                    ? std::vector<KeySpec>{
                          {"\\",1.2f,KeyRole::Function},{"http://",2.8f,KeyRole::Function},
                          {"https://",3.0f,KeyRole::Function},{".com",1.8f,KeyRole::Function},
                          {".cn",1.7f,KeyRole::Function},{"退格",1.5f,KeyRole::Function}}
                    : std::vector<KeySpec>{
                          {"~",1.5f,KeyRole::Normal},{"/",1.5f,KeyRole::Normal},
                          {"\\",1.5f,KeyRole::Normal},{"|",1.5f,KeyRole::Normal},
                          {"?",1.5f,KeyRole::Normal},{"`",1.5f,KeyRole::Normal},
                          {"退格",3.0f,KeyRole::Function}},
            };
            row5 = { {"字母",1.5f,KeyRole::Function},{"空格",6.0f,KeyRole::Normal},
                     {"清空",1.5f,KeyRole::Clear} };
        }
        else
        {
            const bool caps = (keyboardMode == 1);
            auto letter = [caps](char c) -> std::string {
                std::string s(1, c);
                if (caps) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                return s;
            };
            std::vector<KeySpec> r1, r2, r3, r4;
            const char* r1_last = url_kind ? "_" : ".";
            for (const char* d : {"1","2","3","4","5","6","7","8","9","0","-"})
                r1.push_back({d, 1.0f, KeyRole::Normal});
            r1.push_back({r1_last, 1.0f, KeyRole::Normal});
            for (const char* l : {"q","w","e","r","t","y","u","i","o","p"})
                r2.push_back({letter(l[0]), 1.0f, KeyRole::Normal});
            // URL 字母层：/ 与 . 靠近退格（第 4 行），远端重复位改放 : 与 :// 快捷。
            r2.push_back({":", 1.0f, KeyRole::Normal});
            r2.push_back({url_kind ? "://" : "/", 1.0f, KeyRole::Normal});
            for (const char* l : {"a","s","d","f","g","h","j","k","l"})
                r3.push_back({letter(l[0]), 1.0f, KeyRole::Normal});
            r3.push_back({"@", 1.0f, KeyRole::Normal});
            r3.push_back({"?", 1.0f, KeyRole::Normal});
            r3.push_back({"&", 1.0f, KeyRole::Normal});
            // 大小写切换统一为「大写 / 小写」，不再与 Shift 混用。
            r4.push_back({caps ? "小写" : "大写", 1.5f, KeyRole::Function});
            for (const char* l : {"z","x","c","v","b","n","m"})
                r4.push_back({letter(l[0]), 1.0f, KeyRole::Normal});
            r4.push_back({url_kind ? "." : ",", 1.0f, KeyRole::Normal});
            r4.push_back({url_kind ? "/" : "=", 1.0f, KeyRole::Normal});
            r4.push_back({"退格", 1.5f, KeyRole::Function});
            rows = { r1, r2, r3, r4 };
            row5 = { {"符号",1.5f,KeyRole::Function},{"空格",6.0f,KeyRole::Normal},
                     {"清空",1.5f,KeyRole::Clear} };
        }

        auto actionFor = [this](const std::string& s) -> std::function<void()> {
            if (s == "大写" || s == "Shift") {
                return [this]() { this->keyboardMode = 1; this->buildKeyboard(); };
            } else if (s == "小写" || s == "字母") {
                return [this]() { this->keyboardMode = 0; this->buildKeyboard(); };
            } else if (s == "符号") {
                return [this]() { this->keyboardMode = 2; this->buildKeyboard(); };
            } else if (s == "退格") {
                return [this]() { this->backspaceEvent.fire(); };
            } else if (s == "空格") {
                return [this]() { this->insertTextEvent.fire(" "); };
            } else if (s == "清空") {
                return [this]() { this->clearEvent.fire(); };
            } else if (s == "完成") {
                return [this]() { this->requestSubmit(); };
            } else if (s == "http://" || s == "https://" || s == ".com" || s == ".cn") {
                std::string v = s;
                return [this, v]() {
                    // URL 模式：已有 http(s):// 前缀时替换而不是重复插入。
                    if (v == "http://" || v == "https://")
                    {
                        std::string cur = this->getText();
                        const size_t pos = cur.find("://");
                        if (pos != std::string::npos)
                        {
                            cur = v + cur.substr(pos + 3);
                            this->replaceTextEvent.fire(cur);
                            return;
                        }
                    }
                    this->insertTextEvent.fire(v);
                };
            } else {
                std::string v = s;
                return [this, v]() { this->insertTextEvent.fire(v); };
            }
        };

        auto makeKey = [&](const std::string& shown, const std::string& raw, float width,
                           KeyRole role, std::function<void()> cb) -> KeyboardKey* {
            (void)raw;
            auto* key = new KeyboardKey(shown, role, debugKeyFocus, ui);
            key->setWidth(width);
            key->setHeight(keyH);
            key->setKeyRadius(radius);
            key->setKeyEnabled(true);

            float kf = keyFont;
            bool strong = false;
            if (role == KeyRole::Primary)
            {
                kf = m.primary_font * ui;
                strong = true;
            }
            else if (role == KeyRole::Function || role == KeyRole::Clear)
            {
                kf = funcFont;
            }
            else if (shown.size() == 1 &&
                     !std::isalnum(static_cast<unsigned char>(shown[0])))
            {
                kf = keyFont * 0.96f; // 符号 22 / 字母数字 23（1920 基准）
            }
            key->setKeyFontSize(kf);
            key->setKeyStrong(strong);

            key->registerAction("hints/type"_i18n, BUTTON_A, [key, cb](View*) {
                if (key->isKeyEnabled()) {
                    key->triggerPress();
                    if (cb) cb();
                    return true;
                }
                return false;
            }, false, false, SOUND_CLICK);

            // 鼠标/触摸点击 + 按下 0.97 缩放反馈（TapGestureRecognizer 的按下是 UNSURE）。
            key->addGestureRecognizer(new TapGestureRecognizer(
                [this, key, cb](TapGestureStatus status, Sound* sound) {
                    if (!key->isKeyEnabled()) {
                        key->setPressed(false);
                        return;
                    }
                    switch (status.state) {
                        case GestureState::UNSURE:
                        case GestureState::START:
                        case GestureState::STAY:
                            key->setPressed(true);
                            break;
                        case GestureState::END:
                            key->setPressed(false);
                            // P0-1：鼠标点击键帽后焦点才转移到键盘。
                            focusKeyboardKey(key);
                            key->triggerPress();
                            if (sound) *sound = Sound::SOUND_CLICK;
                            if (cb) cb();
                            break;
                        case GestureState::FAILED:
                        case GestureState::INTERRUPTED:
                        default:
                            key->setPressed(false);
                            break;
                    }
                }));
            return key;
        };

        auto addRow = [&](const std::vector<KeySpec>& specs, size_t rowIndex) {
            auto* rowBox = new Box();
            rowBox->setAxis(Axis::ROW);
            rowBox->setJustifyContent(JustifyContent::FLEX_START);
            rowBox->setAlignItems(AlignItems::CENTER);
            rowBox->setWidthPercentage(100.0f);
            rowBox->setHeight(keyH);
            if (rowIndex + 1 < 5)
                rowBox->setMarginBottom(rowGap);

            for (size_t i = 0; i < specs.size(); i++) {
                const KeySpec& spec = specs[i];
                float w = keyboard_layout::spanWidth(m, spec.units) * ui;
                const bool primary = (spec.text == "完成");
                const std::string shown = primary ? submit_label_ : spec.text;
                KeyboardKey* k = makeKey(shown, spec.text, w, spec.role,
                                         actionFor(spec.text));
                if (primary) {
                    submit_key_ = k;
                    k->setKeyEnabled(submit_enabled_);
                }
                if (spec.role == KeyRole::Clear) {
                    clear_key_ = k;
                    k->setKeyEnabled(clear_enabled_);
                }
                keyboardKeys_.push_back(k);
                if (i + 1 < specs.size())
                    k->setMarginRight(gap);
                rowBox->addView(k);
            }

            // 第 5 行：符号/字母 1.5u｜空格 6u｜清空 1.5u｜提交 3u，
            // 四键与上方 12 列网格共用左右边界，无空洞、无右缘缩进。
            if (rowIndex == 4) {
                auto* primaryKey = makeKey(submit_label_, "完成", primaryW,
                                           KeyRole::Primary, actionFor("完成"));
                primaryKey->setMarginLeft(gap);
                submit_key_ = primaryKey;
                primaryKey->setKeyEnabled(submit_enabled_);
                rowBox->addView(primaryKey);
                keyboardKeys_.push_back(primaryKey);
            }

            this->keyboardBox->addView(rowBox);
        };

        for (size_t r = 0; r < rows.size(); r++)
            addRow(rows[r], r);
        addRow(row5, 4);

        this->keyboardBox->setHeight(m.keyboard_h * ui);
        // 键盘焦点入口固定为当前布局左上角第一键（由 enterKeyboardFocus 使用
        // keyboardKeys_.front()），不再把默认焦点放在第三行 g。
        this->keyboardBox->setDefaultFocusedIndex(0);
        this->updateFocusAppearance();
    }

    void EditTextDialog::applyEditorMetrics()
    {
        if (!metricsReady_ || !inputCard)
            return;
        const float s = uiScale_;
        metrics_ = keyboard_layout::metricsFor(metrics_.phys_w, metrics_.phys_h,
                                               statusVisible_, reducedMotion_);
        inputCard->setWidth(metrics_.editor_w * s);
        inputCard->setHeight(metrics_.editor_h * s);
        inputCard->setPositionLeft(metrics_.editor_x * s);
        inputCard->setPositionTop(metrics_.editor_y * s);
        inputCard->setPadding(metrics_.editor_pad_top * s, metrics_.editor_pad_x * s,
                              metrics_.editor_pad_bottom * s, metrics_.editor_pad_x * s);

        const NVGcolor textCol = themeColorOr("muvik/keyboard/text", nvgRGB(242, 245, 247));
        const NVGcolor mutedCol = themeColorOr("muvik/keyboard/text_muted", nvgRGB(154, 170, 189));
        if (headerRow)
            headerRow->setHeight(metrics_.header_h * s);
        if (header) {
            header->setFontSize(metrics_.title_font * s);
            header->setTextColor(textCol);
        }
        if (close_btn_) {
            close_btn_->setWidth(metrics_.close_size * s);
            close_btn_->setHeight(metrics_.close_size * s);
        }
        if (inputBox) {
            inputBox->setHeight(metrics_.input_h * s);
            inputBox->setMarginTop(metrics_.gap_header_input * s);
            inputBox->setCornerRadius(10.0f * s);
            inputBox->setPaddingLeft(metrics_.input_pad_x * s);
            inputBox->setPaddingRight(metrics_.input_pad_x * s);
            inputBox->setBorderThickness(2.0f * s);
            inputBox->setBorderColor(themeColorOr("muvik/keyboard/input_border",
                                                  nvgRGB(98, 199, 245)));
        }
        if (label) {
            label->setFontSize(metrics_.input_font * s);
            label->setMinHeight(metrics_.input_font * 1.25f);
            label->setCursorFollow(true);
        }
        if (count) {
            count->setWidth(metrics_.count_w * s);
            count->setMarginLeft(12.0f * s);
            count->setFontSize(metrics_.count_font * s);
            count->setTextColor(mutedCol);
        }
        if (status_box) {
            status_box->setVisibility(statusVisible_ ? Visibility::VISIBLE : Visibility::GONE);
            status_box->setHeight(metrics_.status_h * s);
            status_box->setMarginTop(metrics_.gap_input_status * s);
        }
        if (status_count) {
            status_count->setFontSize(metrics_.status_font * s);
            status_count->setMarginRight(12.0f * s);
            status_count->setTextColor(themeColorOr(
                statusError_ ? "muvik/keyboard/status_warn" : "muvik/keyboard/status_success",
                statusError_ ? nvgRGB(240, 181, 106) : nvgRGB(114, 201, 242)));
        }
        if (status_title) {
            status_title->setFontSize(metrics_.status_font * s);
            status_title->setTextColor(statusError_
                ? themeColorOr("muvik/keyboard/status_warn", nvgRGB(240, 181, 106))
                : textCol);
        }
        last_layout_sig_.clear();
        updateFocusAppearance();
    }

    void EditTextDialog::updateStatusVisibility()
    {
        const std::string c = status_count ? status_count->getFullText() : std::string();
        const std::string t = status_title ? status_title->getFullText() : std::string();
        const bool visible = !c.empty() || !t.empty();
        if (visible == statusVisible_)
            return;
        statusVisible_ = visible;
        if (metricsReady_)
            applyEditorMetrics();
    }

    void EditTextDialog::applyMetrics()
    {
        const float scale = (Application::windowScale > 0.0f) ? Application::windowScale : 1.0f;
        const float physW = (Application::contentWidth > 0.0f ? Application::contentWidth : 1280.0f) * scale;
        const float physH = (Application::contentHeight > 0.0f ? Application::contentHeight : 800.0f) * scale;
        uiScale_ = 1.0f / scale;
        metrics_ = keyboard_layout::metricsFor(physW, physH, statusVisible_, reducedMotion_);

        applyEditorMetrics();

        if (keyboardPanel) {
            keyboardPanel->setWidth(metrics_.shell_w * uiScale_);
            keyboardPanel->setHeight(metrics_.shell_h * uiScale_);
            keyboardPanel->setPositionLeft(metrics_.shell_x * uiScale_);
            keyboardPanel->setPositionTop(metrics_.shell_y * uiScale_);
            keyboardPanel->setPadding(metrics_.pad_top * uiScale_, metrics_.pad_x * uiScale_,
                                      metrics_.pad_bottom * uiScale_, metrics_.pad_x * uiScale_);
        }
        if (hintsBar) {
            hintsBar->setHeight(metrics_.hints_h * uiScale_);
            hintsBar->setMarginTop(metrics_.hints_gap * uiScale_);
            hintsBar->setCompact(true, uiScale_);
        }
        if (keyboardBox)
            keyboardBox->setHeight(metrics_.keyboard_h * uiScale_);
        last_layout_sig_.clear();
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

    void EditTextDialog::hideUnderlyingFooter()
    {
        // 打开键盘前已经显示的 Toast（例如扫描完成）也要转入延后队列，
        // 避免它在编辑条/键盘上方抢注意力；键盘关闭 300ms 后才重新显示。
        if (Application::notificationManager)
        {
            auto texts = Application::notificationManager->drainAll();
            for (const auto& t : texts)
                Application::notify(t);
        }
        hiddenFooter_ = nullptr;
        Activity* top = Application::getTopActivity();
        if (!top) return;
        if (auto* frame = dynamic_cast<AppletFrame*>(top->getContentView()))
        {
            View* footer = frame->getFooter();
            if (footer && footer->getVisibility() == Visibility::VISIBLE)
            {
                hiddenFooter_ = footer;
                hiddenFooterPrev_ = footer->getVisibility();
                footer->setVisibility(Visibility::GONE);
            }
        }
    }

    void EditTextDialog::restoreFooter()
    {
        if (!hiddenFooter_) return;
        if (!Application::isViewDead(hiddenFooter_))
            hiddenFooter_->setVisibility(hiddenFooterPrev_);
        hiddenFooter_ = nullptr;
    }

    void EditTextDialog::open()
    {
        hideUnderlyingFooter();
        Application::pushActivity(new Activity(this));
        if (inputCard) {
            inputFocused_ = true;
            updateFocusAppearance();
            Application::giveFocus(inputCard);
            Logger::info("[keyboard] 初始焦点=输入框（键盘不默认高亮字符）");
        } else if (this->getDefaultFocus()) {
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
        if (this->status_count) {
            this->status_count->setText(value);
            this->status_count->setVisibility(value.empty() ? Visibility::GONE : Visibility::VISIBLE);
        }
        if (this->status_title) {
            this->status_title->setText("");
            this->status_title->setVisibility(Visibility::GONE);
        }
        this->statusError_ = false;
        if (metricsReady_)
            applyEditorMetrics();
        this->updateStatusVisibility();
    }

    void EditTextDialog::setSearchStatus(const std::string& countText, const std::string& titleText,
                                         bool is_error)
    {
        this->statusError_ = is_error;
        // 空 Label 在 Yoga 行布局里会按未初始化量宽吃掉整行，导致只有标题时
        // 标题被挤成 0 宽而看不见；空的计数/标题直接 GONE。
        if (this->status_count) {
            this->status_count->setText(countText);
            this->status_count->setVisibility(countText.empty() ? Visibility::GONE
                                                                : Visibility::VISIBLE);
        }
        if (this->status_title) {
            this->status_title->setText(titleText);
            this->status_title->setVisibility(titleText.empty() ? Visibility::GONE
                                                                : Visibility::VISIBLE);
        }
        if (metricsReady_)
            applyEditorMetrics();
        this->updateStatusVisibility();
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
        // 提交禁用时同步弱化底部「查看结果/确认地址」提示。
        this->setActionAvailable(BUTTON_START, enabled);
    }

    void EditTextDialog::setInputKind(KeyboardInputKind kind)
    {
        if (inputKind_ == kind) return;
        inputKind_ = kind;
        if (init)
            this->buildKeyboard();
    }

    void EditTextDialog::setClearEnabled(bool enabled)
    {
        if (clear_enabled_ == enabled) return;
        clear_enabled_ = enabled;
        if (clear_key_)
            static_cast<KeyboardKey*>(clear_key_)->setKeyEnabled(enabled);
    }

    void EditTextDialog::startDockAnimation()
    {
        slide_started_ = true;
        if (reducedMotion_ || metrics_.slide_ms <= 0.0f)
        {
            editor_progress_ = 1.0f;
            shell_progress_ = 1.0f;
            animating_ = false;
        }
        else
        {
            editor_progress_ = 0.0f;
            shell_progress_ = 0.0f;
            animating_ = true;
            anim_t0_ = std::chrono::steady_clock::now();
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
        applyMetrics();
        if (init)
            this->buildKeyboard();
        last_layout_sig_.clear();
    }

    void EditTextDialog::logLayoutIfSettled(float width, float height)
    {
        if (animating_ || editor_progress_ < 0.999f || shell_progress_ < 0.999f)
            return;
        if (!inputCard || !inputBox || !keyboardPanel)
            return;
        auto rectOf = [](View* v) -> keyboard_layout::Rect {
            if (!v) return {};
            const Rect f = v->getFrame();
            return { f.origin.x, f.origin.y, f.size.width, f.size.height };
        };
        const keyboard_layout::Rect card = rectOf(inputCard);
        const keyboard_layout::Rect box = rectOf(inputBox);
        const keyboard_layout::Rect panel = rectOf(keyboardPanel);
        const keyboard_layout::Rect hints = rectOf(hintsBar);
        const keyboard_layout::Metrics& m = metrics_;
        const float animMs = reducedMotion_ ? 0.0f : keyboard_layout::kEditorSlideMs;
        const float shellAnimMs = reducedMotion_ ? 0.0f : keyboard_layout::kShellSlideMs;
        const std::string sig = fmt::format(
            "{:.1f}x{:.1f}|{:.1f},{:.1f},{:.1f},{:.1f}|{:.1f},{:.1f},{:.1f},{:.1f}|{:.1f},{:.1f},{:.1f},{:.1f}|{:.1f},{:.1f},{:.1f},{:.1f}|{}",
            width, height,
            card.x, card.y, card.w, card.h,
            box.x, box.y, box.w, box.h,
            panel.x, panel.y, panel.w, panel.h,
            hints.x, hints.y, hints.w, hints.h,
            statusVisible_ ? 1 : 0);
        if (sig == last_layout_sig_)
            return;
        last_layout_sig_ = sig;
        const float scale = uiScale_ > 0.0f ? 1.0f / uiScale_ : 1.0f;
        Logger::info(
            "软键盘布局: 屏幕={:.1f}x{:.1f} 缩放={:.4f} 编辑条=x{:.1f} y{:.1f} w{:.1f} h{:.1f} "
            "输入框=x{:.1f} y{:.1f} w{:.1f} h{:.1f} 键盘面板=x{:.1f} y{:.1f} w{:.1f} h{:.1f} "
            "提示栏=x{:.1f} y{:.1f} w{:.1f} h{:.1f} 列数={} 键高={:.1f} 键距={:.1f} 列宽={:.1f} "
            "键字号={:.1f} 主动作宽={:.1f} 物理键高={:.1f} 物理键距={:.1f} 物理列宽={:.1f} "
            "物理键字号={:.1f} 物理主动作宽={:.1f} 状态={} 动画={:.0f}ms 外壳动画={:.0f}ms",
            width, height, scale,
            card.x, card.y, card.w, card.h,
            box.x, box.y, box.w, box.h,
            panel.x, panel.y, panel.w, panel.h,
            hints.x, hints.y, hints.w, hints.h,
            keyboard_layout::kColumns,
            m.key_h / scale, m.key_gap / scale, keyboard_layout::keyColumnWidth(m) / scale,
            m.key_font / scale,
            keyboard_layout::primaryWidth(m) / scale,
            m.key_h, m.key_gap, keyboard_layout::keyColumnWidth(m),
            m.key_font,
            keyboard_layout::primaryWidth(m),
            statusVisible_ ? "显示" : "隐藏",
            animMs, shellAnimMs);
    }

    void EditTextDialog::draw(NVGcontext* vg, float x, float y, float width, float height,
                              Style style, FrameContext* ctx)
    {
        (void)style;
        syncFocusLayer();
        if (closeAnimating_)
        {
            const float elapsed = std::chrono::duration<float, std::milli>(
                std::chrono::steady_clock::now() - closeT0_).count();
            const float dur = std::max(1.0f, reducedMotion_ ? 1.0f : keyboard_layout::kShellSlideMs);
            const float t = std::clamp(elapsed / dur, 0.0f, 1.0f);
            closeProgress_ = 1.0f - keyboard_layout::easeOut(t);
            if (t >= 1.0f)
            {
                closeAnimating_ = false;
                closeProgress_ = 0.0f;
                const bool submit = closeSubmit_;
                popNow(submit);
            }
        }
        if (animating_)
        {
            const float elapsed = std::chrono::duration<float, std::milli>(
                std::chrono::steady_clock::now() - anim_t0_).count();
            const float durShell = metrics_.slide_ms > 0.0f ? metrics_.slide_ms : 1.0f;
            const float durEditor = metrics_.editor_slide_ms > 0.0f ? metrics_.editor_slide_ms : 1.0f;
            const float ts = std::clamp(elapsed / durShell, 0.0f, 1.0f);
            const float te = std::clamp(elapsed / durEditor, 0.0f, 1.0f);
            shell_progress_ = keyboard_layout::easeOut(ts);
            editor_progress_ = keyboard_layout::easeOut(te);
            if (ts >= 1.0f && te >= 1.0f)
            {
                shell_progress_ = 1.0f;
                editor_progress_ = 1.0f;
                animating_ = false;
            }
        }
        const float closeFactor = std::clamp(closeProgress_, 0.0f, 1.0f);
        const float ps = std::clamp(shell_progress_, 0.0f, 1.0f) * closeFactor;
        const float pe = std::clamp(editor_progress_, 0.0f, 1.0f) * closeFactor;
        const float ui = uiScale_;

        // 背景遮罩：dark rgba(3,7,11,0.58) / OLED rgba(0,0,0,0.68) /
        // light rgba(30,38,46,0.35)，保留底层页面上下文而不是整屏灰洗。
        NVGcolor scrim = themeColorOr("muvik/keyboard/scrim", nvgRGBA(3, 7, 11, 148));
        scrim.a *= ps;
        nvgBeginPath(vg);
        nvgRect(vg, x, y, width, height);
        nvgFillColor(vg, scrim);
        nvgFill(vg);

        auto drawShadow = [&](const keyboard_layout::Rect& r, float radius, float alpha) {
            if (alpha <= 0.001f)
                return;
            NVGcolor sc = themeColorOr("muvik/keyboard/shadow", nvgRGBA(0, 0, 0, 71));
            NVGcolor inner = sc;
            inner.a *= alpha;
            NVGcolor outer = sc;
            outer.a = 0.0f;
            const float feather = 24.0f * ui;
            const float oy = 10.0f * ui;
            nvgBeginPath(vg);
            nvgRect(vg, r.x - feather, r.y + oy - feather,
                    r.w + 2.0f * feather, r.h + 2.0f * feather);
            nvgFillPaint(vg, nvgBoxGradient(vg, r.x, r.y + oy, r.w, r.h,
                                            radius, feather, inner, outer));
            nvgFill(vg);
        };

        // 输入编辑条：半透明 #182330 96% 面板、1px 描边、圆角 16、轻阴影；
        // 180ms 从原字段位置附近滑入 + 淡入。
        const float editorOffset = -(1.0f - pe) * keyboard_layout::kEditorSlidePx * ui;
        if (inputCard)
        {
            inputCard->setTranslationY(editorOffset);
            const keyboard_layout::Rect r{
                metrics_.editor_x * ui,
                metrics_.editor_y * ui + editorOffset,
                metrics_.editor_w * ui,
                metrics_.editor_h * ui,
            };
            const float radius = metrics_.editor_radius * ui;
            drawShadow(r, radius, pe);
            NVGcolor bg = themeColorOr("muvik/keyboard/editor_bg", nvgRGBA(24, 35, 48, 245));
            bg.a *= pe;
            nvgBeginPath(vg);
            nvgRoundedRect(vg, r.x, r.y, r.w, r.h, radius);
            nvgFillColor(vg, bg);
            nvgFill(vg);
            NVGcolor bd = themeColorOr("muvik/keyboard/editor_border", nvgRGB(48, 67, 84));
            bd.a *= pe;
            nvgBeginPath(vg);
            nvgRoundedRect(vg, r.x + 0.5f * ui, r.y + 0.5f * ui,
                           r.w - ui, r.h - ui, std::max(0.0f, radius - 0.5f * ui));
            nvgStrokeColor(vg, bd);
            nvgStrokeWidth(vg, 1.0f * ui);
            nvgStroke(vg);
            nvgSave(vg);
            nvgGlobalAlpha(vg, pe);
            inputCard->frame(ctx);
            nvgRestore(vg);

            // P0-1：输入框获得焦点时 2px #62C7F2 外描边 + 轻微外发光。
            if (inputBox && inputFocused_ && pe > 0.001f)
            {
                const Rect f = inputBox->getFrame();
                const float s = uiScale_;
                const NVGcolor ring = themeColorOr("muvik/keyboard/focus_ring",
                                                   nvgRGB(0x62, 0xC7, 0xF2));
                for (int i = 1; i <= 2; ++i)
                {
                    NVGcolor g = ring;
                    g.a = (i == 1 ? 0.26f : 0.10f) * pe;
                    const float grow = (1.5f + 3.0f * i) * s;
                    nvgBeginPath(vg);
                    nvgRoundedRect(vg,
                                   f.origin.x - grow, f.origin.y - grow,
                                   f.size.width + grow * 2.0f,
                                   f.size.height + grow * 2.0f,
                                   10.0f * s + grow);
                    nvgStrokeColor(vg, g);
                    nvgStrokeWidth(vg, std::max(1.0f, 2.0f * s));
                    nvgStroke(vg);
                }
            }
        }

        // 键盘外壳：左右 24 / 底部 16（900 左右 12 / 底部 12），最大宽 1440；
        // 背景 #182330、顶部圆角 20 / 底部圆角 16；160ms ease-out 上移 16px + 淡入。
        if (keyboardPanel && !keyboardClosed_)
        {
            const float shellOffset = (1.0f - ps) * keyboard_layout::kShellSlidePx * ui;
            keyboardPanel->setTranslationY(shellOffset);
            const keyboard_layout::Rect r{
                metrics_.shell_x * ui,
                metrics_.shell_y * ui + shellOffset,
                metrics_.shell_w * ui,
                metrics_.shell_h * ui,
            };
            const float rt = metrics_.radius_top * ui;
            const float rb = metrics_.radius_bottom * ui;
            drawShadow(r, rt, ps);
            // 文本焦点层：键盘整体降权为 #243447，且不画 #62C7F5 焦点环。
            const NVGcolor panelBase = inputFocused_
                ? themeColorOr("muvik/keyboard/panel_inactive", nvgRGB(36, 52, 71))
                : themeColorOr("muvik/keyboard/panel", nvgRGB(24, 35, 48));
            NVGcolor bg = panelBase;
            bg.a *= ps;
            nvgBeginPath(vg);
            nvgRoundedRectVarying(vg, r.x, r.y, r.w, r.h, rt, rt, rb, rb);
            nvgFillColor(vg, bg);
            nvgFill(vg);
            NVGcolor bd = themeColorOr("muvik/keyboard/panel_border", nvgRGB(48, 67, 84));
            bd.a *= ps;
            nvgBeginPath(vg);
            nvgRoundedRectVarying(vg, r.x + 0.5f * ui, r.y + 0.5f * ui,
                                   r.w - ui, r.h - ui,
                                   std::max(0.0f, rt - 0.5f * ui), std::max(0.0f, rt - 0.5f * ui),
                                   std::max(0.0f, rb - 0.5f * ui), std::max(0.0f, rb - 0.5f * ui));
            nvgStrokeColor(vg, bd);
            nvgStrokeWidth(vg, 1.0f * ui);
            nvgStroke(vg);
            nvgSave(vg);
            nvgGlobalAlpha(vg, ps);
            keyboardPanel->frame(ctx);
            nvgRestore(vg);
        }

        if (!animating_)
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

    Event<std::string>* EditTextDialog::getReplaceTextEvent()
    {
        return &this->replaceTextEvent;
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
            label->setTextColor(themeColorOr("muvik/keyboard/text_muted",
                                             nvgRGB(154, 170, 189)));
            label->setText(hint);
            label->setCursor((int)CursorPosition::START);
        }
        else
        {
            label->setTextColor(themeColorOr("muvik/keyboard/text",
                                             nvgRGB(242, 245, 247)));
            label->setText(content);
        }
    }

    void EditTextDialog::setCursor(int cursor) {
        label->setCursor(cursor);
    }
}
