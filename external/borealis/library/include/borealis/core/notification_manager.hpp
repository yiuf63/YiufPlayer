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

#pragma once

#include <borealis/core/animation.hpp>
#include <borealis/core/box.hpp>
#include <borealis/views/label.hpp>
#include <string>
#include <vector>

// TODO: check in HOS that the animation duration + notification timeout are correct
namespace brls
{

class Notification : public Box
{
  public:
    explicit Notification(const std::string& text);
    ~Notification() override;

    // Muvik 补丁：通知浮层改成「暗色玻璃胶囊 + 状态点」，跟随主题色板，
    // 圆角 12 + 细描边；旧版是贴右上角的纯白硬边方框。
    void draw(NVGcontext* vg, float x, float y, float width, float height,
              Style style, FrameContext* ctx) override;

    Animatable timeoutTimer;

    // 取通知文案（文本输入态需要把已显示 Toast 转存到延后队列）。
    std::string getText() const;

  private:
    Label* label;
};

class NotificationManager : public Box
{
  public:
    NotificationManager();
    ~NotificationManager() override;

    void notify(const std::string& text);
    // 取走当前所有通知文案并移除（调用方决定何时重新显示）。
    std::vector<std::string> drainAll();
};

}; // namespace brls
