/*
    Copyright 2021 XITRIX

    Licensed under the Apache License, Version 2.0 (the "License");
    you may not use this file except in compliance with the License.
    You may obtain a copy of the License at

        http://www.apache.org/licenses/LICENSE-2.0

    Unless required by applicable law or agreed to in writing, software
    distributed under the License is distributed on an "AS IS" BASIS,
    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
    See the License for the specific language governing permissions and
    limitations under the License.
*/

#include <borealis/core/application.hpp>
#include <borealis/core/i18n.hpp>
#include <borealis/core/logger.hpp>
#include <borealis/core/touch/tap_gesture.hpp>
#include <borealis/core/util.hpp>
#include <borealis/views/applet_frame.hpp>
#include <borealis/views/hint.hpp>


using namespace brls::literals;

namespace brls
{

const std::string hintXML = R"xml(
    <brls:Box
        width="auto"
        height="auto"
        axis="row"
        paddingTop="4"
        paddingBottom="4"
        paddingLeft="16"
        paddingRight="16"
        cornerRadius="6">
            <brls:Label
                id="icon"
                width="0"
                height="0"
                fontSize="1" />

            <brls:Label
                id="hint"
                width="0"
                height="0"
                fontSize="1" />

    </brls:Box>
)xml";

Hint::Hint(std::shared_ptr<Action> action, bool allowAButtonTouch)
    : Box(Axis::ROW)
      , action(action)
{
    this->inflateFromXMLString(hintXML);
    this->setFocusable(false);

    icon->setText(getKeyIcon(static_cast<ControllerButton>(action->getButton())));
    hint->setText(action->getHintText());

    if ((action->getButton() != BUTTON_A || allowAButtonTouch) && action->isAvailable() && !Application::isInputBlocks())
    {
        this->addGestureRecognizer(new TapGestureRecognizer(this, [this, action]()
        {
            action->getActionListener()(this);
        }));
    }

    if (!action->isAvailable() || Application::isInputBlocks())
    {
        Theme theme = Application::getTheme();
        icon->setTextColor(theme["brls/text_disabled"]);
        hint->setTextColor(theme["brls/text_disabled"]);
    }

    // Muvik 补丁：子 Label 实际不绘制，尺寸改由自绘层决定。Yoga 需要
    // 知道 Hint 占多宽才能在 Hints（row）里排开 —— 用 nanoVG 实测宽度。
    icon->setVisibility(Visibility::INVISIBLE);
    hint->setVisibility(Visibility::INVISIBLE);
    NVGcontext* vg = Application::getNVGContext();
    const std::string key = getKeyIcon(static_cast<ControllerButton>(action->getButton()));
    const std::string label = action->getHintText();
    if (vg)
    {
        float bounds[4] = {0, 0, 0, 0};
        nvgFontFaceId(vg, Application::getDefaultFont());
        nvgFontSize(vg, 12.5f);
        nvgTextBounds(vg, 0, 0, key.c_str(), nullptr, bounds);
        const float keyW = std::max(22.0f, bounds[2] - bounds[0] + 10.0f);
        nvgFontSize(vg, 13.5f);
        nvgTextBounds(vg, 0, 0, label.c_str(), nullptr, bounds);
        const float textW = std::max(0.0f, bounds[2] - bounds[0]);
        this->setWidth(keyW + 5.0f + textW + 4.0f);
    }
    else
    {
        this->setWidth(90.0f);
    }
    this->setHeight(34.0f);
    this->setMarginLeft(8.0f);
    this->setMarginRight(8.0f);
}

