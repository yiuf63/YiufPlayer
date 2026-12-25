# Borealis 修改记录

本目录下的 Borealis 为 Muvik 定制版本，基于
https://github.com/xfangfang/borealis 修改。

依据 Apache License 2.0 第 4(b) 条，此处声明对原始代码的修改内容。

原始许可证见同目录 `LICENSE`。

---

## 修改 1：GLFW 无显示器时的空指针崩溃

**文件**：`library/lib/platforms/glfw/glfw_video.cpp`

**问题**：`glfwGetVideoMode()` 在无可用显示器时返回 `NULL`（例如显示器休眠、
无头会话、远程桌面断开）。原代码未做判空即解引用 `mode->redBits` 等字段，
导致启动阶段直接 `SIGSEGV`（实测 macOS：`KERN_INVALID_ADDRESS at 0x100`）。

**修改**：在 `GLFWVideoContext::GLFWVideoContext()` 中增加判空，并提供
1920x1080@60 的默认 `GLFWvidmode` 作为回退值。

## 修改 2：全屏切换的空指针崩溃

**文件**：`library/lib/platforms/glfw/glfw_video.cpp`

**问题**：`GLFWVideoContext::fullScreen()` 在两个分支中同样对
`glfwGetVideoMode()` 的返回值未判空。

**修改**：
- 进入全屏时若无可用显示器，记录警告并保持窗口模式返回。
- 退出全屏时若无合法 `mode`，仅恢复窗口而不访问 `mode->width` 等字段。

---

以上修改均为健壮性加固，未改变 Borealis 的公开 API 或行为语义。

## 修改 3：新增 `postDrawHook` 帧末绘制回调

**文件**：
- `library/include/borealis/core/application.hpp`
- `library/lib/core/application.cpp`

**背景**：Borealis 的绘制流程是
`nvgBeginFrame() → view->frame() → nvgEndFrame()`。
nanoVG 是**命令缓冲**，`nvgEndFrame()` 时才真正提交 GL 命令。
因此若在 `view->draw()` 内直接调用 OpenGL 渲染（例如 libmpv 的
`mpv_render_context_render`），其输出会被随后提交的 nanoVG 命令覆盖，
表现为该区域一片纯色。

**修改**：在 `Application` 中新增静态成员 `postDrawHook`（`std::function<void()>`），
在 `nvgEndFrame()` 之后、`VideoContext::endFrame()`（交换缓冲）之前调用。

```cpp
nvgEndFrame(Application::getNVGContext());

if (Application::postDrawHook)
    Application::postDrawHook();

Application::platform->getVideoContext()->endFrame();
```

**兼容性**：默认值为 `nullptr`，不设置时行为与原始版本完全一致，
对上游代码零影响。

**限制**：单个回调，只能服务一个需要帧末绘制的模块。
若将来需要多路同时输出，应改为回调列表。

---

## 修改 4：TabFrame 新增 `selectTab()` / `getActiveIndex()`

**文件**：
- `library/include/borealis/views/tab_frame.hpp`
- `library/lib/views/tab_frame.cpp`

**背景**：`TabFrame` 没有「以编程方式切换到第 N 个标签」的公开接口。
现有的 `focusTab(position)` 只是 `Application::giveFocus(sidebar->getItem(position))`，
而 `addTab` 注册的切换回调要求目标项**真正获得焦点**才会加载内容 ——
仅移动焦点在某些时序下不足以触发内容切换。

这导致无法用脚本验证各标签页的渲染，也无法在崩溃恢复后回到上次的标签。

**修改**：

```cpp
void selectTab(int position);   // 移动焦点到指定标签，触发内容加载
int  getActiveIndex() const;    // 返回当前标签序号，无激活时为 -1
```

`getActiveIndex()` 的值在 `addTab` 的内容创建回调里同步更新，
用私有成员 `activeIndex` 保存，不引入额外状态查询。

**兼容性**：纯新增接口，不影响现有调用方的行为。

---

## 修改 4b：`selectTab()` 把焦点继续送入内容区

**文件**：`library/lib/views/tab_frame.cpp`

**背景**：上游 `selectTab()` 只把焦点移到 `SidebarItem` 上，
而 `SidebarItem` 的 A 键动作是「向右导航」（`sidebar.cpp:72`）。
结果用户切到某标签后按 A，只是把焦点移进列表，**必须再按一次**
才真正选中条目 —— 表现为「点视频没反应」。

**修改**：内容加载后把焦点交给内容区的默认焦点。

```cpp
Application::giveFocus(item);
if (this->activeTab)
    if (View* target = this->activeTab->getDefaultFocus())
        Application::giveFocus(target);
```

**兼容性**：只影响 `selectTab()` 的调用方（本项目与验证脚本）。
侧边栏仍可用 LEFT 键返回。

---

## 修改 6：内存安全修复（`application.cpp` / `view.cpp` / `tap_gesture.cpp`）

**背景**：点击列表项偶发 `EXC_BAD_ACCESS`。根因分散在多处，
共同点是「事件/焦点持有的裸指针在视图销毁后仍被解引用」。

**修改**：

1. **已销毁视图登记表** `Application::markViewDead/isViewDead`
   - `View::~View()` 登记地址；手势回调、`giveFocus`、`processInput`
     解引用前查表。
   - 不能用 `view->getParent()` 之类的方法做检查 ——
     在已释放对象上调用任何方法都是未定义行为。

2. **`giveFocus(nullptr)` 现在真的会清空焦点**
   - 上游把赋值关在 `newFocus != nullptr` 分支里，
     导致 `View::~View()` 的焦点自查成为死代码，`currentFocus` 永久悬垂。
   - 同时 `oldFocus` 解引用前增加存活检查。

3. **`frame()` 与 `popActivity()` 的裸解引用**
   - `currentFocus->frameHighlight()`、`focusStack.back()`
     均可能指向已销毁视图，补判死。

4. **`processInput()` 复用触摸起点前查存活**
   - START 时保存的 `TouchState::view` 在 END 前可能已被
     `clearViews()` 销毁并 `delete`。

5. **新增 `Application::injectButton()`**
   - 供功能冒烟测试注入真实按键（走 `handleAction` 全链路）。

**兼容性**：全部为防御性改动，不改变正常路径行为。

---

## 修改 5：`Application::getTopActivity()`（`application.hpp`）

**日期**：随项目第 35 轮提交

**动机**：`Dialog::open()` 的实现是 `pushActivity(new Activity(dialog))`。
对话框打开后，原先的播放器视图**仍在 Activity 栈里**，其 `draw()` 仍在执行，
`postDrawHook` 依然生效。而 mpv 的画面是直接 glBlit 到帧缓冲、画满整个窗口的，
会在 `nvgEndFrame()` 之后把包括对话框在内的整套 UI 整屏盖掉。

实测：按 ↑ 打开播放列表，对话框确实已 `open()`（日志可见），
但画面亮像素仅 0.07%，与不开对话框时完全相同 —— 用户完全看不到任何反应。
音轨、字幕等所有播放器内对话框都受此影响。

修复需要在 `postDrawHook` 里判断「本视图所属 Activity 是否仍是栈顶」，
但 `activitiesStack` 是 private 成员，业务代码无法访问。

