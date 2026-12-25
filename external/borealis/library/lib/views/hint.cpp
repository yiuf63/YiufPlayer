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
#include <algorithm>


using namespace brls::literals;

namespace brls
{
// 手柄图标使用 Unicode 私有区（PUA）字形，只存在于默认 UI 字体里；
// 粗体子集字体不含这些字形，误用会把整枚键帽画成空白。
static bool isPrivateUseGlyphString(const std::string& s)
{
    for (size_t i = 0; i < s.size();)
    {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        unsigned int cp = c;
        size_t len = 1;
        if (c < 0x80) { cp = c; len = 1; }
        else if ((c >> 5) == 0x6 && i + 1 < s.size())
        { cp = ((c & 0x1F) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3F); len = 2; }
        else if ((c >> 4) == 0xE && i + 2 < s.size())
        { cp = ((c & 0x0F) << 12) | ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 6)
             | (static_cast<unsigned char>(s[i + 2]) & 0x3F); len = 3; }
        else if ((c >> 3) == 0x1E && i + 3 < s.size())
        { cp = ((c & 0x07) << 18) | ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 12)
             | ((static_cast<unsigned char>(s[i + 2]) & 0x3F) << 6)
             | (static_cast<unsigned char>(s[i + 3]) & 0x3F); len = 4; }
        if (cp >= 0xE000 && cp <= 0xF8FF) return true;
        i += len;
    }
    return false;
}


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