// Muvik 补丁：底栏提示自绘（紧凑、低对比、跟随主题）。
//
// 旧 XML 固定 25.5px 键帽 + 21.5px 文案 + 每组左右 16px 内边距；一屏 8 组
// 提示像机顶盒说明书，视觉重量甚至压过内容。这里保留原有动作与触摸点击
// 能力，只把绘制层瘦身：20px 高键帽胶囊 + 13.5px 文案，颜色从主题 key 取
// （不引入项目头文件，保持 external 层自包含）。
void Hint::draw(NVGcontext* vg, float x, float y, float width, float height,
                Style style, FrameContext* ctx)
{
    (void)style;
    (void)ctx;

    Theme theme = Application::getTheme();
    const bool valid = action && action->isAvailable() && !Application::isInputBlocks();

    NVGcolor keyBg     = theme["brls/button/default_enabled_background"];
    NVGcolor keyBorder = theme["brls/header/border"];
    NVGcolor keyFg     = theme["brls/text"];
    NVGcolor textFg    = theme["brls/sidebar/inactive_item"];
    if (!valid)
    {
        NVGcolor disabled = theme["brls/text_disabled"];
        keyFg  = disabled;
        textFg = disabled;
        keyBg.a *= 0.45f;
    }

    const float cy = y + height * 0.5f;
    const std::string key   = icon ? icon->getFullText() : std::string();
    const std::string label = hint ? hint->getFullText() : std::string();

    nvgFontFaceId(vg, Application::getDefaultFont());
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);

    const float keyFont = 12.5f;
    const float txtFont = 13.5f;
    nvgFontSize(vg, keyFont);
    float bounds[4] = {0, 0, 0, 0};
    nvgTextBounds(vg, 0, 0, key.c_str(), nullptr, bounds);
    const float keyW = std::max(22.0f, bounds[2] - bounds[0] + 10.0f);
    const float keyH = 20.0f;

    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, cy - keyH * 0.5f, keyW, keyH, 5.0f);
    nvgFillColor(vg, keyBg);
    nvgFill(vg);
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, cy - keyH * 0.5f, keyW, keyH, 5.0f);
    nvgStrokeColor(vg, keyBorder);
    nvgStrokeWidth(vg, 1.0f);
    nvgStroke(vg);

    nvgFontSize(vg, keyFont);
    nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, keyFg);
    nvgText(vg, x + keyW * 0.5f, cy + 0.5f, key.c_str(), nullptr);

    // 文案超宽时按字符截断（避免 Yoga 宽度与实际文字不符时溢出邻近提示）。
    nvgFontSize(vg, txtFont);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, textFg);
    const float maxW = std::max(0.0f, width - keyW - 5.0f);
    if (!label.empty() && maxW > 4.0f)
    {
        nvgTextBounds(vg, 0, 0, label.c_str(), nullptr, bounds);
        if (bounds[2] - bounds[0] <= maxW)
        {
            nvgText(vg, x + keyW + 5.0f, cy + 0.5f, label.c_str(), nullptr);
        }
        else
        {
            // 逐 UTF-8 码点裁到宽度以内，末尾补省略号。
            std::string out;
            const std::string ell = "\xE2\x80\xA6";
            float ellW = 0.0f;
            nvgTextBounds(vg, 0, 0, ell.c_str(), nullptr, bounds);
            ellW = bounds[2] - bounds[0];
            const float limit = std::max(0.0f, maxW - ellW);
            for (size_t i = 0; i < label.size();)
            {
                unsigned char c = static_cast<unsigned char>(label[i]);
                size_t len = (c < 0x80) ? 1 : ((c >> 5) == 0x6) ? 2 : ((c >> 4) == 0xE) ? 3 : 4;
                std::string piece = label.substr(i, len);
                std::string trial = out + piece;
                nvgTextBounds(vg, 0, 0, trial.c_str(), nullptr, bounds);
                if (bounds[2] - bounds[0] > limit) break;
                out = trial;
                i += len;
            }
            out += ell;
            nvgText(vg, x + keyW + 5.0f, cy + 0.5f, out.c_str(), nullptr);
        }
    }
}

std::string Hint::getKeyIcon(ControllerButton button, [[maybe_unused]] bool ignoreKeysSwap)
{
    // Muvik 修复：禁止在此处调用 InputManager::mapControllerState(button)。
    // Application::mainLoop 中已经根据 isSwapInputKeys() 将硬件输入正确映射到了逻辑按钮
    // （物理 A 按键产生 BUTTON_A，物理 X 产生 BUTTON_X）。
    // 若在 getKeyIcon 中再次做 mapControllerState，会导致界面提示倒错
    // （例如 BUTTON_A 确定显示为 [B]，BUTTON_X 选项显示为 [Y]），
    // 用户按照屏幕提示按键时会触发完全相反的操作。

    // Muvik 补丁：键盘输入时显示键盘字符，而不是手柄图标。
    // 上游无论何种输入都显示 Switch 手柄字形，用户用键盘操作时
    // 会看到 A/B/X/Y，与实际按的 Enter/Esc 完全对不上。
    const InputType inputType = Application::getInputType();
    if (inputType == InputType::KEYBOARD || inputType == InputType::MOUSE)
    {
        if (inputType == InputType::MOUSE)
        {
            // 鼠标模式下 A/B 显示鼠标按键；其余仍是键盘可用键。
            bool en = false;
            try { en = Application::getLocale().rfind("en", 0) == 0; } catch (...) {}
            switch (button)
            {
                case BUTTON_A: return en ? "LMB" : "左键";
                case BUTTON_B: return en ? "RMB" : "右键";
                case BUTTON_X: return en ? "MMB" : "中键";
                default: break;
            }
        }
        switch (button)
        {
            case BUTTON_A:     return "Enter";
            case BUTTON_B:     return "Esc";
            case BUTTON_X:     return "X";
            case BUTTON_Y:     return "Y";
            case BUTTON_LB:    return "Q";
            case BUTTON_RB:    return "E";
            case BUTTON_LT:    return "-";
            case BUTTON_RT:    return "=";
            case BUTTON_LSB:   return "Z";
            case BUTTON_RSB:   return "C";
            case BUTTON_START: return "L";
            case BUTTON_BACK:  return "Esc";
            case BUTTON_LEFT:  return "←";
            case BUTTON_UP:    return "↑";
            case BUTTON_RIGHT: return "→";
            case BUTTON_DOWN:  return "↓";
            case BUTTON_NAV_LEFT:  return "←";
            case BUTTON_NAV_UP:    return "↑";
            case BUTTON_NAV_RIGHT: return "→";
            case BUTTON_NAV_DOWN:  return "↓";
            default:           return "?";
        }
    }

    switch (button)
    {
        case BUTTON_A:
            return "\uE0E0";
        case BUTTON_B:
            return "\uE0E1";
        case BUTTON_X:
            return "\uE0E2";
        case BUTTON_Y:
            return "\uE0E3";
        case BUTTON_LSB:
            return "\uE104";
        case BUTTON_RSB:
            return "\uE105";
        case BUTTON_LT:
            return "\uE0E6";
        case BUTTON_RT:
            return "\uE0E7";
        case BUTTON_LB:
            return "\uE0E4";
        case BUTTON_RB:
            return "\uE0E5";
        case BUTTON_START:
            return "\uE0EF";
        case BUTTON_BACK:
            return "\uE0F0";
        case BUTTON_LEFT:
            return "\uE0ED";
        case BUTTON_UP:
            return "\uE0EB";
        case BUTTON_RIGHT:
            return "\uE0EE";
        case BUTTON_DOWN:
            return "\uE0EC";
        default:
            return "\uE152";
    }
}