**修改**（纯新增只读接口）：

```cpp
static Activity* getTopActivity()
{
    return activitiesStack.empty() ? nullptr : activitiesStack.back();
}
```

**兼容性**：纯新增接口，不改变任何现有行为。

**验证**：`tests/tools/verify_ui.py --only dialog`
——有对话框 1.36% vs 无对话框 0.071%（19 倍差异），已能失败验证。

---

## 修改 7：EditTextDialog 内置手柄屏幕虚拟键盘（Full Controller Support）

**文件**：
- `library/include/borealis/views/edit_text_dialog.hpp`
- `library/lib/views/edit_text_dialog.cpp`
- `library/lib/platforms/glfw/glfw_ime.cpp`
- `library/lib/platforms/sdl/sdl_ime.cpp`
- `library/lib/platforms/desktop/steam_deck.cpp`

**背景**：
在掌机或大屏电视连接手柄的场景下，原版 `EditTextDialog` 仅包含文本显示框与按键提示，缺少屏幕软键盘控件，完全依赖实体键盘或外部系统输入法。在无键盘的纯手柄环境下（如客厅电视、Steam Deck 桌面模式或非 Steam 环境），用户无法完成任何文本输入（搜索元数据、配置 WebDAV 路径等），无法满足 Steam 官方“完全支持控制器”（Full Controller Support）的硬性准则。此外，原版 `steam_deck.cpp` 硬编码了 `/home/deck/.steam/steam.pipe` 路径，在非 deck 用户名或非 SteamOS 环境下均会静默失效。

**修改**：
1. **多模式屏幕虚拟键盘**：在 `EditTextDialog` 内部集成 QWERTY 软键盘容器，提供三种布局模式（小写字母/数字、大写字母/数字、特殊符号与 Web 常用短语），每个按键均为可聚焦视图。
2. **手柄专属键位映射**：
   - 方向键 / 左摇杆：在虚拟键盘键位间离散导航焦点；
   - Ⓐ 键：输入高亮键位的字符；
   - Ⓑ 键：取消并关闭对话框；
   - Ⓧ 键：退格删除（全局生效，无需移动焦点）；
   - Ⓨ 键：快捷插入空格（全局生效）；
   - LB / RB 键：左/右移动文本光标；
   - START 键（☰）/ 点击「完成」：提交输入。
3. **IME 抽象桥接**：在 `GLFWImeManager` 与 `SDLImeManager` 中对接软键盘派发的 `insertTextEvent`、`clearEvent` 与 `cursorMoveEvent`，实体键盘输入、剪贴板粘贴与手柄软键盘无缝并存。
4. **Steam Pipe 多路径兼容**：在 `steam_deck.cpp` 中自适应探测 `$HOME/.steam/steam.pipe`、`$HOME/.local/share/Steam/steam.pipe`、`/home/deck/.steam/steam.pipe` 与 `/tmp/steam.pipe`，并在管道不可达时自动回退为命令行拉起 Steam OSK。

**兼容性**：不破坏实体键盘原有按键输入与粘贴逻辑，对上层业务调用完全透明。

---

## 修改 8：滚动视图焦点自愈与空焦点死锁修复（Focus Self-Healing & Natural Scrolling Focus Fix）

**文件**：
- `library/lib/views/scrolling_frame.cpp`
- `library/lib/views/tab_frame.cpp`
- `library/lib/core/application.cpp`
- `library/include/borealis/core/logger.hpp`

**背景**：
在手柄控制模式下，原版存在多处致命的焦点丢失逻辑缺陷，导致控件完全无法被手柄选中：
1. **findTopMostFocusableView 误判不可聚焦元素**：原版仅校验 `inscribed(frame)`，未校验 `focusCheck->isFocusable()`。当列表顶部为不可聚焦元素（如标题栏 `SectionHeader` 或空白提示 `EmptyState`）时，会将其误判为焦点返回。随后的 `giveFocus` 将其子树默认焦点（nullptr）赋给 `currentFocus`，导致焦点直接被置空。
2. **ScrollingFrame 自然滚动边界过度约束**：原版使用全包围 `inscribed()`，导致横向百分比卡片由于滚动条宽度或亚像素舍入被判定为「出界」，每帧强行触发焦点重夺循环。
3. **Application::navigate 无焦点自愈能力**：原版 `navigate()` 当 `currentFocus == nullptr` 时直接退出，一旦任何界面切换或销毁导致焦点短暂置空，手柄方向键和摇杆立刻变砖，永久卡死在无焦点死角。
4. **giveFocus 传入非聚焦视图清空焦点**：原版在传入非空但不可聚焦的视图时会将 `currentFocus` 冲为 nullptr。

**修改**：
1. **findTopMostFocusableView 深度寻焦**：增加 `!focusCheck->isFocusable()` 循环下探，只有找到真正可聚焦控件才返回；未找到时回退到 `contentView->getDefaultFocus()`，绝不返回不可聚焦控件。
2. **ScrollingFrame 垂直可见性判定**：垂直滚动容器只判定垂直边界（带 1px 浮点容差），并在 `getDefaultFocus()` 中优先返还内容区可聚焦首项。
3. **navigate 焦点全自动自愈**：当 `currentFocus == nullptr` 时，方向键与摇杆导航自动从栈顶 Activity 获取默认焦点接管，彻底杜绝死锁。
4. **giveFocus 防御性守卫**：传入非空但不可聚焦视图时不破坏已有焦点。
5. **popActivity 焦点栈健全性加固**：清理已销毁的失效焦点栈项时防止 double pop，且在焦点栈为空或失效时，向待展示 Activity 请求 `getDefaultFocus()` 自动接管，确保退出弹窗或二级页面后焦点必能复位。
6. **Logger 日志即时刷新**：`fflush(logOut)` 扩大至全平台，使 systemd/journal 管道日志无延迟输出。

---

## 修改 9：TabFrame 标签文本动态更新（setTabLabel）

**文件**：
- `library/include/borealis/views/tab_frame.hpp`
- `library/lib/views/tab_frame.cpp`

**背景**：
在运行时动态切换语言（i18n）时，`TabFrame` 左侧侧边栏已添加的标签文本需要随之刷新。原版没有暴露修改已添加条目文本的接口。

**修改**：
- 增加 `TabFrame::setTabLabel(int position, const std::string& label)`，通过 `sidebar->getItem(position)->setLabel(label)` 动态更新侧边栏对应标签的显示文本。

---

## 修改 10：侧边栏与单元格标签单行约束与越界保护（singleLine 保护）

**文件**：
- `library/lib/views/sidebar.cpp`
- `library/lib/views/cells/cell_detail.cpp`
- `library/lib/views/cells/cell_radio.cpp`

**背景**：
1. `SidebarItem`、`DetailCell` 和 `RadioCell` 的高度是固定行高（`@style/brls/sidebar/item_height`，如 56px），且无剪裁区域。
2. 原始 XML 模板中子项 `Label` 均未声明 `singleLine="true"`。
3. 当多语言（如英文 History、Settings 或长标题）文本宽度超过条目可用可用宽度时，Label 测算判定 `isWrapping = true`，自动将超长文字换行至第 2 行。
4. 由于固定行高并未随之扩展，折到第 2 行的文字直接在当前卡片下方绘制，竖向侵入下方下一个条目（例如 History 折下来的字母 'y' 绘制在 Settings 区域内）。