Hint::Hint(std::shared_ptr<Action> action, bool allowAButtonTouch, float uiScale, bool compact)
    : Box(Axis::ROW)
      , action(action)
      , uiScale_(uiScale)
      , compact_(compact)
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
    const float s = compact_ ? uiScale_ : 1.0f;
    if (vg)
    {
        float bounds[4] = {0, 0, 0, 0};
        nvgFontFaceId(vg, Application::getDefaultFont());
        nvgFontSize(vg, (compact_ ? 12.0f : 13.0f) * s);
        nvgTextBounds(vg, 0, 0, key.c_str(), nullptr, bounds);
        const float keyW = compact_
            ? std::max(18.0f * s, bounds[2] - bounds[0] + 6.0f * s)
            : std::max(24.0f, bounds[2] - bounds[0] + 10.0f);
        nvgFontSize(vg, (compact_ ? 12.0f : 13.0f) * s);
        nvgTextBounds(vg, 0, 0, label.c_str(), nullptr, bounds);
        const float textW = std::max(0.0f, bounds[2] - bounds[0]);
        // 键帽与说明间距 8px（compact 仍按物理缩放）。
        this->setWidth(keyW + (compact_ ? 6.0f * s : 8.0f) + textW);
    }
    else
    {
        this->setWidth(90.0f * s);
    }
    this->setHeight(compact_ ? 20.0f * s : 24.0f);
    // 操作组间距 24px（左右各 12）。
    this->setMarginLeft((compact_ ? 10.0f : 12.0f) * s);
    this->setMarginRight((compact_ ? 10.0f : 12.0f) * s);
    this->setFocusable(false);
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
    (void)width;
    (void)style;
    (void)ctx;

    Theme theme = Application::getTheme();
    const bool valid = action && action->isAvailable() && !Application::isInputBlocks();
    const float s = compact_ ? uiScale_ : 1.0f;

    auto pick = [&](const char* key, NVGcolor fallback) -> NVGcolor {
        if (!compact_)
            return fallback;
        try { return theme[key]; } catch (const std::exception&) { return fallback; }
    };
    NVGcolor keyBg     = pick("muvik/keyboard/hint_key", theme["brls/button/default_enabled_background"]);
    NVGcolor keyBorder = pick("muvik/keyboard/hint_border", theme["brls/header/border"]);
    NVGcolor keyFg     = pick("muvik/keyboard/key_text", theme["brls/text"]);
    NVGcolor textFg    = pick("muvik/keyboard/text_muted", theme["brls/sidebar/inactive_item"]);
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

    // P2-4 统一键帽：24×24、圆角 6、边框 #304455 1px、文字 13px/600；
    // 软键盘内部提示保持紧凑（18px 高）。
    const float keyFont = compact_ ? 12.0f * s : 13.0f;
    const float txtFont = compact_ ? 12.0f * s : 13.0f;
    nvgFontFaceId(vg, Application::getDefaultFont());
    nvgFontSize(vg, keyFont);
    float bounds[4] = {0, 0, 0, 0};
    nvgTextBounds(vg, 0, 0, key.c_str(), nullptr, bounds);
    const float keyW = compact_
        ? std::max(18.0f * s, bounds[2] - bounds[0] + 6.0f * s)
        : std::max(24.0f, bounds[2] - bounds[0] + 10.0f);
    const float keyH = compact_ ? 18.0f * s : 24.0f;
    const float keyR  = compact_ ? 5.0f * s : 6.0f;

    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, cy - keyH * 0.5f, keyW, keyH, keyR);
    nvgFillColor(vg, keyBg);
    nvgFill(vg);
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, cy - keyH * 0.5f, keyW, keyH, keyR);
    nvgStrokeColor(vg, keyBorder);
    nvgStrokeWidth(vg, 1.0f * s);
    nvgStroke(vg);

    // 键帽文字：中文/英文用真粗体（若已注册），手柄 PUA 图标必须用默认字体。
    int keyFace = Application::getDefaultFont();
    if (!compact_ && !isPrivateUseGlyphString(key))
    {
        const int boldFont = nvgFindFont(vg, "ui-bold");
        if (boldFont >= 0) keyFace = boldFont;
    }
    nvgFontFaceId(vg, keyFace);
    nvgFontSize(vg, keyFont);
    nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, keyFg);
    nvgText(vg, x + keyW * 0.5f, cy + 0.5f * s, key.c_str(), nullptr);

    // Hint 的视图宽度已在构造时按完整文案实测；绘制期不再用 nvgTextBounds
    // 二次裁剪 —— 那是在 nvgScale(windowScale) 已生效的帧内调用，非 1.0 缩放下
    // 会把正常文案误判为超宽而截成「查看…」（900×600 实测复现）。
    nvgFontFaceId(vg, Application::getDefaultFont());
    nvgFontSize(vg, txtFont);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, textFg);
    if (!label.empty())
    {
        nvgText(vg, x + keyW + (compact_ ? 6.0f : 8.0f) * s, cy + 0.5f * s, label.c_str(), nullptr);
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
    const InputType inputType = Application::getHintInputType();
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
            case BUTTON_START: return "Enter";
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
    setAlignItems(AlignItems::CENTER);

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
    // P2-4：按「确认、返回、页面主操作、辅助操作」排序 = A、B、X、Y、其它。
    switch (button)
    {
        case BUTTON_A:
            return 0;
        case BUTTON_B:
            return 1;
        case BUTTON_X:
            return 2;
        case BUTTON_Y:
            return 3;
        case BUTTON_START:
        case BUTTON_BACK:
            return 4;
        default:
            return 5;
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
            // 没有可用操作时不显示占位/禁用项。
            if (!action->isAvailable())
                continue;
            // 键盘/鼠标模式没有手柄 Select 键：不要展示一个按不出来的 "BACK" 提示。
            const InputType hint_type = Application::getHintInputType();
            if (action->getButton() == BUTTON_BACK &&
                (hint_type == InputType::KEYBOARD || hint_type == InputType::MOUSE))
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

    // 排序（A/B/X/Y/其它）后最多显示 4 项；不再追加不可用的占位 A。
    (void)addUnableAButtonAction;
    std::stable_sort(actions.begin(), actions.end(), actionsSortFunc);
    if (actions.size() > 4)
        actions.resize(4);

    for (auto action : actions)
    {
        Hint* hint = new Hint(action, allowAButtonTouch, hintScale_, hintCompact_);
        addView(hint);
    }
}

void Hints::setCompact(bool compact, float uiScale)
{
    if (hintCompact_ == compact && hintScale_ == uiScale)
        return;
    hintCompact_ = compact;
    hintScale_ = uiScale;
    if (Application::getCurrentFocus() != nullptr)
        refillHints(Application::getCurrentFocus());
}

View* Hints::create()
{
    return new Hints();
}

} // namespace brls