/*
    Copyright 2019-2021 natinusala
    Copyright 2019 p-sam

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

#include <borealis/core/bind.hpp>
#include <borealis/views/applet_frame.hpp>
#include <borealis/views/sidebar.hpp>
#include <functional>
#include <utility>
#include <vector>

namespace brls
{

typedef std::function<View*(void)> TabViewCreator;

// An applet frame containing a sidebar on the left with multiple tabs which content is showing on the right.
// Only one tab is kept in memory at all times : when switching, the current tab is freed before the the new one is instantiated.
class TabFrame : public Box
{
  public:
    TabFrame();

    void handleXMLElement(tinyxml2::XMLElement* element) override;

    void addTab(std::string label, TabViewCreator creator);

    // Muvik 补丁：带图标的标签页。icon 为 PNG 路径，空串等同不带图标。
    void addTab(std::string label, std::string icon, TabViewCreator creator);
    void setTabLabel(int position, const std::string& label);
    void focusTab(int position);

    // 以编程方式切换到第 position 个标签（0 起）。
    // focusTab() 只是把焦点移到侧边栏项，并不保证触发切换 ——
    // addTab 的回调要求目标项「获得焦点」才会真正加载内容。
    // 本方法先移动焦点，再显式触发一次，用于自动化测试与外部调用。
    void selectTab(int position);

    // Muvik 补丁：默认焦点应落在**内容区**，而不是侧边栏。
    //
    // 不覆写时继承 Box/View 的默认实现，返回的是「第一个可聚焦子视图」
    // —— 也就是侧边栏的第一项。后果是应用一启动、或切标签之后，
    // 焦点都停在 SidebarItem 上，而它的 A 键动作是「向右导航」
    // （sidebar.cpp:72），于是用户按 A 只会把焦点移进列表，打不开任何条目。
    //
    // 实测：自检里 currentFocus=brls::SidebarItem，按 A 后活动栈深度 1->1。
    View* getDefaultFocus() override;

    // 当前激活标签在侧边栏中的序号；无激活标签时返回 -1。
    int getActiveIndex() const;
    void clearTabs();
    void addSeparator();

    // Muvik 补丁：隐藏左侧 Sidebar（仅用顶部标签栏导航）。
    //
    // TabFrame 的 addTab 原本依赖 SidebarItem 的 activeEvent 创建内容。
    // 隐藏 Sidebar 后焦点无法落在不可见项上，因此这里改为显式激活：
    // selectTab / getDefaultFocus 直接走缓存的 creator 创建内容，并把焦点
    // 交给内容区默认焦点；内容区的 B 手势在不展示侧栏时交还给外层
    // （FileBrowserActivity 负责「返回上一级 / 退出确认」）。
    void setSidebarHidden(bool hidden);
    bool isSidebarHidden() const { return sidebarHidden; }

    static View* create();

  private:
    BRLS_BIND(Sidebar, sidebar, "brls/tab_frame/sidebar");

    View* activeTab = nullptr;
    int activeIndex = -1;
    bool sidebarHidden = false;
    std::vector<std::pair<std::string, TabViewCreator>> tabCreators;

    void activateTab(int position);
};

} // namespace brls