Hints::Hints()
{
    setAxis(Axis::ROW);
    setDirection(Direction::LEFT_TO_RIGHT);

    hintSubscription = Application::getGlobalHintsUpdateEvent()->subscribe([this]()
    {
        if (!AppletFrame::HIDE_BOTTOM_BAR || forceShown)
        {
            refillHints(Application::getCurrentFocus());
        }
    });

    this->registerBoolXMLAttribute("addBaseAction", [this](bool value)
    {
        this->setAddUnableAButtonAction(value);
    });

    this->registerBoolXMLAttribute("allowAButtonTouch", [this](bool value)
    {
        this->setAllowAButtonTouch(value);
    });

    this->registerBoolXMLAttribute("forceShown", [this](bool value)
    {
        this->forceShown = value;
    });
}

Hints::~Hints()
{
    Application::getGlobalHintsUpdateEvent()->unsubscribe(hintSubscription);
}

static int buttonToSortableVal(ControllerButton button)
{
    // From left to right:
    //  - first +
    //  - then all hints that are not B and A in original order
    //  - finally B and A

    switch (button)
    {
        case BUTTON_START:
            return 0;
        case BUTTON_B:
            return 2;
        case BUTTON_A:
            return 3;
        default:
            return 1;
    }
}

static bool actionsSortFunc(const std::shared_ptr<Action>& a, const std::shared_ptr<Action>& b)
{
    return buttonToSortableVal(static_cast<ControllerButton>(a->getButton())) < buttonToSortableVal(static_cast<ControllerButton>(b->getButton()));
}

void Hints::refillHints(View* focusView)
{
    if (!focusView)
        return;

    // todo: 做一个缓存，可以节约 Hint 组件生成
    clearViews();

    std::set<ControllerButton> addedButtons; // we only ever want one action per key
    std::vector<std::shared_ptr<Action> > actions;

    while (focusView != nullptr)
    {
        for (auto& action : focusView->getActions())
        {
            if (action->getType() != ACTION_GAMEPAD)
                continue; // only show gamepad actions in hints

            if (action->isHidden())
                continue;
            // 键盘/鼠标模式没有手柄 Select 键：不要展示一个按不出来的 "BACK" 提示。
            if (action->getButton() == BUTTON_BACK &&
                (Application::getInputType() == InputType::KEYBOARD ||
                 Application::getInputType() == InputType::MOUSE))
                continue;

            if (addedButtons.find(static_cast<ControllerButton>(action->getButton())) != addedButtons.end())
                continue;

            if (Application::isHintsLiteMode() && action->getButton() != BUTTON_A && action->getButton() != BUTTON_B)
            {
                continue;
            }

            addedButtons.insert(static_cast<ControllerButton>(action->getButton()));
            actions.push_back(action);
        }

        focusView = focusView->getParent();
    }

    const auto it = std::find_if(actions.begin(), actions.end(), [](const std::shared_ptr<Action>& action)
    {
        return *action == BUTTON_A;
    });

    if (addUnableAButtonAction && it == actions.end())
    {
        actions.push_back(std::make_shared<GamepadAction>(BUTTON_A, 0, "hints/ok"_i18n, false, false, false, Sound::SOUND_NONE, nullptr));
    }

    // Sort the actions
    std::stable_sort(actions.begin(), actions.end(), actionsSortFunc);

    for (auto action : actions)
    {
        Hint* hint = new Hint(action, allowAButtonTouch);
        addView(hint);
    }
}

View* Hints::create()
{
    return new Hints();
}

} // namespace brls