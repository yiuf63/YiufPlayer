/*
    Copyright 2019-2020 natinusala
    Copyright 2019 p-sam
    Copyright 2020 WerWolv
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

#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <yoga/YGNode.h>
#include <yoga/event/event.h>

#include <algorithm>
#include <borealis/core/application.hpp>
#include <borealis/core/font.hpp>
#include <borealis/core/i18n.hpp>
#include <borealis/core/thread.hpp>
#include <borealis/core/time.hpp>
#include <borealis/core/util.hpp>
#include <borealis/views/bottom_bar.hpp>
#include <borealis/views/button.hpp>
#include <borealis/views/cells/cell_bool.hpp>
#include <borealis/views/cells/cell_input.hpp>
#include <borealis/views/cells/cell_radio.hpp>
#include <borealis/views/cells/cell_selector.hpp>
#include <borealis/views/cells/cell_slider.hpp>
#include <borealis/views/h_scrolling_frame.hpp>
#include <borealis/views/header.hpp>
#include <borealis/views/hint.hpp>
#include <borealis/views/image.hpp>
#include <borealis/views/progress_spinner.hpp>
#include <borealis/views/rectangle.hpp>
#include <borealis/views/recycler.hpp>
#include <borealis/views/scrolling_frame.hpp>
#include <borealis/views/sidebar.hpp>
#include <borealis/views/slider.hpp>
#include <borealis/views/tab_frame.hpp>
#include <borealis/views/widgets/account.hpp>
#include <borealis/views/widgets/battery.hpp>
#include <borealis/views/widgets/wireless.hpp>
#include <borealis/views/debug_layer.hpp>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef YG_ENABLE_EVENTS
#error Please enable Yoga events with the YG_ENABLE_EVENTS define
#endif

#include <chrono>
#include <set>
#include <thread>

#define BUTTOM_REPEAT_TRIGGER 250000 // 250ms
#define BUTTON_REPEAT_DELAY   100000 // 100 ms

namespace brls
{

namespace
{
// 文本输入（软键盘）打开期间产生的通知先入队，关闭 300ms 后再显示，
// 避免「媒体库扫描完成」之类的后台提示与地址编辑条抢注意力。
std::vector<std::string> pendingNotifications;
std::chrono::steady_clock::time_point textInputEndAt{};
bool hasTextInputEnd = false;
} // namespace

bool Application::init()
{
    Application::inited        = false;
    Application::quitRequested = false;

    if (Application::ORIGINAL_WINDOW_WIDTH == 0)
        Application::ORIGINAL_WINDOW_WIDTH = 1280;
    if (Application::ORIGINAL_WINDOW_HEIGHT == 0)
        Application::ORIGINAL_WINDOW_HEIGHT = 720;

    // Init platform
    Application::platform = Platform::createPlatform();
    Application::notificationManager = new NotificationManager();

    if (!Application::platform)
    {
        fatal("Did not find a valid platform");
        return false;
    }

    Logger::info("Using platform {}", platform->getName());

    // Init i18n
    loadTranslations();

    Threading::start();

    Application::inited = true;

    return true;
}

void Application::createWindow(std::string windowTitle)
{
    if (!Application::inited)
    {
        fatal("Please call brls::Application::init() before calling brls::Application::createWindow().");
        return;
    }

    if (VideoContext::sizeW == 0 || VideoContext::sizeH == 0)
    {
        // Create a window with a default size and position
        Application::getPlatform()->createWindow(windowTitle, ORIGINAL_WINDOW_WIDTH, ORIGINAL_WINDOW_HEIGHT);
    }
    else
    {
        // Creates a window based on the window position and size data from the last non-full-screen mode
        Application::getPlatform()->createWindow(windowTitle, VideoContext::sizeW, VideoContext::sizeH,
            VideoContext::posX, VideoContext::posY);
    }

    // Load most commonly used sounds
    AudioPlayer* audioPlayer = Application::getAudioPlayer();
    for (enum Sound sound : {
             SOUND_FOCUS_CHANGE,
             SOUND_FOCUS_ERROR,
             SOUND_CLICK,
         })
        audioPlayer->load(sound);

    // Init rng
    std::srand(std::time(nullptr));

    // Init static variables
    Application::currentFocus = nullptr;
    Application::title        = windowTitle;

    // Init yoga
    YGConfig* defaultConfig       = YGConfigGetDefault();
    defaultConfig->setUseWebDefaults(true);
    using namespace facebook;

    facebook::yoga::Event::subscribe([](const YGNode& node, facebook::yoga::Event::Type eventType, facebook::yoga::Event::Data eventData)
        {
        View* view = (View*)node.getContext();

        if (!view)
            return;

        if (eventType == facebook::yoga::Event::NodeLayout)
            view->onLayout(); });

    // Load fonts and setup fallbacks
    Application::platform->getFontLoader()->loadFonts();

    // Register built-in XML views
    Application::registerBuiltInXMLViews();

    Application::getWindowCreationDoneEvent()->fire();
}

bool Application::mainLoop()
{
    return Application::platform->runLoop(internalMainLoop);
}

bool Application::internalMainLoop()
{
    Application::updateFPS();
    Application::frameStartTime = getCPUTimeUsec();
    Application::setActiveEvent(false);

    // Main loop callback
    if (!Application::platform->mainLoopIteration() || Application::quitRequested)
    {
        Application::getWindowShouldCloseEvent()->fire();
        Application::exit();
        return false;
    }

    // Mouse and touch
    if (Application::blockInputsTokens == 0)
    {
        Application::processInput();
    }
    else
    {
        Logger::verbose("input blocked (tokens={})", Application::blockInputsTokens);
        if (!muteSounds)
            Application::getAudioPlayer()->play(Sound::SOUND_CLICK_ERROR);
    }

    // Animations
#ifndef SIMPLE_HIGHLIGHT
    updateHighlightAnimation();
#endif
    Ticking::updateTickings();

    // Render
    Application::frame();

    // Run sync functions
    Threading::performSyncTasks();

    // Trigger RunLoop subscribers
    runLoopEvent.fire();

    // Free views deletion pool.
    // A view deletion might inserts other views to deletionPool
    std::deque<View*> undeletedViews;
    for (auto view : Application::deletionPool)
    {
        if (!view->isPtrLocked())
        {
            delete view;
        }
        else
        {
            undeletedViews.push_back(view);
            brls::Logger::verbose("Application: will delete view: {}", view->describe());
        }
    }
    Application::deletionPool = undeletedViews;

    if (Application::limitedFrameTime > 0)
    {
        Time deltaTime = getCPUTimeUsec() - frameStartTime;
        Time interval  = Application::limitedFrameTime - deltaTime;
        if (interval > 0)
        {
            std::this_thread::sleep_for(std::chrono::microseconds(interval));
        }
    }

    return true;
}

void Application::updateFPS()
{
    static Time start = getCPUTimeUsec();
    static size_t index = 0;

    index++;
    // update FPS every second
    if (Application::frameStartTime - start > 1000000) {
        Application::globalFPS = index;
        start = Application::frameStartTime;
        index = 0;
    }
}

const ControllerState& Application::getControllerState()
{
    return controllerState;
}

namespace
{
// Muvik 补丁：鼠标悬停命中。
//
// hitTest 可能返回不可聚焦的容器（SectionHeader、ViewSheet 面板），
// 因此向上找到最近的「可聚焦且挂了动作」的视图；滚动容器本身虽然
// focusable 但没有动作，不能把焦点吸到它上面。同时拒绝被 ScrollingFrame
// 裁掉一部分的条目（指针压在列表边缘时不应选中半截隐藏项）。
View* findHoverFocusTarget(View* root, Point p)
{
    if (!root || Application::isViewDead(root))
        return nullptr;
    View* hit = root->hitTest(p);
    if (!hit || Application::isViewDead(hit))
        return nullptr;
    for (View* v = hit; v; v = v->getParent())
    {
        if (Application::isViewDead(v))
            return nullptr;
        if (!v->isFocusable())
            continue;
        if (v->getActions().empty())
            return nullptr;
        for (View* pv = v->getParent(); pv; pv = pv->getParent())
        {
            if (Application::isViewDead(pv))
                return nullptr;
            if (auto* sf = dynamic_cast<ScrollingFrame*>(pv))
            {
                const Rect& f  = v->getFrame();
                const Rect& sfF = sf->getFrame();
                if (f.getMinY() < sfF.getMinY() - 1.0f ||
                    f.getMaxY() > sfF.getMaxY() + 1.0f)
                    return nullptr;
            }
        }
        return v;
    }
    return nullptr;
}
} // namespace

void Application::processInput()
{
    static ControllerState oldControllerState = {};

    // Input
    std::vector<RawTouchState> rawTouch;
    RawMouseState rawMouse;

    InputManager* inputManager = Application::platform->getInputManager();
    inputManager->runloopStart();
    inputManager->updateTouchStates(&rawTouch);
    inputManager->updateMouseStates(&rawMouse);
    if (Application::hasInjectedMouse)
    {
        rawMouse = Application::injectedMouse;
        // 按住按钮时保持注入状态，直到注入抬起（模拟真实鼠标“按住跨帧”），
        // 这样拖动进度条/拖动滚动才有多帧 STAY。位移与滚轮只生效一次。
        const bool held = rawMouse.leftButton || rawMouse.middleButton || rawMouse.rightButton;
        if (held)
        {
            Application::injectedMouse.offset = Point { 0, 0 };
            Application::injectedMouse.scroll = Point { 0, 0 };
        }
        else
        {
            Application::hasInjectedMouse = false;
        }
    }
    inputManager->updateUnifiedControllerState(&controllerState);

    if (isSwapInputKeys())
    {
        bool swapKeys[ControllerButton::_BUTTON_MAX];
        for (int i = 0; i < ControllerButton::_BUTTON_MAX; i++)
            swapKeys[i] = controllerState.buttons[InputManager::mapControllerState((ControllerButton)i)];

        for (int i = 0; i < ControllerButton::_BUTTON_MAX; i++)
            controllerState.buttons[i] = swapKeys[i];
    }

    std::vector<TouchState> touchState;
    for (auto& i : rawTouch)
    {
        auto old = std::find_if(std::begin(currentTouchState), std::end(currentTouchState), [rawTouch, &i](TouchState touch)
            { return touch.fingerId == i.fingerId; });

        if (old != std::end(currentTouchState))
        {
            touchState.push_back(InputManager::computeTouchState(i, *old));
        }
        else
        {
            TouchState state;
            state.fingerId = i.fingerId;
            touchState.push_back(InputManager::computeTouchState(i, state));
        }
    }

    for (auto& i : currentTouchState)
    {
        if (i.phase == TouchPhase::NONE)
            continue;

        auto old = std::find_if(std::begin(rawTouch), std::end(rawTouch), [&i](RawTouchState touch)
            { return touch.fingerId == i.fingerId; });

        if (old == std::end(rawTouch))
        {
            touchState.push_back(InputManager::computeTouchState(RawTouchState(), i));
        }
    }

    for (auto& i : touchState)
    {
        // Muvik 补丁：复用上一帧保存的 View* 前必须确认它还活着。
        //
        // 崩溃机制（ASan 已实证 heap-use-after-free）：
        // START 时 hitTest 得到列表项 View 并存入 i.view；
        // 用户按住期间若界面重建（扫描完成触发 refresh → clearViews），
        // 该 View 进 deletionPool 并在下一帧被 delete；
        // 抬手时 END 阶段不再 hitTest，直接复用 i.view，
        // 于是对着已释放内存调用 gestureRecognizerRequest。
        //
        // 处理：指针失效就当用户已松手，丢弃这一路触摸。
        // 表现是「那一次抬手无效」，远好于整个程序崩溃。
        if (i.view && i.phase != TouchPhase::START && Application::isViewDead(i.view))
        {
            brls::Logger::debug("丢弃失效触摸：view 已销毁 {}", (void*)i.view);
            i.view = nullptr;
            i.phase = TouchPhase::NONE;
            continue;
        }

        if (i.phase == TouchPhase::NONE)
        {
            i.view = nullptr;
            break;
        }
        else if (!i.view || i.phase == TouchPhase::START)
        {
            Point position = i.position;
            Application::setInputType(InputType::TOUCH);
            Application::setDrawCoursor(false);

            // Search for first responder, which will be the root of recognition tree
            if (!Application::activitiesStack.empty())
                i.view = Application::activitiesStack[Application::activitiesStack.size() - 1]
                             ->getContentView()
                             ->hitTest(position);
        }

        if (i.view && i.phase != TouchPhase::NONE)
        {
            Sound sound = i.view->gestureRecognizerRequest(i, MouseState(), i.view);
            float pitch = 1;
            if (sound == SOUND_TOUCH)
            {
                // Play touch sound with random pitch
                pitch = (rand() % 10) / 10.0f + 1.0f;
            }
            Application::getAudioPlayer()->play(sound, pitch);
        }
    }
    currentTouchState = touchState;

    MouseState mouseState = InputManager::computeMouseState(rawMouse, currentMouseState);
    const bool mouseMoved = rawMouse.offset.x != 0 || rawMouse.offset.y != 0;
    const bool mouseButtonEvent = mouseState.leftButton != TouchPhase::NONE ||
                                  mouseState.middleButton != TouchPhase::NONE ||
                                  mouseState.rightButton != TouchPhase::NONE;
    const bool mouseScrollEvent = mouseState.scroll.x != 0 || mouseState.scroll.y != 0;

    if (mouseMoved || mouseButtonEvent || mouseScrollEvent)
    {
        // 只在真有鼠标事件时更新指针坐标：静止时保持上次位置，
        // 测试注入的悬停坐标也不会被平台静止读数覆盖。
        Application::mousePosition = rawMouse.position;
        // Muvik 补丁：鼠标不再伪装成触摸（TOUCH）。
        // 触摸会触发触摸专用视觉（阴影/点击动画等），而桌面鼠标应当
        // 保持键鼠模式：显示指针、提示栏显示 左键/右键、支持悬停高亮。
        Application::setInputType(InputType::MOUSE);
        Application::setDrawCoursor(true);
        Application::lastMouseActivityTime = getCPUTimeUsec();
        Application::setActiveEvent(true);
    }

    // 悬停切换焦点：仅在指针移动且没有按下任何鼠标键时进行。
    // 拖动进度条/滚动条期间不抢焦点。
    if (mouseMoved && !rawMouse.leftButton && !rawMouse.middleButton &&
        !rawMouse.rightButton && !Application::activitiesStack.empty())
    {
        // 只更新悬停目标，不抢导航焦点；点击由 TapGesture 授予焦点。
        View* root = Application::activitiesStack.back()->getContentView();
        View* target = findHoverFocusTarget(root, rawMouse.position);
        Application::setHoveredView(target);
    }

    if (mouseState.scroll.x == 0 && mouseState.scroll.y == 0 && mouseState.leftButton == TouchPhase::NONE && mouseState.middleButton == TouchPhase::NONE && mouseState.rightButton == TouchPhase::NONE)
        mouseState.view = nullptr;
    else if (mouseState.view == nullptr)
    {
        Point position = mouseState.position;

        // Search for first responder, which will be the root of recognition tree
        if (!Application::activitiesStack.empty())
            mouseState.view = Application::activitiesStack[Application::activitiesStack.size() - 1]
                                  ->getContentView()
                                  ->hitTest(position);
    }
    currentMouseState = mouseState;

    if (mouseState.view)
    {
        Sound sound = mouseState.view->gestureRecognizerRequest(TouchState(), mouseState, mouseState.view);
        float pitch = 1;
        if (sound == SOUND_TOUCH)
        {
            // Play touch sound with random pitch
            pitch = (rand() % 10) / 10.0f + 1.0f;
        }
        Application::getAudioPlayer()->play(sound, pitch);
    }

    // Muvik 补丁：右键返回（等同 B / Esc），中键映射为 X。
    // 不再塞进 controllerState，避免鼠标事件被当成手柄输入。
    if (mouseState.rightButton == TouchPhase::START)
        Application::injectButton(BUTTON_B);
    if (mouseState.middleButton == TouchPhase::START)
        Application::injectButton(BUTTON_X);

    // Trigger controller events
    bool repeating                  = false;
    Time cpuTime = getCPUTimeUsec();

    for (int i = 0; i < _BUTTON_MAX; i++)
    {
        if (controllerState.buttons[i])
        {
            // Muvik 修复：防止 D-Pad 与合成的 BUTTON_NAV_* 在同一帧内双重派发
            // 输入层中 D-Pad 被 OR 进 BUTTON_NAV_*，当 D-Pad 方向键已被按下时，
            // 严禁再次触发对应的 BUTTON_NAV_*，确保一次方向操作绝对只执行一次。
            if (i == BUTTON_NAV_UP && controllerState.buttons[BUTTON_UP]) continue;
            if (i == BUTTON_NAV_DOWN && controllerState.buttons[BUTTON_DOWN]) continue;
            if (i == BUTTON_NAV_LEFT && controllerState.buttons[BUTTON_LEFT]) continue;
            if (i == BUTTON_NAV_RIGHT && controllerState.buttons[BUTTON_RIGHT]) continue;

            repeating = controllerState.repeatingButtonStop[i] > 0 && cpuTime > controllerState.repeatingButtonStop[i];

            if (repeating)
                controllerState.repeatingButtonStop[i] = cpuTime + BUTTON_REPEAT_DELAY;

            if (!oldControllerState.buttons[i])
                controllerState.repeatingButtonStop[i] = cpuTime + BUTTOM_REPEAT_TRIGGER;

            if (!oldControllerState.buttons[i] || repeating)
                Application::onControllerButtonPressed((enum ControllerButton)i, repeating);
        } else {
            controllerState.repeatingButtonStop[i] = 0;
        }
    }

    oldControllerState = controllerState;

    // Trigger keyboard events
    const bool ctrlPressed  = inputManager->getKeyboardKeyState(BRLS_KBD_KEY_LEFT_CONTROL) || inputManager->getKeyboardKeyState(BRLS_KBD_KEY_RIGHT_CONTROL);
    const bool altPressed   = inputManager->getKeyboardKeyState(BRLS_KBD_KEY_LEFT_ALT) || inputManager->getKeyboardKeyState(BRLS_KBD_KEY_RIGHT_ALT);
    const bool shiftPressed = inputManager->getKeyboardKeyState(BRLS_KBD_KEY_LEFT_SHIFT) || inputManager->getKeyboardKeyState(BRLS_KBD_KEY_RIGHT_SHIFT);
    const bool metaPressed  = inputManager->getKeyboardKeyState(BRLS_KBD_KEY_LEFT_SUPER) || inputManager->getKeyboardKeyState(BRLS_KBD_KEY_RIGHT_SUPER);
    for (size_t i = 0; i < watchedKeys.size(); i++)
    {
        auto& watchedKey    = watchedKeys[i];
        auto& oldWatchedKey = oldWatchedKeys[i];

        const BrlsKeyboardScancode scancode = watchedKey.getScancode();
        if (scancode == BRLS_KBD_KEY_UNKNOWN)
        {
            continue;
        }

        watchedKey.pressed = inputManager->getKeyboardKeyState(scancode);
        if (const auto sit = Application::simulatedKeyStates.find((int)scancode);
            sit != Application::simulatedKeyStates.end())
            watchedKey.pressed = sit->second;
        if (static_cast<bool>(watchedKey.getModifiers() & BRLS_KBD_MODIFIER_SHIFT) != shiftPressed ||
            static_cast<bool>(watchedKey.getModifiers() & BRLS_KBD_MODIFIER_CTRL) != ctrlPressed ||
            static_cast<bool>(watchedKey.getModifiers() & BRLS_KBD_MODIFIER_ALT) != altPressed ||
            static_cast<bool>(watchedKey.getModifiers() & BRLS_KBD_MODIFIER_META) != metaPressed)
        {
            // If the key is pressed but the modifiers are not, unpressed it
            watchedKey.pressed = false;
        }

        if (watchedKey.pressed)
        {
            repeating = watchedKey.repeatingStop > 0 && cpuTime > watchedKey.repeatingStop;

            if (repeating)
                watchedKey.repeatingStop = cpuTime + BUTTON_REPEAT_DELAY;

            if (!oldWatchedKey.pressed)
                watchedKey.repeatingStop = cpuTime + BUTTOM_REPEAT_TRIGGER;

            if (!oldWatchedKey.pressed || repeating)
                onKeyboardPressed(watchedKey.key, repeating);
        }
        else
        {
            watchedKey.repeatingStop = 0;
        }

        oldWatchedKeys[i] = watchedKeys[i];
    }
}

void Application::addToWatchedKeys(const BrlsKeyCombination key)
{
    if (key.code == BRLS_KBD_KEY_UNKNOWN)
        return;
    if (watchedKeysMap.count(key) == 0 || watchedKeysMap[key] <= 0)
    {
        watchedKeysMap[key] = 0;
        watchedKeys.emplace_back(key);
        oldWatchedKeys.emplace_back(key);
    }
    watchedKeysMap[key] = watchedKeysMap[key] + 1;
}

void Application::removeWatchedKeys(const BrlsKeyCombination key)
{
    if (key.code == BRLS_KBD_KEY_UNKNOWN)
        return;
    if (watchedKeysMap.count(key) == 0 || watchedKeysMap[key] <= 0)
    {
        // Key is not watched, nothing to do
        return;
    }
    watchedKeysMap[key] = watchedKeysMap[key] - 1;
    if (watchedKeysMap[key] > 0)
    {
        // Key is still watched, nothing to do
        return;
    }

    // Key is not watched anymore, remove it from the lists
    for (auto it = watchedKeys.begin(); it != watchedKeys.end(); ++it)
    {
        if (it->key == key)
        {
            watchedKeys.erase(it);
            break;
        }
    }
    for (auto it = oldWatchedKeys.begin(); it != oldWatchedKeys.end(); ++it)
    {
        if (it->key == key)
        {
            oldWatchedKeys.erase(it);
            break;
        }
    }
}

Platform* Application::getPlatform()
{
    return Application::platform;
}

AudioPlayer* Application::getAudioPlayer()
{
    return Application::platform->getAudioPlayer();
}

void Application::quit()
{
    Application::quitRequested = true;
}

void Application::navigate(FocusDirection direction, bool repeating)
{
    // Dismiss if repeating the same
    if (repeating && Application::repetitionOldFocus == Application::currentFocus)
        return;

    Application::repetitionOldFocus = Application::currentFocus;

    // Dismiss navigation if input type was changed.
    //
    // Muvik 补丁：从触摸切回手柄导航时恢复 GAMEPAD 状态，
    // 不再丢弃本次导航指令，防止手柄在触摸交互后出现「第一次按键无效/吞键」现象。
    if (Application::getInputType() == InputType::TOUCH)
    {
        Application::setInputType(InputType::GAMEPAD);
    }

    View* currentFocus = Application::currentFocus;

    // Muvik 补丁：焦点自愈（Focus Self-Healing）。
    // 若当前无焦点（例如由于视图销毁、标签切换、初始加载或异步列表更新），
    // 任何方向键或摇杆移动均自动从栈顶 Activity 获取默认焦点接管，
    // 彻底根绝「焦点丢失后手柄方向键变砖、卡死在无焦点死角」的问题。
    if (!currentFocus || Application::isViewDead(currentFocus))
    {
        Activity* topActivity = Application::getTopActivity();
        if (topActivity)
        {
            View* defaultFocus = topActivity->getDefaultFocus();
            if (defaultFocus && !Application::isViewDead(defaultFocus))
            {
                Application::giveFocus(defaultFocus);
                return;
            }
        }
        return;
    }

    View* nextFocus = nullptr;

    // Handle custom navigation routes
    // By View ptr
    if (currentFocus->hasCustomNavigationRouteByPtr(direction))
    {
        nextFocus = currentFocus->getCustomNavigationRoutePtr(direction);

        if (!nextFocus)
            Logger::warning("Tried to follow a navigation route that leads to a nullptr view! (from=\"{}\", direction={})", currentFocus->describe(), std::to_string((int)direction));
    }
    // By ID
    else if (currentFocus->hasCustomNavigationRouteById(direction))
    {
        std::string id = currentFocus->getCustomNavigationRouteId(direction);
        nextFocus      = currentFocus->getNearestView(id);

        if (!nextFocus)
            Logger::warning("Tried to follow a navigation route that leads to an unknown view ID! (from=\"{}\", direction={}, targetId=\"{}\")", currentFocus->describe(), std::to_string((int)direction), id);
    }
    // Do nothing if current focus doesn't have a parent
    // (in which case there is nothing to traverse)
    else if (currentFocus->hasParent())
    {
        // Get next view to focus by traversing the views tree upwards
        nextFocus = currentFocus->getNextFocus(direction, currentFocus);
    }

    // No view to focus at the end of the traversal: wiggle and return
    if (!nextFocus)
    {
        Application::getAudioPlayer()->play(SOUND_FOCUS_ERROR);
        Application::currentFocus->shakeHighlight(direction);
        return;
    }

    // If new focus not the same as now, play sound and give it focus
    if (nextFocus->getDefaultFocus() && Application::getCurrentFocus() != nextFocus->getDefaultFocus() && nextFocus->getVisibility() == Visibility::VISIBLE)
    {
        enum Sound focusSound = nextFocus->getFocusSound();
        Application::getAudioPlayer()->play(focusSound);
        Application::giveFocus(nextFocus);
    }
    else
    {
        Application::currentFocus->shakeHighlight(direction);
    }
}

void Application::onControllerButtonPressed(enum ControllerButton button, bool repeating)
{

    // Actions
    if (Application::handleAction(ACTION_GAMEPAD, button, repeating))
        return;

    // Navigation
    // Only navigate if the button hasn't been consumed by an action
    // (allows overriding DPAD buttons using actions)
    switch (button)
    {
        case BUTTON_DOWN:
        case BUTTON_NAV_DOWN:
            Application::navigate(FocusDirection::DOWN, repeating);
            return;
        case BUTTON_UP:
        case BUTTON_NAV_UP:
            Application::navigate(FocusDirection::UP, repeating);
            return;
        case BUTTON_LEFT:
        case BUTTON_NAV_LEFT:
            Application::navigate(FocusDirection::LEFT, repeating);
            return;
        case BUTTON_RIGHT:
        case BUTTON_NAV_RIGHT:
            Application::navigate(FocusDirection::RIGHT, repeating);
            return;
        default:
            break;
    }

    // Only play the error sound if no action applied
    Application::getAudioPlayer()->play(SOUND_CLICK_ERROR);
}

void Application::onKeyboardPressed(BrlsKeyCombination key, bool repeating)
{
    Application::handleAction(ACTION_KEYBOARD, key, repeating);
}

bool Application::setInputType(InputType type)
{
    if (type == Application::inputType)
        return false;

    Application::inputType = type;
    if (type != InputType::MOUSE)
        Application::hoveredView = nullptr;

    if (type == InputType::GAMEPAD)
    {
        Application::setDrawCoursor(false);
        // Muvik 补丁：currentFocus 可能为空。
        // 原实现直接解引用，在某些时序下（例如导航过程中焦点被清空）
        // 会触发空指针崩溃。判空后行为与原来一致。
        if (Application::currentFocus)
            Application::currentFocus->onFocusGained();
    }
    else if (type == InputType::MOUSE)
    {
        Application::setDrawCoursor(true);
    }

    globalInputTypeChangeEvent.fire(type);

    // P2-4：提示栏设备切换延迟 500ms（避免鼠标轻动立即改成鼠标提示）。
    // 期间若输入设备又变化，则重置计时；真正切换后再刷新提示。
    if (type != hintInputType)
    {
        pendingHintInputType = type;
        hintSwitchPending    = true;
        hintSwitchAt         = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    }
    else
    {
        hintSwitchPending = false;
    }
    globalHintsUpdateEvent.fire();

    return true;
}

void Application::setDrawCoursor(bool draw)
{
    drawCoursor = draw;
    if (Application::platform && Application::platform->getInputManager())
        Application::platform->getInputManager()->setCursorVisible(draw);
}

void Application::pushTextInput()
{
    ++textInputCount;
}

void Application::popTextInput()
{
    if (textInputCount > 0)
        --textInputCount;
    if (textInputCount == 0)
    {
        textInputEndAt = std::chrono::steady_clock::now();
        hasTextInputEnd = true;
    }
}

void Application::injectKeyState(BrlsKeyboardScancode key, bool pressed)
{
    Application::simulatedKeyStates[(int)key] = pressed;
    Application::setActiveEvent(true);
}

void Application::injectRawMouse(Point position, Point offset, Point scroll,
                                 bool left, bool middle, bool right)
{
    RawMouseState st;
    st.position     = position;
    st.offset       = offset;
    st.scroll       = scroll;
    st.leftButton   = left;
    st.middleButton = middle;
    st.rightButton  = right;
    Application::injectedMouse = st;
    Application::hasInjectedMouse = true;
    Application::setActiveEvent(true);
}

View* Application::getCurrentFocus()
{
    return Application::currentFocus;
}

void Application::setAutomaticDeactivation(bool value)
{
    Application::deactivatedBehavior = value;
}

bool Application::getAutomaticDeactivation()
{
    return Application::deactivatedBehavior;
}

bool Application::hasActiveEvent()
{
#ifdef __SWITCH__
    // Switch does not support waiting for events
    return true;
#else
    if (!Application::deactivatedBehavior || activeEvent || Application::frameStartTime - lastActiveTime < Application::deactivatedTime)
        return true;
    return false;
#endif
}

void Application::setActiveEvent(bool value)
{
#ifndef __SWITCH__
    Application::activeEvent = value;
    if (value)
    {
        lastActiveTime = getCPUTimeUsec();
    }
#endif
}

void Application::setDeactivatedTime(int millisecond)
{
    Application::deactivatedTime = millisecond * 1000;
}

void Application::setDeactivatedFPS(int value)
{
    Application::deactivatedFPS = value;
}

int Application::getDeactivatedFPS()
{
    return Application::deactivatedFPS;
}

double Application::getDeactivatedFrameTime()
{
    return 1.0 / Application::deactivatedFPS;
}

bool Application::handleAction(const ActionType type, const int button, const bool repeating)
{
    // Muvik 补丁：从触摸切回按键时立即恢复 GAMEPAD 状态，
    // 不再吞掉按键，确保手柄与遥控器操作 100% 灵敏即时响应。
    if (type == ACTION_GAMEPAD && Application::getInputType() == InputType::TOUCH)
    {
        Application::setInputType(InputType::GAMEPAD);
    }

    if (Application::activitiesStack.empty())
        return false;

    View* hintParent = Application::currentFocus;
    std::set<int> consumedButtons;

    if (!hintParent)
        hintParent = Application::activitiesStack[Application::activitiesStack.size() - 1]->getContentView();

    while (hintParent)
    {
        for (auto& action : hintParent->getActions())
        {
            if (action->getType() != type)
                continue;

            if (action->getButton() != button)
                continue;

            if (consumedButtons.find(action->getButton()) != consumedButtons.end())
                continue;

            if (action->isAvailable() && (!repeating || action->isAllowRepeating()))
            {
                if (action->getActionListener()(hintParent))
                {
                    // Muvik 补丁：同上，只在触摸切换时改类型。
                    if (getInputType() == InputType::TOUCH)
                        setInputType(InputType::GAMEPAD);
                    if (type == ACTION_GAMEPAD && button == BUTTON_A)
                        hintParent->playClickAnimation();

                    getAudioPlayer()->play(action->getSound());

                    consumedButtons.insert(action->getButton());
                }
            }
        }

        hintParent = hintParent->getParent();
    }

    return !consumedButtons.empty();
}

void Application::frame()
{
    // P2-4：500ms 防抖后切换底部提示的输入设备语义。
    if (hintSwitchPending && std::chrono::steady_clock::now() >= hintSwitchAt)
    {
        hintSwitchPending = false;
        if (pendingHintInputType != hintInputType)
        {
            hintInputType = pendingHintInputType;
            Logger::info("[hint] 底栏提示设备切换为 {}（防抖 500ms）",
                         hintInputType == InputType::MOUSE ? "MOUSE" :
                         (hintInputType == InputType::KEYBOARD ? "KEYBOARD" : "GAMEPAD"));
            globalHintsUpdateEvent.fire();
        }
    }

    // 延迟显示文本输入期间排队的通知（关闭 300ms 后，同类去重）。
    if (!pendingNotifications.empty() && !Application::isTextInputActive())
    {
        const bool ready = !hasTextInputEnd ||
            std::chrono::steady_clock::now() - textInputEndAt >= std::chrono::milliseconds(300);
        if (ready)
        {
            std::vector<std::string> queued;
            queued.swap(pendingNotifications);
            hasTextInputEnd = false;
            for (const auto& text : queued)
                Application::notificationManager->notify(text);
        }
    }

    VideoContext* videoContext = Application::platform->getVideoContext();

    // Frame context
    FrameContext frameContext = FrameContext();

    frameContext.pixelRatio = (float)Application::windowWidth / (float)Application::windowHeight;
    frameContext.vg         = Application::getNVGContext();
    frameContext.fontStash  = &Application::fontStash;
    frameContext.theme      = Application::getTheme();

    // Begin frame and clear
    videoContext->beginFrame();
    videoContext->clear(Application::getTheme().getColor("brls/clear"));
    float scaleFactor = videoContext->getScaleFactor();

    nvgBeginFrame(frameContext.vg, Application::windowWidth, Application::windowHeight, scaleFactor);
    nvgScale(frameContext.vg, Application::windowScale, Application::windowScale);

    std::vector<View*> viewsToDraw;

    // Draw all activities in the stack
    // until we find one that's not translucent
    for (size_t i = 0; i < Application::activitiesStack.size(); i++)
    {
        Activity* activity = Application::activitiesStack[Application::activitiesStack.size() - 1 - i];

        View* view = activity->getContentView();
        if (view)
            viewsToDraw.push_back(view);

        if (!activity->isTranslucent())
            break;
    }

    for (size_t i = 0; i < viewsToDraw.size(); i++)
    {
        View* view = viewsToDraw[viewsToDraw.size() - 1 - i];
        view->frame(&frameContext);
    }

    // Muvik 补丁：currentFocus 可能指向已移除/已销毁的视图，
    // 直接 frameHighlight 会崩。这一帧跳过高亮即可。
    if (currentFocus && !Application::isViewDead(currentFocus) &&
        Application::getInputType() != InputType::TOUCH)
    {
        currentFocus->frameHighlight(&frameContext);
    }

    // Notifications
    Application::notificationManager->frame(&frameContext);

    if (isDrawCursor())
    {
        getPlatform()->getInputManager()->drawCursor(frameContext.vg);
    }

    if (debuggingViewEnabled)
    {
        if (!debugLayer)
            debugLayer = new DebugLayer();

        debugLayer->frame(&frameContext);
    }

    // End frame
    nvgResetTransform(Application::getNVGContext()); // scale
    nvgEndFrame(Application::getNVGContext());

    // Post-draw hook：在所有 nanoVG 绘制提交之后执行。
    // 用于让外部（如 libmpv 的 GL 渲染）绘制在最上层，
    // 否则其内容会被随后 flush 的 nanoVG 命令覆盖。
    if (Application::postDrawHook)
        Application::postDrawHook();

    Application::platform->getVideoContext()->endFrame();
}

void Application::exit()
{

    exitEvent.fire();
    Logger::info("Exiting...");

    Application::clear();

    // Free views deletion pool
    for (auto view : Application::deletionPool)
        delete view;

    Application::deletionPool.clear();

    Threading::stop();

    exitDoneEvent.fire();

    delete Application::notificationManager;
    delete Application::platform;
}

void Application::setGlobalQuit(bool enabled)
{
    Application::globalQuitEnabled = enabled;
    for (auto it = Application::activitiesStack.begin(); it != Application::activitiesStack.end(); ++it)
    {
        if (enabled)
            Application::gloablQuitIdentifier = (*it)->registerExitAction();
        else
            (*it)->unregisterAction(Application::gloablQuitIdentifier);
    }
}

void Application::setFPSStatus(bool enabled)
{
    Application::globalFPSToggleEnabled = enabled;
    if (!enabled)
        Application::globalFPS = 60;
}

bool Application::getFPSStatus()
{
    return Application::globalFPSToggleEnabled;
}

size_t Application::getFPS()
{
    return Application::globalFPS;
}

void Application::setLimitedFPS(size_t fps)
{
    Application::limitedFrameTime = fps == 0 ? 0 : 1000000.0f / fps;
}

void Application::setSwapInterval(int interval)
{
    Application::platform->getVideoContext()->setSwapInterval(interval);
}

void Application::notify(const std::string& text)
{
    if (Application::isTextInputActive())
    {
        if (std::find(pendingNotifications.begin(), pendingNotifications.end(), text)
            == pendingNotifications.end())
            pendingNotifications.push_back(text);
        return;
    }
    Application::notificationManager->notify(text);
}

void Application::giveFocus(View* view)
{
    // Muvik 补丁：防御已销毁 / 已移除的视图。
    //
    // 背景：TapGestureRecognizer 的回调捕获 View 裸指针，并在手势结束时
    // 调用 giveFocus(view)。若这次点击触发了界面切换（例如点击列表项
    // push 了一个新 Activity），原 View 可能已被销毁或移出视图树，
    // 之后访问 view->getDefaultFocus()（内部读 this->traits）就是
    // 野指针访问 —— 实测 SIGSEGV，堆栈正是
    //   giveFocus <- TapGestureRecognizer::operator() <- Event::fire。
    //
    // 判据：查「已销毁地址」登记表。
    // 注意不能靠 view->getParent() 之类的检查——在已释放对象上调用
    // 任何方法（包括只读方法）都是未定义行为，实测正是这样崩的。
    if (Application::isViewDead(view))
        return;

    // Muvik 补丁：修复 currentFocus 悬垂（点视频库闪退的真正根因）。
    //
    // 上游实现有两个叠加的缺陷：
    //
    // ① giveFocus(nullptr) 是空操作。
    //    赋值被关在 `newFocus != nullptr` 分支里，所以传 nullptr 时
    //    currentFocus 原封不动 —— 而 View::~View() 正是靠
    //    `giveFocus(nullptr)` 来清除焦点的，于是那句"自查"成了死代码。
    //    结果：焦点所在的 View 被删后，currentFocus 永久悬垂。
    //
    // ② oldFocus 解引用前没有存活检查。
    //    currentFocus 一旦悬垂，下一次任何 giveFocus 都会在
    //    `oldFocus->onFocusLost()` 上崩。
    //
    // 修复后：无条件写 currentFocus，并让 oldFocus 只在确认存活时使用。
    View* oldFocus = Application::currentFocus;

    if (Application::isViewDead(view))
        return;

    View* newFocus = nullptr;
    if (view)
    {
        newFocus = view->getDefaultFocus();
        if (!newFocus)
        {
            // Muvik 补丁：所传视图不可聚焦且其子树无可用焦点（如 SectionHeader、EmptyState），
            // 此时绝不可把 currentFocus 置空摧毁焦点系统，保持当前已有焦点。
            return;
        }
    }

    // oldFocus 可能已经悬垂，解引用前必须查
    const bool oldFocusAlive = oldFocus != nullptr && !Application::isViewDead(oldFocus);

    if (oldFocus == newFocus)
        return;

    if (oldFocusAlive)
        oldFocus->onFocusLost();

    // 关键：无条件写入，使 giveFocus(nullptr) 真正清空焦点
    Application::currentFocus = newFocus;

    if (newFocus == nullptr)
        return;

    Application::globalFocusChangeEvent.fire(newFocus);
    newFocus->onFocusGained();
    Logger::debug("Giving focus to {}", newFocus->describe());
    Application::globalHintsUpdateEvent.fire();
}

bool Application::popActivity(TransitionAnimation animation, std::function<void(void)> cb, bool free)
{
    if (Application::activitiesStack.size() <= 1) // never pop the first activity
        return false;

    Application::blockInputs();

    Activity* last = Application::activitiesStack[Application::activitiesStack.size() - 1];
    last->willDisappear(true);

    last->setInFadeAnimation(true);

    bool fade = animation == TransitionAnimation::FADE;

    Activity* toShow = nullptr;
    // Animate the old activity immediately
    if (Application::activitiesStack.size() > 1)
    {
        toShow = Application::activitiesStack[Application::activitiesStack.size() - 2];
        toShow->hide([]() {}, false, 0);
        toShow->onResume();
        toShow->show([]() {}, false, 0);
    }

    // Focus
    View* newFocus = nullptr;
    while (!Application::focusStack.empty())
    {
        View* candidate = Application::focusStack.back();
        Application::focusStack.pop_back();
        if (candidate && !Application::isViewDead(candidate))
        {
            newFocus = candidate;
            break;
        }
        else
        {
            brls::Logger::debug("丢弃失效焦点栈项 {}", (void*)candidate);
        }
    }

    if (newFocus && (!toShow || newFocus->getParentActivity() == toShow))
    {
        Logger::debug("Giving focus to {}, and removing it from the focus stack", newFocus->describe());
        Application::giveFocus(newFocus);
    }
    else if (toShow)
    {
        View* fallback = toShow->getDefaultFocus();
        if (!fallback || Application::isViewDead(fallback) || !fallback->isFocusable())
            fallback = toShow->getContentView();
        if (fallback)
            Application::giveFocus(fallback);
    }

    // Hide animation (and show previous activity, if any)
    last->hide([last, cb, free]()
        {
        // last is not always the top of the stack, for example, during the animation, another activity is pushed
        for (auto i = activitiesStack.begin(); i != activitiesStack.end(); ++i) {
            if ( *i == last ) {
                Application::activitiesStack.erase(i);
                break;
            }
        }
        cb();
        brls::Logger::debug("Start delete top activity");
        if(free) delete last;
        brls::Logger::debug("Top activity deleted");

        Application::unblockInputs(); },
        fade, last->getShowAnimationDuration(animation));

    return true;
}

std::vector<Activity*> Application::getActivitiesStack()
{
    return activitiesStack;
}

void Application::pushActivity(Activity* activity, TransitionAnimation animation)
{
    Application::blockInputs();

    // Focus
    if (!Application::activitiesStack.empty() && Application::currentFocus != nullptr)
    {
        Logger::debug("Pushing {} to the focus stack", Application::currentFocus->describe());
        Application::focusStack.push_back(Application::currentFocus);
    }

    // Create the activity content view
    activity->setContentView(activity->createContentView());
    activity->onContentAvailable();
    activity->resizeToFitWindow();

    if (!Application::activitiesStack.empty())
    {
        Activity* last = Application::activitiesStack[Application::activitiesStack.size() - 1];
        last->onPause();
    }

    bool fadeIn = animation == TransitionAnimation::FADE || animation == TransitionAnimation::SLIDE_LEFT || animation == TransitionAnimation::SLIDE_RIGHT; // wait for the old activity animation to be done before showing the new one?

    if (Application::globalQuitEnabled)
        Application::gloablQuitIdentifier = activity->registerExitAction();

    // Layout and prepare activity
    activity->willAppear(true);
    Application::giveFocus(activity->getDefaultFocus());

    if (!fadeIn) // No animations
    {
        brls::Logger::debug("push activity to the stack");
        Application::activitiesStack.push_back(activity);
        Application::unblockInputs();
    }
    else
    {
        activity->hide([]() {}, false, 0);

        brls::Logger::debug("push activity to the stack");
        Application::activitiesStack.push_back(activity);
        float duration = activity->getShowAnimationDuration(animation);
        activity->show([]()
            { Application::unblockInputs(); },
            duration > 0, duration);
    }
}

void Application::clear()
{
    for (Activity* activity : Application::activitiesStack)
    {
        activity->willDisappear(true);
        delete activity;
    }

    Application::activitiesStack.clear();
}

Theme Application::getTheme()
{
    if (Application::getThemeVariant() == ThemeVariant::LIGHT)
        return Theme::getLightTheme();
    else
        return Theme::getDarkTheme();
}

ThemeVariant Application::getThemeVariant()
{
    return Application::platform->getThemeVariant();
}

ImeManager* Application::getImeManager()
{
    return Application::platform->getImeManager();
}

std::string Application::getLocale()
{
    return Application::getPlatform()->getLocale();
}

void Application::addToFreeQueue(View* view)
{
    if (std::binary_search(deletionPool.cbegin(), deletionPool.cend(), view))
        return;

    brls::Logger::verbose("Application::addToFreeQueue {}", view->describe());

    Application::deletionPool.push_back(view);
}

void Application::tryDeinitFirstResponder(View* view)
{
    if (!view)
        return;

    // Interrupt current gestures if presented
    for (size_t i = 0; i < currentTouchState.size(); i++)
    {
        if (currentTouchState[i].view == view)
        {
            currentTouchState[i].view->interruptGestures(false);
            currentTouchState[i].view = nullptr;
        }
    }

    if (currentMouseState.view == view)
    {
        currentMouseState.view->interruptGestures(false);
        currentMouseState.view = nullptr;
    }
}

bool Application::loadFontFromFile(std::string fontName, std::string filePath)
{
    int handle = nvgCreateFont(Application::getNVGContext(), fontName.c_str(), filePath.c_str());

    if (handle == FONT_INVALID)
    {
        Logger::warning("Could not load the font \"{}\"", fontName);
        return false;
    }

    Application::fontStash[fontName] = handle;
    return true;
}

bool Application::loadFontFromMemory(std::string fontName, void* address, size_t size, bool freeData)
{
    int handle = nvgCreateFontMem(Application::getNVGContext(), fontName.c_str(), (unsigned char*)address, size, freeData);

    if (handle == FONT_INVALID)
    {
        Logger::warning("Could not load the font \"{}\"", fontName);
        return false;
    }

    Application::fontStash[fontName] = handle;
    return true;
}

void Application::crash(std::string text)
{
    // To be implemented
}

void Application::blockInputs(bool muteSounds)
{
    Application::muteSounds |= muteSounds;
    Application::blockInputsTokens += 1;
    getGlobalHintsUpdateEvent()->fire();
    Logger::debug("Adding an inputs block token (tokens={})", Application::blockInputsTokens);
}

void Application::unblockInputs()
{
    Application::blockInputsTokens -= 1;

    if (Application::blockInputsTokens <= 0)
        muteSounds = false;

    getGlobalHintsUpdateEvent()->fire();
    Logger::debug("Removing an inputs block token (tokens={})", Application::blockInputsTokens);
}

bool Application::isInputBlocks()
{
    return Application::blockInputsTokens > 0;
}

void Application::setSwapInputKeys(bool swap)
{
    swapInputKeys = swap;
    getGlobalHintsUpdateEvent()->fire();
}

NVGcontext* Application::getNVGContext()
{
    return Application::platform->getVideoContext()->getNVGContext();
}

void Application::setCommonFooter(std::string footer)
{
    Application::commonFooter = footer;
}

std::string* Application::getCommonFooter()
{
    return &Application::commonFooter;
}

void Application::setWindowSize(int width, int height)
{
    Application::windowWidth  = width;
    Application::windowHeight = height;

    // Rescale UI
    Application::windowScale   = (float)width / (float)ORIGINAL_WINDOW_WIDTH;
    Application::contentWidth  = (float)ORIGINAL_WINDOW_WIDTH;
    Application::contentHeight = std::ceil((float)height / Application::windowScale);

    for (Activity* activity : Application::activitiesStack)
        activity->onWindowSizeChanged();

    brls::Application::setActiveEvent(true);
}

void Application::onWindowResized(int width, int height)
{
    // Trigger event when Window size is stable
    static size_t iter = 0;
    brls::cancelDelay(iter);
    iter = brls::delay(100, [width, height]()
        {
            Application::setWindowSize(width, height);
            Application::getWindowSizeChangedEvent()->fire();

            Logger::info("Window size changed to {}x{}, content size: {}x{} windowScale: {}",
                width, height, contentWidth, contentHeight, Application::windowScale);
            brls::Logger::info("scale factor: {}",
                Application::getPlatform()->getVideoContext()->getScaleFactor());
        });
}

void Application::setWindowPosition(int x, int y)
{
    Application::windowXPos = x;
    Application::windowYPos = y;
}

void Application::onWindowReposition(int x, int y)
{
    static size_t iter = 0;
    brls::cancelDelay(iter);
    iter = brls::delay(500, [x, y]()
        {
            Logger::info("Window position changed to {}x{}", x, y);
            Application::setWindowPosition(x, y); });
}

std::string Application::getTitle()
{
    return Application::title;
}

GenericEvent* Application::getGlobalFocusChangeEvent()
{
    return &Application::globalFocusChangeEvent;
}

VoidEvent* Application::getGlobalHintsUpdateEvent()
{
    return &Application::globalHintsUpdateEvent;
}

Event<InputType>* Application::getGlobalInputTypeChangeEvent()
{
    return &Application::globalInputTypeChangeEvent;
}

VoidEvent* Application::getRunLoopEvent()
{
    return &Application::runLoopEvent;
}

VoidEvent* Application::getExitEvent()
{
    return &Application::exitEvent;
}

VoidEvent* Application::getExitDoneEvent()
{
    return &Application::exitDoneEvent;
}

VoidEvent* Application::getWindowSizeChangedEvent()
{
    return &Application::windowSizeChangedEvent;
}

VoidEvent* Application::getWindowCreationDoneEvent()
{
    return &Application::windowCreationDoneEvent;
}

VoidEvent* Application::getWindowShouldCloseEvent()
{
    return &Application::windowShouldCloseEvent;
}

Event<bool>* Application::getWindowFocusChangedEvent()
{
    return &Application::windowFocusChangedEvent;
}

int Application::getFont(std::string fontName)
{
    if (Application::fontStash.count(fontName) == 0)
        return FONT_INVALID;

    return Application::fontStash[fontName];
}

int Application::getDefaultFont()
{
#ifdef __SWITCH__
    static int regular = Application::getFont(FONT_CHINESE_SIMPLIFIED);
#else
    static int regular = Application::getFont(FONT_REGULAR);
#endif
    return regular;
}

bool Application::XMLViewsRegisterContains(std::string name)
{
    return Application::xmlViewsRegister.count(name) > 0;
}

XMLViewCreator Application::getXMLViewCreator(std::string name)
{
    return Application::xmlViewsRegister[name];
}

void Application::registerBuiltInXMLViews()
{
    Application::registerXMLView("brls:Box", Box::create);
    Application::registerXMLView("brls:Rectangle", Rectangle::create);
    Application::registerXMLView("brls:AppletFrame", AppletFrame::create);
    Application::registerXMLView("brls:Label", Label::create);
    Application::registerXMLView("brls:TabFrame", TabFrame::create);
    Application::registerXMLView("brls:Sidebar", Sidebar::create);
    Application::registerXMLView("brls:Header", Header::create);
    Application::registerXMLView("brls:ScrollingFrame", ScrollingFrame::create);
    Application::registerXMLView("brls:HScrollingFrame", HScrollingFrame::create);
    Application::registerXMLView("brls:RecyclerFrame", RecyclerFrame::create);
    Application::registerXMLView("brls:Image", Image::create);
    Application::registerXMLView("brls:Padding", Padding::create);
    Application::registerXMLView("brls:Button", Button::create);
    Application::registerXMLView("brls:CheckBox", CheckBox::create);
    Application::registerXMLView("brls:Hints", Hints::create);
    Application::registerXMLView("brls:Slider", Slider::create);
    Application::registerXMLView("brls:BottomBar", BottomBar::create);
    Application::registerXMLView("brls:ProgressSpinner", ProgressSpinner::create);

    // Cells
    Application::registerXMLView("brls:DetailCell", DetailCell::create);
    Application::registerXMLView("brls:RadioCell", RadioCell::create);
    Application::registerXMLView("brls:BooleanCell", BooleanCell::create);
    Application::registerXMLView("brls:SelectorCell", SelectorCell::create);
    Application::registerXMLView("brls:InputCell", InputCell::create);
    Application::registerXMLView("brls:InputNumericCell", InputNumericCell::create);
    Application::registerXMLView("brls:SliderCell", SliderCell::create);

    // Widgets
    Application::registerXMLView("brls:Account", AccountWidget::create);
    Application::registerXMLView("brls:Battery", BatteryWidget::create);
    Application::registerXMLView("brls:Wireless", WirelessWidget::create);
}

void Application::registerXMLView(std::string name, XMLViewCreator creator)
{
    Application::xmlViewsRegister[name] = creator;
}

} // namespace brls