**修改**：
- 在 `sidebarItemXML` 中的 `brls/sidebar/item_label` 显式增加 `singleLine="true"`。
- 在 `detailCellXML` 中的 `title` 与 `detail` 显式增加 `singleLine="true"`。
- 在 `radioCellXML` 中的 `title` 显式增加 `singleLine="true"`。
- 结合 Borealis Label 的 `autoAnimate` 机制：当文本超出可用宽度时，失焦状态安全显示省略号（`...`），获得焦点时自动平滑左右跑马灯滚动，从根本上杜绝竖向折行越界重叠。

---

## 修改 11：支持全量 16 个 GLFW 控制器插槽与加载 Steam `SDL_GAMECONTROLLERCONFIG`

**文件**：
- `library/lib/platforms/glfw/glfw_input.cpp`

**背景**：
1. **插槽上限截断（GAMEPADS_MAX = 5）**：
   原版 GLFW 输入管理器沿用了 Switch 平台的宏定义 `#define GAMEPADS_MAX 5`，轮询与状态合并仅处理 `0 <= i < 5`。
   在 Linux / Steam Deck 环境下，系统按照 `/dev/input/event*` 顺序扫描输入设备，由于触控屏、陀螺仪、虚拟输入设备等在早期被识别为具有 `EV_ABS` 的摇杆设备，外接手柄（蓝牙或 USB 接入的 Xbox、DualSense、Switch Pro、八位堂等）极易被分配到 `jid >= 5` 的插槽，导致被 Borealis 完全忽略而无法控制。
2. **缺少 Steam 动态控制器映射加载**：
   Steam 在游戏启动以及接入控制器时，会通过环境变量 `SDL_GAMECONTROLLERCONFIG` 动态注入手柄的 SDL 映射。原版仅加载静态 `gamecontrollerdb.txt`，未读取环境变量。若外接手柄或 Steam 虚拟控制器的 GUID 不在静态文件中，`glfwJoystickIsGamepad(jid)` 返回 false，所有按键均读出为 0。

**修改**：
1. 在 `GLFWInputManager` 构造函数中增加从环境变量读取并注入 `SDL_GAMECONTROLLERCONFIG`（通过 `glfwUpdateGamepadMappings`）。
2. 在 `glfwJoystickCallback` 的 `GLFW_CONNECTED` 事件中动态重新加载 `SDL_GAMECONTROLLERCONFIG`，确保热插拔手柄能即时获得按键映射。
3. 将手柄检测和状态轮询上限从硬编码的 `GAMEPADS_MAX`（5）扩展到 `GLFW_JOYSTICK_LAST`（15），遍历全量 16 个插槽并跳过未连接设备（`!glfwJoystickPresent(i)`）。
4. `getControllersConnectedCount()` 改为遍历全量插槽统计真实连接数，避免硬编码断言。
5. 在 `updateControllerState` 中为缺少 SDL Gamepad 映射的手柄（如特定八位堂、D-Input 模式、第三方摇杆）增加底层原始按键、十字方向键 (Hats) 与模拟轴 (Axes) 的通用回退解析，杜绝手柄完全失控的情况。
6. 在 `updateUnifiedControllerState` 中增加手柄输入（按键/摇杆）对 `Application::setActiveEvent(true)` 的调用，确保手柄操作能即时唤醒主循环并维持全帧率交互，不被节能休眠机制挂起。

---

## 修改 12：触摸与按键无缝平滑切换，杜绝手柄/遥控器吞键与失控

**文件**：
- `library/lib/core/application.cpp`

**背景**：
原版 Borealis（基于 Nintendo Switch 触屏+JoyCon 体验设计）在检测到触摸或鼠标指针移动时，会将 `InputType` 置为 `InputType::TOUCH`。
随后当用户按下手柄按键（`BUTTON_A`）或使用方向键导航（`navigate`）时，原版逻辑在 `handleAction` 与 `navigate` 中直接执行了 `return false;` 或 `return;`，将这一次输入指令完全丢弃（仅用来切换输入状态模式）。
在 macOS / 桌面多外设环境（如轻微鼠标抖动、触控板静电微电平）或 Android 电视遥控器交互场景中，这会导致手柄/遥控器的第一次甚至连续多次按键被静默丢弃（表现为按键无响应、手柄变砖、OSD 消失后按手柄无法唤醒）。

**修改**：
- 在 `Application::handleAction` 与 `Application::navigate` 中，当检测到从 `InputType::TOUCH` 切换为按键交互时，将输入模式恢复为 `InputType::GAMEPAD`，并直接向下继续分发执行该按键或导航动作，严禁丢弃用户按键。

---

## 修改 13：按键提示图表禁止重复 mapControllerState，杜绝 Switch/任天堂手柄提示倒错

**文件**：
- `library/lib/views/hint.cpp`

**背景**：
原版 Borealis 的 `Hint::getKeyIcon` 在未传入 `ignoreKeysSwap` 时调用了 `InputManager::mapControllerState(button)`。
然而 `Application::mainLoop` 中早已根据 `isSwapInputKeys()` 将硬件底层按键映射到了标准逻辑按钮（如物理标记 A 键对应 `BUTTON_A`，物理标记 X 键对应 `BUTTON_X`）。
在 `getKeyIcon` 中再次调用映射导致逻辑发生二次反转：
- `BUTTON_A` 确定动作的屏幕提示变成了 `[B]`（字体字形 `\uE0E1`），键盘提示变成了 `Esc`；
- `BUTTON_B` 返回动作的屏幕提示变成了 `[A]`；
- `BUTTON_X` 选项动作的屏幕提示变成了 `[Y]`；
- `BUTTON_Y` 字幕动作的屏幕提示变成了 `[X]`。
在任天堂/Switch 布局掌机（如 TrimUI Smart Pro、Switch）上，用户按照屏幕提示按下对应字母的物理按键时，实际触发了相反的操作。

**修改**：
- 移除 `Hint::getKeyIcon` 中的二次 `mapControllerState`，使 `BUTTON_A/B/X/Y` 提示字形严格与物理丝印和逻辑动作保持统一。

---

以上修改均为健壮性加固或可选的扩展点，未改变 Borealis 现有公开 API 的语义。

---

## 修改 15：EditTextDialog 的焦点与取值

**文件**：
- `library/lib/views/edit_text_dialog.cpp`
- `library/include/borealis/views/edit_text_dialog.hpp`

**背景**：`EditTextDialog` 是一个功能完整的 446 行手柄软键盘（三页布局、
URL 快捷短语、B 取消 / X 退格 / Y 空格 / LB·RB 移光标 / START 提交），
但 **DesktopPlatform::getImeManager() 返回的是 DesktopImeManager**，
其 `openForText` 实现为 `std::getline(std::cin)` —— 在 Steam 游戏模式下
没有终端可读，会永久阻塞。于是 `EditTextDialog` 从未被任何代码调用过，
是死代码，两个缺陷因此一直没被发现。

