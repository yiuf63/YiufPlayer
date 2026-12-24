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

#pragma once

#include <borealis/core/application.hpp>
#include <borealis/core/bind.hpp>
#include <borealis/core/box.hpp>
#include <borealis/views/image.hpp>
#include <borealis/views/label.hpp>

namespace brls
{

class Hint : public Box
{
  public:
    Hint(std::shared_ptr<Action> action, bool allowAButtonTouch = false,
         float uiScale = 1.0f, bool compact = false);
    static std::string getKeyIcon(ControllerButton button, bool ignoreKeysSwap = false);

    // Muvik 补丁：底栏提示改为「紧凑低对比胶囊」。
    // 旧 XML 固定键帽 25.5px + 文案 21.5px + 左右 16px 内边距，一屏 8 组
    // 像机顶盒说明书。这里保留原标题文本与触摸点击能力（父 Box 的
    // TapGestureRecognizer 不变），只把自绘层瘦身。
    void draw(NVGcontext* vg, float x, float y, float width, float height,
              Style style, FrameContext* ctx) override;

  private:
    std::shared_ptr<Action> action;
    float uiScale_ = 1.0f;
    bool compact_ = false;

    BRLS_BIND(Label, icon, "icon");
    BRLS_BIND(Label, hint, "hint");
};

class Hints : public Box
{
  public:
    Hints();
    ~Hints();

    void setAddUnableAButtonAction(bool value)
    {
        addUnableAButtonAction = value;
    }

    bool getAddUnableAButtonAction() const
    {
        return addUnableAButtonAction;
    }

    void setAllowAButtonTouch(bool value)
    {
        allowAButtonTouch = value;
    }

    bool getAllowAButtonTouch() const
    {
        return allowAButtonTouch;
    }

    static View* create();

    // Muvik 补丁：屏幕软键盘内的紧凑提示栏（图标 20、文字 14、间距 20 物理像素）。
    void setCompact(bool compact, float uiScale = 1.0f);

  private:
    void refillHints(View* focusView);
    bool addUnableAButtonAction = true;
    bool allowAButtonTouch      = false;
    bool forceShown             = false;
    bool hintCompact_           = false;
    float hintScale_            = 1.0f;

    VoidEvent::Subscription hintSubscription;
};

} // namespace brls
