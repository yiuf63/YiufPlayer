/*
    Copyright 2019-2021 natinusala
    Copyright 2019 p-sam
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

#include <algorithm>
#include <chrono>

#include <functional>

#include <unordered_set>
#include <unordered_map>

#include <borealis/core/activity.hpp>
#include <borealis/core/audio.hpp>
#include <borealis/core/font.hpp>
#include <borealis/core/frame_context.hpp>
#include <borealis/core/logger.hpp>
#include <borealis/core/platform.hpp>
#include <borealis/core/style.hpp>
#include <borealis/core/theme.hpp>
#include <borealis/core/view.hpp>
#include <borealis/core/notification_manager.hpp>
#include <borealis/views/label.hpp>
#include <deque>
#include <vector>

#ifdef __WINRT__
#ifdef main
#undef main
#endif
#define main SDL_main
#endif

namespace brls
{

// Input types for entire app
enum class InputType
{
    // Muvik 补丁：把「手柄」与「键盘」区隔开。
    //
    // 上游只有 GAMEPAD / TOUCH 两种，注释写明 "Gamepad or keyboard"，
    // 于是键盘操作也会被当作手柄：界面底部始终显示 A/B/X/Y 的手柄图标，
    // 与用户实际按的 Enter/Esc 对不上。
    //
    // 新增 KEYBOARD 后：
    //   - 键盘导航时 inputType 变为 KEYBOARD，提示栏显示键盘字符
    //   - 手柄仍有实体输入时切换回 GAMEPAD
    // 默认仍为 GAMEPAD，保持掌机上电即用的行为。
    GAMEPAD,  // 手柄
    KEYBOARD, // 物理键盘
    TOUCH,    // 触摸屏
    MOUSE,    // 鼠标（桌面键鼠模式的指针交互）
};

class DebugLayer;
class EditTextDialog;

typedef std::function<View*(void)> XMLViewCreator;

class Application
{
  public:
    friend class EditTextDialog;

    static inline uint32_t ORIGINAL_WINDOW_WIDTH  = 1280;
    static inline uint32_t ORIGINAL_WINDOW_HEIGHT = 720;

    /**
     * Inits the borealis application.
     * Returns true if it succeeded, false otherwise.
     */
    static bool init();

    /**
     * Creates the application window with the given title.
     * Must be called after calling init().
     */
    static void createWindow(std::string title);

    /**
     * Application main loop iteration.
     * Must be called in an infinite loop until it returns false.
     */
    static bool mainLoop();

    static Platform* getPlatform();
    static AudioPlayer* getAudioPlayer();

    static NVGcontext* getNVGContext();
    inline static float contentWidth, contentHeight;

    inline static unsigned windowWidth, windowHeight;

    inline static int windowXPos, windowYPos;

    /**
     * Called by the video context when the content window is resized
     */
    static void onWindowResized(int width, int height);

    /**
     * Do not call this function, use it internally.
     * Called when the video context is ready (to setup the initial content scaling).
     */
    static void setWindowSize(int width, int height);

    /**
     * Called by the video context when the content window is Repositioned
     */
    static void onWindowReposition(int xPos, int yPos);

    /**
     * Do not call this function, use it internally.
     * Called when the video context is ready (to setup the initial window position).
     */
    static void setWindowPosition(int xPos, int yPos);

    static std::vector<Activity*> getActivitiesStack();

    /**
     * Pushes a view on this applications's view stack.
     *
     * The view will automatically be resized to take
     * the whole screen.
     *
     * The view will gain focus if applicable.
     *
     * The first activity to be pushed cannot be popped.
     */
    static void pushActivity(Activity* view, TransitionAnimation animation = TransitionAnimation::FADE);

    /**
     * Pops the last pushed activity from the stack
     * and gives focus back where it was before.
     *
     * return false if no actifity to pop.
     */
    static bool popActivity(
        TransitionAnimation animation = TransitionAnimation::FADE, std::function<void(void)> cb = [] {}, bool free = true);

    /**
     * Gives the focus to the given view
     * or clears the focus if given nullptr.
     */
    static void giveFocus(View* view);

    inline static Style getStyle()
    {
        return brls::getStyle();
    }

    static Theme getTheme();
    static ThemeVariant getThemeVariant();

    static ImeManager* getImeManager();

    // 帧末回调：在 nvgEndFrame 之后、交换缓冲之前执行。
    // 供需要在 nanoVG 之上绘制的模块使用（如 libmpv 视频渲染）。
    static inline std::function<void()> postDrawHook = nullptr;

    /**
     * Loads a font from a given file and stores it in the font stash.
     * Returns true if the operation succeeded.
     */
    static bool loadFontFromFile(std::string fontName, std::string filePath);

    /**
     * Loads a font from a given memory buffer and stores it in the font stash.
     * Returns true if the operation succeeded.
     */
    static bool loadFontFromMemory(std::string fontName, void* data, size_t size, bool freeData);

    /**
     * Returns the nanovg handle to the given font name, or FONT_INVALID if
     * no such font is currently loaded.
     */
    static int getFont(std::string fontName);

    static int getDefaultFont();

    static void notify(const std::string& text);

    static void onControllerButtonPressed(enum ControllerButton button, bool repeating);

    static void onKeyboardPressed(BrlsKeyCombination key, bool repeating);

    /**
     * "Crashes" the app (displays a fullscreen CrashFrame)
     */
    static void crash(std::string text);

    static void quit();

    /**
     * Blocks any and all user inputs
     */
    static void blockInputs(bool muteSounds = false);

    /**
     * Unblocks inputs after a call to
     * blockInputs()
     */
    static void unblockInputs();

    static bool isInputBlocks();

    static const ControllerState& getControllerState();

    static void setCommonFooter(std::string footer);
    static std::string* getCommonFooter();

    inline static float windowScale;

    /**
     * Sets whether BUTTON_START will globally be used to close the application.
     */
    static void setGlobalQuit(bool enabled);

    static void setFPSStatus(bool enabled);
    static bool getFPSStatus();
    static size_t getFPS();

    /**
     * Set the FPS limit
     * @param fps 0 to disable limit
     */
    static void setLimitedFPS(size_t fps);

    /**
     * Set the swap interval
     * Must be called after createWindow. On some platforms, it is impossible to set it back
     * to 0 after setting it to a non-zero values, so you can use
     * `VideoContext::swapInterval = 0;` (#include "borealis/core/video.hpp") before creating the window.
     *
     * Test results:
     *
     * ## Platforms that always vsync (interval: 1):
     * iOS18/GLES3/SDL
     * PS4/GLES2/SDL
     *
     * ## Platforms that only support enable and disable vsync (interval: 0,1):
     * Android9/GLES2/SDL
     * macOS13.0+/GL3.2/GLFW (will fixed to 120fps with vsync enabled, https://github.com/glfw/glfw/pull/2277)
     * Windows11/GL3.2/GLFW
     * Linux Wayland/GL3.2/GLFW
     *
     * ## Platforms that not support disable vsync (interval: 1,2,3,4):
     * Windows11/D3D11/GLFW
     * Switch/DEKO3D
     *
     * ## Platforms that support arbitrary values (interval: 0,1,2,3,4):
     * PsVita/GXM
     * PsVita/GLES2/SDL
     * macOS13.0+/GL3.2/SDL
     * Linux X11/GL3.2/GLFW
     * Linux X11/GL3.2/SDL
     * Linux Wayland/GL3.2/SDL
     * Switch/GL4.3/GLFW
     * Switch/GL4.3/SDL
     *
     * @param interval 0 to disable vsync
     */
    static void setSwapInterval(int interval);

    /**
     * If the value is set to true, the program will limit FPS to Application::DeactivatedFPS
     * after Application::DeactivatedTime milliseconds of inactivity.
     *
     * default is false;
     */
    static void setAutomaticDeactivation(bool value);
    static bool getAutomaticDeactivation();
    static bool hasActiveEvent();
    static void setActiveEvent(bool value);
    static void setDeactivatedTime(int millisecond);
    static void setDeactivatedFPS(int value);
    static int getDeactivatedFPS();
    static double getDeactivatedFrameTime();

    static GenericEvent* getGlobalFocusChangeEvent();
    static VoidEvent* getGlobalHintsUpdateEvent();
    static Event<InputType>* getGlobalInputTypeChangeEvent();
    static VoidEvent* getRunLoopEvent();
    static VoidEvent* getExitEvent();
    static VoidEvent* getExitDoneEvent();
    static VoidEvent* getWindowSizeChangedEvent();
    static VoidEvent* getWindowCreationDoneEvent();
    static VoidEvent* getWindowShouldCloseEvent();
    static Event<bool>* getWindowFocusChangedEvent();

    static View* getCurrentFocus();

    static std::string getTitle();

    /**
     * Registers a view to be created from XML. You must give the name of the XML node as well
     * as a function that creates the view.
     *
     * If you need attributes, register them with the given functions in the view
     * class constructor directly. They will be called one by one after the view is instantiated.
     *
     * You should not add any children in the function, it is already taken care of.
     */
    static void registerXMLView(std::string name, XMLViewCreator creator);

    static bool XMLViewsRegisterContains(std::string name);
    static XMLViewCreator getXMLViewCreator(std::string name);

    /**
     * Returns the current system locale.
     */
    static std::string getLocale();

    static void addToFreeQueue(View* view);

    /**
     * Returns the current input type.
     */
    inline static InputType getInputType()
    {
        return inputType;
    }

    // P2-4：底部提示用的「最后输入设备」—— 与即时 inputType 分开做 500ms 防抖，
    // 避免鼠标轻微移动立刻把提示改成鼠标键帽。
    inline static InputType getHintInputType()
    {
        return hintInputType;
    }

    inline static void enableDebuggingView(bool enable)
    {
        debuggingViewEnabled = enable;
    }

    inline static bool isDebuggingViewEnabled()
    {
        return debuggingViewEnabled;
    }

    static void setSwapInputKeys(bool swap);

    inline static bool isSwapInputKeys()
    {
        return swapInputKeys;
    }

    static void setDrawCoursor(bool draw);

    inline static bool isDrawCursor()
    {
        return drawCoursor;
    }

    // Muvik 补丁：鼠标位置 / 最近鼠标活动时间 / 文本输入态。
    // 菜单悬停、视频 OSD 鼠标移动与指针自动隐藏都依赖这些只读查询。
    inline static Point getMousePosition()
    {
        return mousePosition;
    }
    inline static Time getMouseLastActivityUsec()
    {
        return lastMouseActivityTime;
    }
    inline static bool isMouseIdleForMs(int ms)
    {
        if (lastMouseActivityTime == 0)
            return false;
        Time now = getCPUTimeUsec();
        return now > lastMouseActivityTime &&
               (now - lastMouseActivityTime) > (Time)ms * 1000;
    }
    inline static bool isTextInputActive()
    {
        return textInputCount > 0;
    }
    static void pushTextInput();
    static void popTextInput();

    // Muvik 补丁：测试用鼠标事件注入。走与真实鼠标相同的 processInput
    // 管线（hover / 点击 / 右键返回 / 滚轮 / 播放器 OSD）。
    static void injectRawMouse(Point position, Point offset, Point scroll,
                               bool left, bool middle, bool right);
    // 测试用：模拟某个物理键的按下/抬起状态（供 ACTION_KEYBOARD 的
    // watchedKeys 路径测试，例如文本对话框里的 Enter/Esc/Backspace）。
    static void injectKeyState(BrlsKeyboardScancode key, bool pressed);

    inline static bool isHintsLiteMode()
    {
        return hintsLiteMode;
    }

    // Set hints lite mode, which will only show hints for A button and B button
    inline void static setHintsLiteMode(const bool value)
    {
        hintsLiteMode = value;
    }

    // Muvik 补丁：已销毁视图的地址登记表。
    //
    // 问题：TapGestureRecognizer 的回调按值捕获了 View*，手势结束时无条件
    // 调用 giveFocus(view)。如果这次点击触发了界面切换（点列表项 push
    // 新 Activity、或切标签页导致旧 Tab 被 delete），该 View 已析构，
    // 之后再对它调用任何方法——**包括 getParent() 这种「检查」**——
    // 都是对已释放内存的访问，实测 SIGSEGV。
    //
    // 因此判断「还活着吗」不能靠问这个对象，只能靠外部登记：
    //   View 析构时把自己的地址放进 deadViews，giveFocus 先查这张表。
    //
    // Muvik 补丁：「地址复用误判」不是极低概率，而是重建列表的必经之路。
    // clearViews 销毁一排卡片后，新卡片立刻 malloc 到同一个地址 ——
    // 旧的死亡登记还在表里，isViewDead(新对象) 返回 true，
    // giveFocus 对着活对象静默返回，焦点留在旧位置上
    // （实测：手柄进媒体库文件夹后偶发停在返回行，按 A 直接退出）。
    // 修复：View 构造时把地址从表里摘除（unmarkViewDead），登记表重新自洽。
    static bool isViewDead(const void* p)
    {
        if (p == nullptr) return false;
        return deadViews.count(p) > 0;
    }
    static void markViewDead(const void* p)
    {
        if (p == nullptr) return;
        deadViews.insert(p);
    }
    static void unmarkViewDead(const void* p)
    {
        if (p == nullptr) return;
        deadViews.erase(p);
    }

    // Muvik 补丁：供自动化冒烟测试注入按键。
    //
    // 直接暴露 handleAction 而不是让测试自己调 lambda：
    // 只有走完整按键路径，才能验证「动作是否真的挂在焦点链上」。
    // 这一点曾经出过事故——崩溃修好后，按 A 打不开视频，
    // 而所有「像素/进程」类检查依然全绿。
    static bool injectButton(ControllerButton button, bool repeating = false)
    {
        // 诊断：确认分发结果（仅 [smoke] 场景打印，避免正常运行时刷屏）
        bool handled = handleAction(ACTION_GAMEPAD, button, repeating);
        brls::Logger::info("[inject] button={} handled={} focus={}",
                           static_cast<int>(button), handled,
                           (void*)Application::currentFocus);
        if (handled)
            return true;
        onControllerButtonPressed(button, repeating);
        return true;
    }

    // Muvik 补丁：由输入层回报「这次操作来自键盘还是手柄」。
    // 设置 actualInputType 是 setInputType 的 public 包装，
    // 供平台输入管理器（GLFW/SDL）调用，用于让提示栏显示正确的按键图标。
    static void reportInputSource(bool fromKeyboard)
    {
        setInputType(fromKeyboard ? InputType::KEYBOARD : InputType::GAMEPAD);
    }

    // Muvik 补丁：鼠标悬停视图。
    // 与 currentFocus 分离：鼠标移到卡片上只记录 hover 目标（绘制 1.5dp
    // 悬停边框），不改变键盘/手柄的导航焦点。点击后才由 TapGesture 改焦点。
    static View* getHoveredView()
    {
        if (hoveredView && isViewDead(hoveredView))
            hoveredView = nullptr;
        return hoveredView;
    }
    static void setHoveredView(View* v)
    {
        hoveredView = v;
    }

    // Muvik 补丁：返回当前栈顶 Activity。
    //
    // 用途：视频渲染发生在 postDrawHook（nvgEndFrame 之后），而 Dialog 是
    // 「压栈的新 Activity」。被对话框覆盖时，播放器视图仍在栈中、渲染钩子
    // 仍在生效，若不判断就会把对话框整屏盖掉。业务代码需要一个只读的
    // 栈顶查询来做这个判断，故新增此接口，不改动既有行为。
    static Activity* getTopActivity()
    {
        return activitiesStack.empty() ? nullptr : activitiesStack.back();
    }

    // 逐个析构 Activity 栈里的对象并清空，**同时清掉删除池**。
    //
    // 用途：进程正常退出（`main()` return）时栈里的 Activity 不会被析构，
    // 任何「在析构函里做收尾」的逻辑都不会执行 —— 例如播放器补存进度。
    //
    // 为什么不能只调 `clear()`：
    //   `Activity::~Activity()` 对 contentView 调的是 `freeView()`，
    //   而 `freeView()` 只是 `addToFreeQueue(this)` —— **不立即 delete**。
    //   真正的 delete 发生在主循环每帧开头（application.cpp:212），
    //   而我们已经退出主循环，那一帧永远不会到来。
    //   结果：View 的析构函数仍然不执行，收尾逻辑照样丢。
    //
    // 所以这里补上删除池的清理（与 `Application::exit()` 里的做法一致）。
    static void shutdownActivities()
    {
        clear();
        for (auto* v : deletionPool)
        {
            if (v) delete v;
        }
        deletionPool.clear();
    }

    static FontStash* getFontStash()
    {
        return &fontStash;
    }

    static void tryDeinitFirstResponder(View* view);

    static void addToWatchedKeys(const BrlsKeyCombination key);

    static void removeWatchedKeys(const BrlsKeyCombination key);

  private:
    inline static bool inited               = false;
    inline static bool quitRequested        = false;
    inline static bool debuggingViewEnabled = false;
    inline static bool swapInputKeys        = false;
    inline static bool drawCoursor          = false;

    inline static Platform* platform = nullptr;

    inline static std::string title;

    inline static FontStash fontStash;

    inline static std::vector<Activity*> activitiesStack;
    inline static std::unordered_set<const void*> deadViews;  // Muvik：已销毁视图地址（构造时摘除，见 isViewDead 注释）
    inline static std::vector<View*> focusStack;
    inline static std::deque<View*> deletionPool;

    inline static View* currentFocus = nullptr;
    inline static View* hoveredView = nullptr;
    inline static std::vector<TouchState> currentTouchState;
    inline static MouseState currentMouseState;
    inline static NotificationManager* notificationManager;

    // Return true if input type was changed
    static bool setInputType(InputType type);

    inline static InputType inputType = InputType::GAMEPAD;
    inline static Point mousePosition {};
    inline static Time lastMouseActivityTime = 0;
    inline static int textInputCount = 0;
    inline static RawMouseState injectedMouse {};
    inline static bool hasInjectedMouse = false;
    inline static std::unordered_map<int, bool> simulatedKeyStates;
    inline static std::vector<BrlsKeyState> watchedKeys;
    inline static std::vector<BrlsKeyState> oldWatchedKeys;
    inline static std::unordered_map<int, int> watchedKeysMap;
    inline static ControllerState controllerState = {};

    inline static void processInput();
    inline static bool internalMainLoop();

    inline static void updateFPS();

    inline static unsigned blockInputsTokens = 0; // any value > 0 means inputs are blocked
    inline static bool muteSounds            = false;

    inline static std::string commonFooter;

    inline static bool globalQuitEnabled                = false;
    inline static ActionIdentifier gloablQuitIdentifier = ACTION_NONE;
    inline static bool globalFPSToggleEnabled           = false;
    inline static size_t globalFPS                      = 60;
    inline static Time limitedFrameTime                 = 0;
    inline static Time frameStartTime                   = 0;
    inline static bool hintsLiteMode                    = false;

    inline static bool deactivatedBehavior = false;
    inline static bool activeEvent         = false;
    inline static Time lastActiveTime      = 0;
    inline static int deactivatedFPS       = 5; // FPS 5
    inline static int deactivatedTime      = 5000000; // 5s

    inline static View* repetitionOldFocus = nullptr;
    inline static InputType hintInputType = InputType::GAMEPAD;
    inline static InputType pendingHintInputType = InputType::GAMEPAD;
    inline static bool hintSwitchPending = false;
    inline static std::chrono::steady_clock::time_point hintSwitchAt{};

    inline static GenericEvent globalFocusChangeEvent;
    inline static VoidEvent globalHintsUpdateEvent;
    inline static Event<InputType> globalInputTypeChangeEvent;
    inline static VoidEvent runLoopEvent;
    inline static VoidEvent exitEvent;
    inline static VoidEvent exitDoneEvent;
    inline static VoidEvent windowSizeChangedEvent;
    inline static VoidEvent windowCreationDoneEvent;
    inline static VoidEvent windowShouldCloseEvent;
    inline static Event<bool> windowFocusChangedEvent;

    inline static std::unordered_map<std::string, XMLViewCreator> xmlViewsRegister;

    static void navigate(FocusDirection direction, bool repeating);

    static void frame();
    static void clear();
    static void exit();

    /**
     * Handles actions for the currently focused view and
     * the given button
     * Returns true if at least one action has been fired
     */
    static bool handleAction(ActionType type, int button, bool repeating);

    static void registerBuiltInXMLViews();

    inline static DebugLayer* debugLayer = nullptr;
};

} // namespace brls