**问题 1：焦点落在容器上，方向键无法在键位间移动**

XML 里根 Box 写了 `focusable="true"`，而 `open()` 调用
`giveFocus(getDefaultFocus())`，于是焦点停在整个对话框上。
用户按方向键，焦点在容器内不动 —— 软键盘完全不可用。

实测（接入后跑冒烟测试）：

```
FAIL  按右方向键后焦点变化
前=brls::EditTextDialog (id="brls/container")
后=brls::EditTextDialog (id="brls/container")
```

**修改**：`focusable="true"` → `"false"`。焦点交给内部的按键（它们本来就
`setFocusable(true)`）。

**问题 2：提交事件不传值**

`submitEvent` 是 `Event<>`（不带参数），提交时调用方拿不到用户输入的
字符串，而 `content` 是 private。

**修改**：头文件增加 `const std::string& getText() const`。

**验证**：接入后冒烟测试 4 项全过（弹出不阻塞 / 方向键移动焦点 /
A 输入 / B 取消并退出）。

---

## 修改 16：通知浮层压住顶栏状态条

**文件**：`library/lib/core/notification_manager.cpp`

**问题**：`NotificationManager` 的 y 坐标默认是 0，即贴着窗口最顶部。
本项目的顶栏右上角放了时间 / 电量 / 无线图标（`StatusStripView`），
于是通知一出现就与状态条叠字。

实测截图（`MUVIK_START_TAB=0` 抓帧）：通知「媒体库扫描完成」
直接盖在「01:07」和无线图标上，两行都读不清。

这不是只在测试时出现的问题 —— 用户每次扫描完成、每次
`Application::notify()` 都会看到。

**修改**：构造时把 `translationY` 设为 `brls/applet_frame/header_height`，
让通知从顶栏下沿开始排列。

**顺带发现**：这个缺陷是靠「UI 一致性检查误判」暴露出来的。
我写的一致性检查原本要把状态条的亮像素统计出来，结果通知正好压在
统计区域里 —— 没有状态条的页面也显示 9.17%，误判为通过。
查误判原因时才发现通知遮挡本身是真实缺陷。

**验证**：修复后抓帧，`01:12`、无线、电量均清晰无遮挡；
把 `attachStatusStrip` 从某个页面去掉后，一致性检查报
`亮像素 0.00%` 并失败。

---

## 18. `glfw_input.cpp`：手掌机输入诊断（只加日志，不改行为）

**位置**：`library/lib/platforms/glfw/glfw_input.cpp`，`updateControllerState()` 开头

**原因**：Steam Deck 上「手柄完全没反应」时无法从日志判断是哪一环出问题：

- 窗口没有焦点 → `if (!glfwGetWindowAttrib(window, GLFW_FOCUSED)) return;`
  会**静默早退**，一个日志都不打
- GLFW 枚举不到手柄 → 同样没有痕迹
- Steam Input 把设备截走 → 同上

三者现象完全一样，只能靠猜。

**修改**：在早退之前打印一次「焦点状态 + 手柄插槽数 + 每个插槽的名字」，
**只在状态变化时打印**（静态变量记住上次值），不会每帧刷屏。

**影响**：纯日志，不改任何输入行为。修复后可以从日志直接区分
「没焦点」「没枚举到设备」「有设备但按键没触发」三种情况。

**验证**：日志里能看到
`[INPUT] window focused=1 joysticks=1` / `[INPUT]   slot 0 = ...`。

---

## 19. `glfw_input.cpp`：手柄输入不再受窗口焦点门禁

**位置**：`library/lib/platforms/glfw/glfw_input.cpp`，`updateUnifiedControllerState()`

**现象**（Steam Deck 实机，Steam 游戏模式）：

```
[INPUT] window focused=0 joysticks=1
[INPUT]   slot 0 = Microsoft X-Box 360 pad 0
```

手柄枚举到了，但 `focused` 恒为 0。原代码开头是：

```cpp
if (!glfwGetWindowAttrib(window, GLFW_FOCUSED))
    return;   // ← 手柄输入整体被丢弃
```

表现是「界面能看，但方向键/ABXY 全无反应」——用户会认为手柄坏了。

**根因**：gamescope 合成器下 GLFW 的 `GLFW_FOCUSED` 属性不成立。
掌机上窗口永远是唯一的、前台的那个，焦点过滤对**手柄**毫无意义。

**修改**：

- 手柄：不再要求焦点，始终读取
- 键盘：仍然要求焦点（避免后台窗口抢按键）

```cpp
const bool windowFocused = glfwGetWindowAttrib(window, GLFW_FOCUSED) != 0;
// ... 照常遍历 joystick 插槽 ...
const bool keyboardUsed = windowFocused && ( ... );
```

**验证**：Deck 上 `[INPUT]` 日志确认 `focused=0`；改后手柄可用。
本地冒烟测试改动前后失败项数一致（3 项，均为测试素材缺失），
确认未引入回归。

---

## 20. 允许用环境变量关闭 soft fullscreen（Overlay 兼容）

**文件**：`library/lib/platforms/glfw/glfw_video.cpp`

### 为什么

`glfwWindowHint(GLFW_SOFT_FULLSCREEN, 1)` 原本硬编码。这个 hint 在
X11 下会把 `NET_WM_BYPASS_COMPOSITOR` 设为 **2**（direct scanout）：

```c
const unsigned long value = _glfw.hints.window.softFullscreen ? 2 : 1;
XChangeProperty(..., _glfw.x11.NET_WM_BYPASS_COMPOSITOR, ...);
```

（`extern/glfw/src/x11_window.c:368`）

省资源，但 direct scanout 理论上会让合成器无法叠加别的层 ——
**Steam Overlay 就是一个叠加层**。若真冲突，表现是「按 Steam 键没反应」。

### 为什么要加开关而不是直接改默认值

- 默认值是上游行为，改了会影响所有使用 borealis 的场景
- 走 direct scanout 对掌机续航有实际好处，不该无条件放弃
- **本机验证不了**：macOS 走 cocoa 分支，X11 那段代码根本不执行

所以保守做法是保留默认、留一个逃生开关：

```bash
MUVIK_NO_SOFT_FULLSCREEN=1 ./yiufplayer
```

### 验证

两个分支各跑一次，均正常启动并抓帧成功（rc=0）。
真正的 Overlay 行为要在 Deck 上按 Steam 键才能确认。

---

## 21. 暴露 `shutdownActivities()`（退出时清理 Activity 栈）

### 改了什么

`application.hpp` 的 public 区加一行转发：

```cpp
static void shutdownActivities() { clear(); }
```

`clear()` 本来就是私有的静态方法，作用是逐个 `willDisappear()` + `delete`。

### 为什么

`main()` 里「抓帧测试完成后 break」这条退出路径会**绕过**
`Application::exit()`，于是：

1. Activity 栈里的对象不析构
2. `Activity::~Activity()` 调 `contentView->freeView()`
   → `Application::addToFreeQueue()`
3. 删除池里的 View 由 `Application::exit()` 负责 `delete`
4. 没走 `exit()` → 池子没清 → `MPVPlayerView` 析构永不执行

