/*
Borealis, a Nintendo Switch UI Library
Copyright (C) 2019  natinusala
Copyright (C) 2024  xfangfang

This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
        the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <https://www.gnu.org/licenses/>.
*/

#include <borealis/core/application.hpp>
#include <borealis/core/logger.hpp>
#include <borealis/core/notification_manager.hpp>

namespace brls
{

NotificationManager::NotificationManager()
{
    float width = Application::getStyle().getMetric("brls/notification/width");
    this->setWidth(width);
    // 右上角状态条下方、留 8px 内缩，不再压在时间/电量上；
    // 右侧也留出安全边距，避免胶囊贴住屏幕边缘。
    this->setTranslationX(Application::ORIGINAL_WINDOW_WIDTH - width - 28.0f);
    auto style = Application::getStyle();
    this->setTranslationY(style.getMetric("brls/applet_frame/header_height") + 8.0f);
    this->setAxis(Axis::COLUMN);
}

void NotificationManager::notify(const std::string& text)
{
    // Create the notification
    brls::Logger::debug("Showing notification \"{}\"", text);

    auto* notification = new Notification(text);
    this->addView(notification, 0);

    // Timeout timer
    auto style    = Application::getStyle();
    float timeout = style.getMetric("brls/animations/notification_timeout");
    float show    = style.getMetric("brls/animations/notification_show");
    float slide   = style.getMetric("brls/notification/slide");
    notification->timeoutTimer.reset(slide);
    notification->timeoutTimer.addStep(0.0f, (int)show, EasingFunction::quadraticOut);
    notification->timeoutTimer.addStep(0.0f, (int)timeout, EasingFunction::linear);
    notification->timeoutTimer.addStep(slide, (int)show, EasingFunction::quadraticOut);

    notification->timeoutTimer.setTickCallback([notification, slide]()
        {
            float position = notification->timeoutTimer.getValue();
            notification->setTranslationX(position);
            notification->setAlpha(1.0f - position / slide);
        });

    notification->timeoutTimer.setEndCallback([this, notification](bool finished)
        { this->removeView(notification); });

    notification->timeoutTimer.start();
}

std::string Notification::getText() const
{
    return this->label ? this->label->getFullText() : std::string();
}

std::vector<std::string> NotificationManager::drainAll()
{
    std::vector<std::string> texts;
    std::vector<View*> views = this->getChildren();
    for (auto* view : views)
    {
        auto* n = dynamic_cast<Notification*>(view);
        if (!n) continue;
        texts.push_back(n->getText());
        n->timeoutTimer.stop();
    }
    for (auto* view : views)
        this->removeView(view);
    return texts;
}

NotificationManager::~NotificationManager()
{
    std::vector<View*> views = this->getChildren();
    for (auto& view : views)
    {
        auto label = dynamic_cast<Notification*>(view);
        label->timeoutTimer.stop();
    }
}

Notification::Notification(const std::string& text)
{
    // Muvik 补丁：不再用 ViewBackground::BACKDROP（一块纯白硬边矩形）。
    // 背景由 draw() 自绘成暗色半透明胶囊（主题色），文字用主题主文字色。
    auto style    = Application::getStyle();
    float padding = style.getMetric("brls/notification/padding");
    // 左侧额外留出状态点（x+16、半径 3.5）与 8px 间距，避免文字压住图标。
    this->setPadding(padding * 0.85f, padding * 0.85f,
                     padding * 0.85f, padding * 0.85f + 24.0f);
    float width = style.getMetric("brls/notification/width");
    this->setWidth(width);
    this->label = new Label();
    this->label->setText(text);
    this->label->setFontSize(15.0f);
    Theme theme = Application::getTheme();
    this->label->setTextColor(theme["brls/text"]);
    this->addView(label);
}

void Notification::draw(NVGcontext* vg, float x, float y, float width, float height,
                        Style style, FrameContext* ctx)
{
    (void)style;
    (void)ctx;
    Theme theme = Application::getTheme();
    NVGcolor bg     = theme["brls/sidebar/background"];
    NVGcolor border = theme["brls/header/border"];
    NVGcolor dot    = theme["brls/accent"];
    bg.a = 0.94f;

    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, width, height, 12.0f);
    nvgFillColor(vg, bg);
    nvgFill(vg);
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, width, height, 12.0f);
    nvgStrokeColor(vg, border);
    nvgStrokeWidth(vg, 1.0f);
    nvgStroke(vg);

    // 左侧状态点：小圆点，让通知看起来是「系统消息」而非一块贴纸。
    nvgBeginPath(vg);
    nvgCircle(vg, x + 16.0f, y + height * 0.5f, 3.5f);
    nvgFillColor(vg, dot);
    nvgFill(vg);

    Box::draw(vg, x, y, width, height, style, ctx);
}

Notification::~Notification() = default;

}; // namespace brls