具体后果：播放器析构函数里那次「补存播放进度」不执行，
测试路径下 `history.dat` 里没有任何记录。

### 影响范围

**只影响测试路径。** 生产环境的退出都会经过 `Application::exit()`：
- 用户关窗 → `mainLoop()` 返回 false → 内部调 `exit()`
- 收到 SIGTERM → 显式 shutdown 后 break（也走 exit）

实测 SIGTERM 退出后 `history.dat` 记录正确（`5|60`），
所以这不是用户可见的缺陷，而是**测试观察不到真实行为**的问题。

### 只调 `clear()` 不够（第二轮修正）

第一版写成 `{ clear(); }`，改完实测**析构函数仍然不执行**。原因：

- `Activity::~Activity()` 对 contentView 调的是 `freeView()`
- `freeView()` 只是 `addToFreeQueue(this)` —— **不立即 delete**
- 真正的 delete 在主循环每帧开头（`application.cpp:212`）
- 而我们已经退出主循环，那一帧永远不会到来

所以还必须清删除池，与 `Application::exit()` 里的做法保持一致：

```cpp
static void shutdownActivities()
{
    clear();
    for (auto* v : deletionPool) { if (v) delete v; }
    deletionPool.clear();
}
```

改完后实测，抓帧路径也能写出 `history.dat`：

```
[EXIT] 析构保存: path=/tmp/durmedia/A.mp4 pos=2 dur=60
```

### 没有改上游逻辑

只是把已有的私有 `clear()` 暴露出来 + 复用 `exit()` 里同样的删除池清理，
没有修改任何上游行为。


---

## 22. TabFrame 支持隐藏侧边栏（`setSidebarHidden`）

**文件**：`library/include/borealis/views/tab_frame.hpp`、
`library/lib/views/tab_frame.cpp`

**背景**：本项目导航统一为顶部标签栏（`src/view/top_tab_bar.cpp`），
旧版本同时显示左侧 Sidebar 与顶栏胶囊标签，同一屏两套导航、两套高亮。
要在保留 `TabFrame` 切页内容生命周期（切 Tab 会 delete 旧内容，见
`AGENTS.md` 陷阱 2）的前提下隐藏侧栏，上游没有这个开关。

**修改**：
- 新增 `setSidebarHidden(bool)`：侧栏 `Visibility::GONE` 且宽度 0；
  内容创建缓存进 `tabCreators`，`activateTab()` 可直接创建内容并更新
  `activeIndex`；
- `selectTab` / `focusTab` / `getDefaultFocus` 在侧栏隐藏时直接激活内容，
  `selectTab` 末尾把焦点交给内容区默认焦点；
- 侧栏隐藏后内容区 B 键动作返回 `false`，交还宿主 Activity 处理
  （文件夹返回 / 退出确认）；
- `setTabLabel` 同步更新缓存里的标签文本；
- `clearTabs` 清理 `tabCreators`。

**兼容性**：默认 `sidebarHidden = false`，未调用 `setSidebarHidden(true)`
时行为与上游一致。

---

## 23. 对话框面板 / 按钮焦点现代深色样式

**文件**：`library/lib/views/dialog.cpp`、`library/lib/views/button.cpp`

**背景**：旧对话框面板用 `@theme/brls/background`（页面底色），与遮罩糊成
一片；圆角 4、描边无；聚焦按钮是一条满宽高饱和纯色（旧主题把
`brls/highlight/background` 写成带 alpha 的颜色，而 `View::drawHighlight()`
用 `highlightAlpha` 覆盖其 alpha，结果整块实心强调色）。

**修改**：
- `dialogXML`：面板圆角 18、1px `@theme/brls/dialog/border` 描边、
  `@theme/brls/dialog/background` 抬升表面；底部按钮圆角 12、内边距 18；
- `Button::onFocusGained()`：聚焦文字色优先取主题
  `brls/highlight/text`（缺失时退回白色），避免浅色焦点胶囊上白字。

**兼容性**：新增的主题键有 try/catch 兜底；未定义新键的旧主题行为不变。

---

## 24. 通知浮层改为暗色玻璃胶囊

**文件**：`library/include/borealis/core/notification_manager.hpp`、
`library/lib/core/notification_manager.cpp`

**背景**：旧 `Notification` 用 `ViewBackground::BACKDROP`（纯白硬边矩形），
与新版暗色 UI 冲突；且默认贴窗口最顶部压住右上角状态条（见修改 16）。

**修改**：
- 自绘 `Notification::draw()`：主题 `surface` 底（94% 不透明）+ 12 圆角
  + 1px `outline` 描边 + 左侧 accent 小圆点；文字用主题 `text` 色；
- 通知从顶栏下沿 +8px 开始排列，右上角留出状态条空间。

**兼容性**：仅影响通知外观与位置，`notify()` 的定时/动效逻辑不变。

---

## 25. 底栏 Hint 改为紧凑自绘胶囊

**文件**：`library/include/borealis/views/hint.hpp`、
`library/lib/views/hint.cpp`

**背景**：旧 `hintXML` 固定键帽 25.5px + 文案 21.5px + 每组左右 16px
内边距，主界面底栏塞 8 组提示，视觉重量压过内容。仅改样式度量无法改 XML
内联字号，且 Hint 属于 `external/` 不能依赖项目头文件。

**修改**：
- `Hint` 改为自绘 `draw()`：键帽 22×20 圆角 5 + 1px 描边，文案 13.5px，
  组内间距 5px；颜色全部从主题 key（`brls/button/default_enabled_background`、
  `brls/header/border`、`brls/text`、`brls/sidebar/inactive_item`）读取；
- 构造时隐藏原 XML 子 Label（尺寸 0 不参与布局），用 nanoVG 实测宽度
  设置自身 Yoga 宽度（高 34、左右 margin 8）；
- 原有 `action`、`TapGestureRecognizer` 与 disabled 逻辑不变。

**兼容性**：仅影响底栏提示观感；动作触发与无障碍/触摸路径不变。


---

## 26. 桌面键鼠输入 / 文本输入 / 键鼠提示图元（Muvik 补丁）

**文件**：
- `library/include/borealis/core/input.hpp`、`library/lib/core/input.cpp`
- `library/include/borealis/core/application.hpp`、`library/lib/core/application.cpp`
- `library/include/borealis/platforms/glfw/glfw_input.hpp`、`library/lib/platforms/glfw/glfw_input.cpp`
- `library/lib/platforms/glfw/glfw_ime.cpp`
- `library/include/borealis/views/edit_text_dialog.hpp`、`library/lib/views/edit_text_dialog.cpp`
- `library/lib/views/hint.cpp`
- `library/include/borealis/views/scrolling_frame.hpp`

**背景**：上游桌面端把键盘按键与鼠标左/右键并入虚拟手柄状态
（`updateUnifiedControllerState` 用 `glfwGetKey` / `glfwGetMouseButton` 直接 OR 进
controller buttons），且鼠标事件被当作 `InputType::TOUCH` 处理，导致：
- 手柄模式与键鼠模式无法区分，底栏永远显示手柄图元；
- 鼠标点击被当作触摸，悬停不能聚焦；右键没有返回；
- 键盘字符回调未接入可用的字符事件，且全局键盘映射只有全屏/方向键；
- `EditTextDialog` 没有文本输入态，全局快捷键会抢走打字按键；
- `ScrollingFrame` 不响应鼠标滚轮。

**修改**：

1. **输入类型新增 `InputType::MOUSE`**，`setInputType` 同步刷新提示栏；
   `Hint::getKeyIcon` 在 KEYBOARD / MOUSE 下输出 `Enter`/`Esc`/`Q`/`E` 或
   `LMB`/`RMB`/`MMB`（中文 `左键`/`右键`/`中键`），并在键鼠模式下跳过
   `BUTTON_BACK` 的无效提示。
2. **`Application::processInput`**：
   - 桌面鼠标移动/按键/滚轮不再走触摸路径；真实指针位置只在有鼠标事件时更新；
   - 鼠标移动时按 `hitTest` 向上查找可聚焦父视图并 `giveFocus`（悬停聚焦），
     排除已裁剪出 `ScrollingFrame` 的视图；静止鼠标或手柄导航不会抢焦点；
   - 左键/中键/右键保留 `MouseState` 手势分发（Tap/Pan/Scroll）；
   - 右键 `START` 映射为 `injectButton(BUTTON_B)`，中键映射为
     `injectButton(BUTTON_X)`；
   - 新增 `getMousePosition` / `getMouseLastActivityUsec` / `isMouseIdleForMs`、
     `pushTextInput` / `popTextInput` / `isTextInputActive` 文本输入计数；
   - 新增仅测试用的 `injectRawMouse`（按住按钮时跨帧保持）与
     `injectKeyState`；`InputManager` 新增 `setCursorVisible` 与
     `getKeyboardCharInputEvent`；`KeyState` 新增 `repeated`（用于过滤按住重复触发的开关类动作）。
3. **GLFW 输入**：
   - `updateUnifiedControllerState` 不再把键盘/鼠标 OR 进手柄按键，
     只处理真实手柄并上报手柄输入源；键盘 `keyboardCallback` 上报键盘输入源并标记
     `repeated`；`GLFWImeManager` 的 `char_callback` 始终触发字符事件；
   - `GLFWInputManager` 实现 `setCursorVisible`（`GLFW_CURSOR_NORMAL/HIDDEN`），
     鼠标非锁定时计算真实指针位移，滚轮用真实偏移。
4. **`EditTextDialog`**：构造时 `pushTextInput()`、提交/取消/析构 `popTextInput()`；
   新增 `requestSubmit()` / `requestCancel()`；注册物理键盘 Enter / Esc /
   方向键 / Home / End 动作；屏幕键盘每个按键挂 `TapGestureRecognizer`，
   支持鼠标/触摸点击。
5. **播放器鼠标交互**：`MPVPlayerView::updateMouseInteraction()` 检测指针移动
   自动显示 OSD，停止移动约 2.5 秒后隐藏指针（`setDrawCoursor(false)`），
   退出播放页恢复指针（手柄模式保持隐藏）；新增 `stepPlaybackSpeed` 与静音状态。
6. **ScrollingFrame**：`getContentHeight()` 改为 public（仅供滚轮/测试判断可滚动高度，
   不改变滚动逻辑）。

**兼容性**：手柄路径仍走 `injectButton` / `handleAction`，未改变手柄动作语义；
触摸仍按原手势路径处理；键盘/鼠标仅在桌面平台被识别为独立输入源。


---

## 27. 屏幕软键盘焦点键对比度、居中面板与对话框主题文字色

**文件**：`library/include/borealis/views/edit_text_dialog.hpp`、
`library/lib/views/edit_text_dialog.cpp`

**问题**：屏幕键盘按键由裸 `Box + Label` 构成，Label 固定用 `brls/text`。
主题的焦点高亮底色 `brls/highlight/background` 在深色主题是近白色，
于是选中键变成「白底白字」，字母完全看不见；浅色主题焦点底是强调蓝，
固定深色文字对比也不足。「完成」主键未聚焦时也是浅蓝底 + 白字，深色主题难读。
另外键盘对话框标题固定 `#FFFFFF`、面板用页面背景色，浅色主题会白底白字。

**修改**：
- 新增内部 `KeyboardKey : public Box`，每帧按状态取文字色：
  聚焦 → `brls/highlight/text`；未聚焦主键（完成）→
  `brls/button/primary_enabled_text`；其他 → `brls/text`。主题切换后下一帧
  自动更新，不依赖一次性的焦点回调；同时保留点击动作与鼠标/触摸 TapGesture。
- `KeyboardKey::draw` 支持 `MUVIK_KEYBOARD_DEBUG` 输出焦点键矩形（自检用）。
- 键盘对话框标题改用 `@theme/brls/text`，面板改用
  `@theme/brls/dialog/background`，输入计数改用 `@theme/brls/header/subtitle`。
- 新增 `EditTextDialog::setKeyboardMode(int)` / `setDebugKeyFocus(bool)`
  （供打开前的布局切换与自检日志使用，不改变正常输入流程）。
- 面板在背景容器内垂直居中（`justifyContent="center"` + 上下 24 安全距）、
  圆角 18，标题移入面板内部左上；不再贴屏幕顶部或悬在背景导航上。

**兼容性**：默认字母布局/焦点流程不变；仅在绘制阶段按主题计算 Label 文字色，
不影响手柄 A/B/X/Y、物理键盘输入、Shift/符号切换与提交/取消路径。


## 28. 通知胶囊左侧图标避让与右侧安全边距

`Notification` 左侧状态点固定在 x+16、半径 3.5，但 `Notification` 的 padding 之前四边相同（约 12px），文字从 x+12 起排，压住了状态点；`NotificationManager` 的 `translationX = ORIGINAL_WINDOW_WIDTH - width` 也让胶囊贴住屏幕右缘。现在把左内边距额外加 24px 让文字避开状态点，并把整体左移 28px 留出右侧安全边距（见 `library/lib/core/notification_manager.cpp`）。


## 29. 软键盘输入框圆角容器与 hint 透传

`EditTextDialog` 的输入 Label 原来直接铺在面板上，没有边界；搜索等场景也无法把「拼音/首字母」提示和实时命中结果传进去。现在 XML 增加 `brls/dialog/input`（680×64、圆角 10、主题表面底色 + 1px 边框、左右 18 内边距）包裹 Label 与计数（`4/64` 放框内右侧）；输入框下方新增 `brls/dialog/status` 状态行，`setStatusText()` 控制显隐。`VirtualKeyboard::show` 新增可选 hint 与 statusProvider 参数，分别转给 `setHintText` / `setStatusText`（空 hint 仍回退框架默认「请输入...」）。见 `library/lib/views/edit_text_dialog.cpp` 与 `src/view/virtual_keyboard.cpp`。


## 30. 搜索实时反馈、动态提交键与鼠标悬停独立于焦点

**文件**：`library/include/borealis/views/edit_text_dialog.hpp`、
`library/lib/views/edit_text_dialog.cpp`、`library/lib/views/dialog.cpp`、
`library/include/borealis/core/application.hpp`、`library/lib/core/application.cpp`

**修改**：
- `EditTextDialog` 输入框与键盘之间的状态行改为固定 38dp 高的容器
  （上下各 6dp 外边距），内部左侧为强调色数量行、右侧为主文字色首项
  标题（单行省略）；新增 `setSearchStatus(count, title)` 与
  `setSubmitLabel(label)`。搜索结果变化时只改文字、不重建键盘，键帽焦点
  保持不动；有结果时提交键显示「查看结果（N）」，无结果/空输入时恢复
  「完成」。
- 软键盘按键的 A 动作提示改为「输入」；Start 提交与 X 删除不再 hidden，
  底部提示栏显示 `A 输入 / X 删除 / Start 提交 / B 返回`，键帽仍用 A 触发。
- `brls::Dialog` 面板圆角 18 → 20，与音轨/字幕共用选择弹窗外壳一致。
- 鼠标移动不再直接 `giveFocus`，改为记录 `Application::hoveredView`
  （`getHoveredView()/setHoveredView()`）；输入源切离鼠标时清空。业务
  组件用 `ui::isMouseHovered(view)` 绘制 1dp `#4E829D` 悬停边框 + 5% 提亮，
  鼠标模式下隐藏导航焦点环（逻辑焦点保留），键盘/手柄焦点仍为 2dp `#73CEFA`
  描边；点击后由 TapGesture 授予焦点。`View` 销毁后 `getHoveredView()`
  通过死亡登记表判空，不会返回悬空指针。
- 搜索无匹配时 `setSubmitEnabled(false)`：主提交键变暗且不触发提交，
  右上角新增 40dp 圆形关闭按钮（距面板边缘 16dp），面板圆角 18 → 20 不变。
- `nanovg.c` 的文本光标改用当前字体 ascent/descent 计算位置（宽 1.5dp、
  最小高 23dp），修复垂直居中输入框内光标底端低于基线的错位。


## 31. 滚动条外移至内容外侧、底部渐隐与掌机字号

**文件**：`library/include/borealis/views/scrolling_frame.hpp`、
`library/lib/views/scrolling_frame.cpp`、`library/lib/views/hint.cpp`

**修改**：
- `ScrollingFrame` 滚动指示器宽 3dp、圆角 1.5dp，位于滚动框右缘内 6dp
  （业务侧把滚动框右边距从 48 缩到 30、列表右内边距 18，
  最终落在内容右边界外侧 12dp）；默认白色 18%，滚动后 0.5 秒内提升到 42%，
  最小高度 24dp。
- 新增 `setBottomFade(enabled, color)`：未滚到底时在内容视口末端 16dp
  绘制到页面背景色的渐隐带；当前焦点视图落在底部 16dp 内时跳过绘制，
  避免压住焦点行。媒体库 / 文件 / 历史 / 插件管理页启用。
- 底部 `Hint` 掌机可读性：键帽最小 24×22、键帽/文案 14dp、间隔 6dp、
  左右边距 9dp（操作组间距 18dp）、高度 36dp；底部提示整体不再偏小。


## 32. 软键盘改为底部停靠：顶部输入卡片 + 固定底部键盘面板

**文件**：`library/include/borealis/views/edit_text_dialog.hpp`、
`library/lib/views/edit_text_dialog.cpp`、
`library/include/borealis/views/keyboard_layout.hpp`（新增纯几何头文件）、
`library/lib/views/hint.cpp`

**修改**：
- `EditTextDialog` XML 从「垂直居中 720 卡片」改为三段式根布局：
  顶部输入卡片（左右 48、顶部 24；标题 24dp + 44×44 关闭、64dp 高 24dp 字号输入框、
  64dp 宽计数、34dp 状态行）→ `grow=1` 间隔 → 底部键盘面板（通栏贴底，
  `height = clamp(屏高×47%, 300, 440)`；顶部 20dp 圆角 + 1dp 分隔线）。
- `buildKeyboard()` 改为按行权重铺满键盘宽度：键距约 8dp、行间距 6dp、
  键高由 `keyboard_layout::keyRowHeight()` 等分面板剩余高度（含 36dp 提示栏），
  字号在 16–20dp 间随键高缩放；保留 Shift/大小写/符号/退格/清空/完成、默认焦点 g 与全部原有视觉修复。
- `EditTextDialog::draw` 自绘 38% scrim、键盘面板背景与上沿阴影，提供 180ms 缓出上滑 +
  scrim 淡入；`MUVIK_REDUCED_MOTION=1` 时降级为 0ms。布局稳定后输出
  `软键盘布局: ...` 日志（屏幕、输入区、输入框、键盘面板、底部、键高、键距、动画），供 UI 自动测试断言。
- 增加 `MUVIK_OPEN_DIALOG=webdav_url` 自检入口，验证非搜索输入复用同一布局。
- `Hint::draw` 去掉绘制期基于 `nvgTextBounds` 的二次截断（窗口缩放下 `nvgTextBounds`
  会随变换比例变化，900×600 会把完整文案误截成「查看…」），直接绘制构造期已实测宽度的完整文案。
- `EditTextDialog` 关闭按钮从绝对定位改为标题行内 44×44；输入标签字号 24dp。


## 33. 软键盘重做为三层浮层：悬浮编辑条 + 12 列悬浮键盘外壳 + 独立光标色

**文件**：`library/include/borealis/views/edit_text_dialog.hpp`、
`library/lib/views/edit_text_dialog.cpp`、
`library/include/borealis/views/keyboard_layout.hpp`、
`library/include/borealis/views/hint.hpp`、`library/lib/views/hint.cpp`、
`library/include/borealis/views/label.hpp`、`library/lib/views/label.cpp`、
`library/include/borealis/extern/nanovg/nanovg.h`、
`library/lib/extern/nanovg/nanovg.c`

**修改**：
- `keyboard_layout.hpp` 重写为物理像素断点指标（Compact ≤1000 / Base 1280 / Large ≥1600）：
  编辑条 960×112–136 @y32（1920 max 1080、900 100%-32px ≤112）、键盘外壳
  1280×1232×332 左右 24 底部 16、1920 max 1440 高 366 键高 54 字号 20、
  900 左右 12 键高 44 字号 15 行距 4；12 列网格、主动作固定 224（900 为 2u）；
  外壳上移动效 160ms / 编辑条 180ms / reduced motion 0ms。
- `EditTextDialog` 改为绝对定位三层：自绘主题遮罩（dark/OLED/light 各自 alpha）、
  悬浮圆角编辑条（96% 主题面板底、1px 描边、阴影、按状态行自动收缩）、悬浮键盘外壳
  （顶部圆角 20/底部 16、边框、阴影、安全边距）；`draw` 用 `nvgGlobalAlpha` 分层淡入
  并分别设置 160ms/180ms 进度；外壳从底部上移 16px、编辑条 8px 滑入。布局稳定后输出
  `软键盘布局:` 日志（逻辑/物理键高、列宽、主动作宽、提示栏矩形、状态、动画）。
- `KeyboardKey` 重写为角色体系：Normal / Function / Primary / Clear；主题色全部由
  `muvik/keyboard/*` 提供（项目 `src/theme/muvik_theme.cpp` 写入 dark/OLED/light 三套）；
  焦点统一 #3C8EBB + 2px #8BD8FF + 白字，按下缩放 0.97（110ms）；禁用主按钮保留可见配色；
  键位改为 12 列（Shift/退格 1.5u、空格 5u、清空 1.5u、主动作 224 固定靠右；
  符号层保留全部字符与 URL 快捷）。
- `Hint`/`Hints` 新增紧凑标尺模式（`setCompact`）：图标 20 / 文字 14 / 间距 20 按
  `1/windowScale` 缩放，提示栏合并在外壳内，无独立背景。
- `Label` 新增 `setCursorFollow(true)`：单行输入文本超宽时按光标位置横向滚动并裁剪；
  `nvgTextCursorColor` 新增独立光标着色，光标改为 2px（主题键 `muvik/keyboard/cursor`）。
- 非搜索输入（WebDAV/插件配置）主按钮与底栏提示统一为「提交」；状态行无内容时自动
  `GONE` 使编辑条收缩。

## 34. 软键盘第三轮细化：键帽居中、末行 12 列铺满、编辑条锚定与场景化布局

**文件**：`library/include/borealis/views/keyboard_layout.hpp`、
`library/include/borealis/views/edit_text_dialog.hpp`、
`library/lib/views/edit_text_dialog.cpp`、
`library/lib/views/hint.cpp`、`library/lib/core/application.cpp`

**修改**：
- `keyboard_layout.hpp`：编辑条高 154（900 为 110），垂直锚定在键盘外壳上方
  24（900 为 12）；末行改为「1.5u｜6u｜1.5u｜3u」四键铺满 12 列，
  主按钮按 3 列宽与网格右缘对齐（不再固定 224 留下空洞）；键字号
  20/17/19（1920 23/19/21、900 16/14/15），提示栏 16/22；输入框 54 高、输入字 24、
  反馈行 24 高 / 17 字号、编辑条内边距 16/10/14。
- `KeyboardKey`：键帽文字改为键自身以实际字形边界居中绘制（不再依赖未约束的
  子 Label 左上角定位）；字符键焦点 `#277FA8` + 2px `#91DFFF` 内描边，
  主按钮焦点保留蓝底 + 2px 白内环；悬停 +8% 提亮；禁用键不可聚焦。
- `EditTextDialog`：新增 `KeyboardInputKind { Generic, Search, Url }`；搜索符号层
  第 4 行改为文件名常用符号，URL 保留协议/域名快捷键并替换已有协议前缀；
  空输入禁用「清空」；搜索/URL 固定保留反馈行（空态显示提示、无结果/非法 URL
  用警示色并在合法前禁用提交），修复空 Label 在 Yoga 行布局吃满整行导致标题不可见；
  打开时隐藏底层 `AppletFrame` FooterHints、关闭时恢复；编辑条/面板改为不透明主题表面色。
- `Hint`/`Hints` 紧凑提示：图标 22 / 文字 16 / 间距 20。
- `Application`：文本输入期间 `notify` 入队、关闭 300ms 后合并显示，
  避免「媒体库扫描完成」等通知与编辑条抢注意力。

## 35. 软键盘排印与场景细化 + Toast 延后队列 + 光标居中

**文件**：`library/lib/views/edit_text_dialog.cpp`、
`library/include/borealis/views/edit_text_dialog.hpp`、
`library/lib/extern/nanovg/nanovg.c`、
`library/include/borealis/core/notification_manager.hpp`、
`library/lib/core/notification_manager.cpp`、`library/lib/core/application.cpp`

**修改**：
- `KeyboardKey` 去掉主操作键的 `nvgFontDilate` 膨胀模拟（避免“查看结果/确认地址”糊成
  黑块/重影），保持真实常规字重 + 字号/颜色层级；
- 输入光标改为按字体 ascent/descent 并以文字垂直中线居中，与首字符留 2dp 间距；
- 符号页重排为每个符号只出现一次的四行（运算符 / 括号引号标点 / 数字 -_ / 剩余 ~ / \ | ? `）；
  大小写切换统一为「大写 / 小写」；URL 字母层把 `/ .` 靠近退格、远端改放 `:` 与 `://`；
  插入超过长度限制时拒绝整段（多字符快捷/粘贴不会截半）；
- 提交禁用时同步 `setActionAvailable(BUTTON_START, false)`，底栏对应提示随禁用态弱化；
- `NotificationManager::drainAll()` + `Notification::getText()`：打开键盘时把已经显示的
  无关 Toast 取走并转入 `Application` 的输入期队列（与后续通知去重），关闭 300ms 后统一显示。

## 36. 软键盘宽度/间距对齐与输入框焦点描边

**文件**：`library/include/borealis/views/keyboard_layout.hpp`、
`library/lib/views/edit_text_dialog.cpp`

**修改**：
- 键盘外壳宽度上限改为 `editor_w + 240`（1280 宽 1200 左右 40、1920 宽 1320 左右 300，
  900 仍为屏宽-24），编辑条距外壳 16（900 为 8），输入框与键盘层级更紧；
- 输入框改为 2px 主题强调色焦点描边（#6CCBFF / light #117FB4）；
- 字符键焦点内描边 3px，主按钮焦点保留 2px 白内环；主按钮文字色 #07131D。

## 37. 软键盘辅助文字字号/计数/提示栏紧凑规格

**文件**：`library/include/borealis/views/keyboard_layout.hpp`、`library/lib/views/hint.cpp`

**修改**：
- 编辑条固定反馈行：Base/Large 高 20（900 为 18）、字号 13（900 为 12）、行高约 20，
  计数统一 12dp，输入框与反馈行间距 8；编辑条高 148（900 为 106）。
- 提示栏紧凑模式：文字 12dp、键帽 18×18dp、组间距 20dp、底留白 8dp。

## 38. 软键盘默认焦点回输入框 + 宽度/键帽规格对齐（GPT 终审 P0-1）

**文件**：`library/include/borealis/views/keyboard_layout.hpp`、
`library/include/borealis/views/edit_text_dialog.hpp`、
`library/lib/views/edit_text_dialog.cpp`

**修改**：
- 打开文本输入弹窗时**默认焦点落在输入框**（`setDefaultFocusedIndex(0)` + `giveFocus(inputCard)`），
  输入框 2px `#62C7F2` 外描边（`focus_ring`）+ 轻微外发光；虚拟键盘整体降权且不默认高亮任何键帽。
- 手柄 A 从输入框进入当前布局左上角（`keyboardKeys_.front()`）；B/Esc 键盘焦点时先返回输入框
  （键盘保留），再次 B/Esc 才关闭弹窗；物理键盘输入回到文本焦点；鼠标点击键帽才把焦点转移到键盘。
- 编辑条与键盘宽度统一为 `min(1080px, 100vw - 48px)`、左缘对齐、垂直间距固定 16px；
  900 宽左右边距 24px。桌面端（物理宽 ≥1600）键高 54 / 字号 20 / 键距 8；
  掌机与小窗端键高 42 / 字号 16 / 键距 6。
- 焦点色更新为填充 `#2998C7` + 2px `#62C7F2`；动画统一 120ms ease-out。
- 搜索无结果（含空输入）主按钮保持提交语义「查看结果（0）」并置灰，不再替换成「关闭搜索」。
