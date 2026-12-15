#include "utils/display_mode.hpp"
#include "view/media_cell.hpp"
// 功能级冒烟测试（自检钩子）。
//
// 为什么需要这个：
//   项目此前 65 项自动检查全都是「看像素 / 看进程有没有崩」。
//   这两类指标无法回答最重要的问题——**点了之后真的有用吗**。
//   实际发生过：崩溃修好了，但点击任何视频都打不开、返回上级也无效，
//   而所有自动检查依然全绿。因为「没崩」不等于「功能正常」。
//
// 做法：
//   用 Application::handleAction() 注入真实按键（与手柄路径完全一致，
//   而不是自己调 lambda），每一步之后断言可观测的状态变化：
//     · 活动栈深度    —— 页面有没有真的压栈/出栈
//     · MediaLibrary  —— 数据层是否就绪
//     · mpv 属性      —— 播放器有没有真的加载文件
//   任何一条断言失败即打印 FAIL 并以非零码退出，供 CI 捕获。

#include <chrono>
#include <cstdlib>
#include <functional>
#include <string>
#include <thread>
#include <vector>
#include "selftest/functional_smoke.hpp"

#if defined(ANDROID)
#include <sys/system_properties.h>
#endif

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

#include <borealis.hpp>
#include <borealis/core/application.hpp>

#include "activity/file_browser_activity.hpp"
#include "model/media_library.hpp"
#include "utils/app_paths.hpp"

namespace muvik {

namespace {

struct Step {
    int delay_ms;           // 距上一步的等待
    const char* name;
    std::function<void()> action;
};

int g_failures = 0;

void check(const char* what, bool ok, const std::string& detail = "") {
    if (ok) {
        brls::Logger::info("[smoke] PASS  {}", what);
    } else {
        ++g_failures;
        brls::Logger::error("[smoke] FAIL  {}  {}", what, detail);
    }
}

size_t stackDepth() {
    return brls::Application::getActivitiesStack().size();
}

} // namespace

void runFunctionalSmoke() {
    const char* env = std::getenv("MUVIK_SMOKE");
#if defined(ANDROID)
    // Android 上无法从 adb 直接给 Activity 传环境变量，
    // 因此额外读取系统属性：adb shell setprop debug.muvik.smoke 1
    // 这样实机也能跑同一套交互自检。
    if (!env) {
        // Android 上无法从 adb 给 Activity 传环境变量，
        // 额外读系统属性：adb shell setprop debug.muvik.smoke 1
        char prop[PROP_VALUE_MAX] = {0};
        if (__system_property_get("debug.muvik.smoke", prop) > 0 && prop[0] == '1') {
            env = prop;
        }
    }
#endif
    if (!env) return;

    // 预置条件：必须有媒体库数据，否则「点击视频」无从谈起
    auto videos = MediaLibrary::getInstance().getVideos();
    brls::Logger::info("[smoke] 视频库条目数: {}", videos.size());

    std::vector<Step> steps;

    // 1. 基线
    steps.push_back({200, "初始活动栈", []() {
        check("启动后有活动页面", stackDepth() >= 1,
              "深度=" + std::to_string(stackDepth()));
    }});

    // 2. 等媒体库扫描完成。
    //    这一步之前不存在，导致测试在扫描进行中就断言「库有内容」，
    //    于是「按 A 播放」必然失败——但那是测试太早，不是产品坏了。
    //    真实产品同样存在这个窗口：首次进入时库为空、点击无反应。
    steps.push_back({2500, "等待媒体库扫描", []() {
        auto videos = MediaLibrary::getInstance().getVideos();
        check("扫描完成后视频库非空", !videos.empty(),
              "视频数=" + std::to_string(videos.size()) +
              " 扫描中=" + (MediaLibrary::getInstance().isScanning() ? "是" : "否"));
    }});

    // 2.5 切到「媒体库」标签（索引 0）。
    //     默认也可能停在其他页上；只有媒体库的第一项是影片卡片，
    //     按 A 才会打开播放页。
    steps.push_back({300, "切到媒体库", []() {
        auto* act = brls::Application::getTopActivity();
        if (!act) { check("找到活动", false, "getTopActivity 返回空"); return; }
        auto* fb = dynamic_cast<muvik::FileBrowserActivity*>(act);
        check("顶层是 FileBrowserActivity", fb != nullptr,
              fb ? "ok" : "类型不符");
        if (fb) fb->selectTabForTest(0);   // 0 = 媒体库
    }});

    // 2.6 L1 / R1 必须能切标签页。
    //
    //     这是一个**真实发生过的缺陷**：顶部标签栏两侧一直画着
    //     L1/R1 的键位提示，但从没绑定过动作 —— 按下去毫无反应。
    //     界面上明写着能用，实际不能用，用户只会认为手柄坏了。
    //
    //     断言的是「活动标签页索引真的变了」，不是「没崩溃」——
    //     只测崩溃的话，这个缺陷永远发现不了。
    steps.push_back({300, "L1/R1 切换标签页", []() {
        auto* fb = dynamic_cast<muvik::FileBrowserActivity*>(
            brls::Application::getTopActivity());
        if (!fb) { check("L1/R1：顶层是 FileBrowserActivity", false); return; }

        fb->selectTabForTest(0);
        // **切页后顶部标签栏必须跟着高亮。**
        // 真实缺陷：内容区切了、标签栏还停在第一项，用户看不出自己在哪页。
        {
            fb->selectTabForTest(2);
            const int bar = fb->tabBarActiveForTest();
            check("切页后标签栏同步高亮", bar == 2,
                  "标签栏=" + std::to_string(bar) + "（期望 2）");
            fb->selectTabForTest(0);
        }
        brls::Application::injectButton(brls::BUTTON_RB);
        const int afterR = fb->activeTabForTest();
        check("按 R1 切到下一个标签页", afterR == 1,
              "索引=" + std::to_string(afterR) + "（期望 1）");

        brls::Application::injectButton(brls::BUTTON_LB);
        const int afterL = fb->activeTabForTest();
        check("按 L1 回到上一个标签页", afterL == 0,
              "索引=" + std::to_string(afterL) + "（期望 0）");

        // 边界：在第 0 页按 L1 应该绕到最后一页，而不是卡住
        brls::Application::injectButton(brls::BUTTON_LB);
        const int wrapped = fb->activeTabForTest();
        check("在第 0 页按 L1 绕到最后一页", wrapped == 3,
              "索引=" + std::to_string(wrapped) + "（期望 3）");

        // **键盘 → 手柄按键映射。**
        //
        // 使用指南承诺空格=确定、Esc=返回、方向键=导航，
        // 但这条路径从没被验证过（注入键盘事件需要走
        // `getKeyboardKeyStateChanged()->fire()`，不是 injectButton）。
        //
        // 这里验证：在焦点位于标签栏时，键盘右键应当等价于手柄右键。
        {
            fb->selectTabForTest(0);
            const int before_tab = fb->activeTabForTest();
            auto* im = brls::Application::getPlatform()->getInputManager();
            if (im && im->getKeyboardKeyStateChanged()) {
                brls::KeyState ks{};
                ks.key = brls::BRLS_KBD_KEY_RIGHT;
                ks.pressed = true;
                im->getKeyboardKeyStateChanged()->fire(ks);
                brls::KeyState ks2 = ks;
                ks2.pressed = false;
                im->getKeyboardKeyStateChanged()->fire(ks2);
                // **别拿「切标签页」当判据。**
                //
                // 第一版写「键盘右键应切到下一个标签页」，实测 FAIL：
                // 映射日志确认触发了（`[KBD] 键盘右键 -> BUTTON_RIGHT`），
                // 但标签栏根本不吃方向键 —— 它只响应 RB/LB。
                // 判据选错了场景，不是映射有问题。
                //
                // 正确判据：验证**按键确实被分发出去**。
                // `injectButton` 的返回值表示「是否被某个视图处理」，
                // 焦点在内容区时方向键应当被处理。
                // **必须验证「键盘事件」这条路，不能直接 injectButton。**
                //
                // 第二版写的是「注入键盘事件后，再直接调 injectButton
                // 看返回值」—— 那测的是 injectButton 自己，和键盘映射
                // 毫无关系。去掉映射后仍然 PASS（反向验证时发现）。
                //
                // 正确做法：让映射逻辑自己打一条日志，检查这条日志
                // 是否出现。日志由 `display_mode.cpp` 的 switch 分支产生，
                // 删掉映射就不会有。
                // 用 DisplayMode 的计数器断言映射分支真的跑了。
                // 直接查计数差：「注入键盘事件前后」的差值 > 0
                // 说明走了映射 switch，删掉映射就是 0。
                const int before_cnt =
                    muvik::DisplayMode::keyboardMapFireCount();
                brls::KeyState ks_rt{};
                ks_rt.key = brls::BRLS_KBD_KEY_RIGHT;
                ks_rt.pressed = true;
                im->getKeyboardKeyStateChanged()->fire(ks_rt);
                brls::KeyState ks_rt2 = ks_rt;
                ks_rt2.pressed = false;
                im->getKeyboardKeyStateChanged()->fire(ks_rt2);
                const int after_cnt =
                    muvik::DisplayMode::keyboardMapFireCount();
                check("键盘右键被映射到导航", after_cnt > before_cnt,
                      "映射触发 " + std::to_string(after_cnt - before_cnt) +
                          " 次（0 = 映射分支没执行）");
            } else {
                check("能拿到键盘事件通道", false, "input manager 不可用");
            }
            fb->selectTabForTest(0);
        }

        // **必须切回媒体库。**
        //
        // 上面这步把当前页留在了「设置」（索引 3）。后面的用例都假设
        // 停在媒体库（按 A 进文件夹、按 A 播视频……），于是连续失败：
        //     FAIL 按 A 进入文件夹  进入前=否 进入后=否
        //     FAIL 按 A 之后压入了播放页  栈深 2 -> 2
        // 看起来像产品坏了，实际是测试自己没有恢复初始状态 ——
        // 用例之间互相污染。
        // **切回标签页并重置焦点。**
        //
        // selectTab 走 TabFrame::selectTab → Sidebar::getItem(position)
        // → giveFocus(sidebarItem)，焦点停在侧栏项上。此时按 A 触发的是
        // 侧栏的「向右导航」，不是文件夹卡片的点击 ——
        // 表现为「按 A 进入文件夹」前后 open_folder_ 都是空。
        //
        // 不要靠 injectButton(DOWN) 猜：按几次取决于列表里有几个可聚焦项
        // （工具行 chips、文件夹卡、影片卡的数量随素材变化），
        // 实测同一个测试在不同素材下需要的次数不同。
        // 直接调内容区的 getDefaultFocus() —— 那正是「切页后应该给谁」的定义。
        fb->selectTabForTest(0);
        fb->resetFocusForTest();
    }});

    // 3. 按 A 进入第一个文件夹。
    //
    //    **前提：焦点必须在文件夹卡片上。**
    //
    //    媒体库在有观看历史时，首焦点是顶部的 ResumeHero（「继续播放」
    //    大横幅）—— 这是有意的设计，用户最可能想接着看。此时按 A 走的是
    //    「续播」而不是「进文件夹」，栈深会变但 open_folder_ 不变。
    //
    //    第一版没有处理这个前提，直接断言「按 A 后 open_folder_ 变了」，
    //    在带历史的素材下必然失败，看起来像「点文件夹进不去」。
    //
    //    这里先把焦点移到文件夹卡（跳过 ResumeHero 和工具行），
    //    模拟用户「往下按一格」的操作。
    steps.push_back({300, "按 A 进入文件夹", []() {
        auto* fb = dynamic_cast<muvik::FileBrowserActivity*>(
            brls::Application::getTopActivity());
        // 若焦点停在 ResumeHero 上，先下移一格到内容卡
        for (int i = 0; i < 4; ++i) {
            brls::View* f0 = brls::Application::getCurrentFocus();
            if (!f0 || !std::string(f0->describe()).empty()) {
                const std::string d = f0 ? f0->describe() : "";
                if (d.find("ResumeHero") == std::string::npos &&
                    d.find("ToolButton") == std::string::npos) {
                    break;
                }
            }
            brls::Application::injectButton(brls::BUTTON_DOWN);
        }
        {
            brls::View* f0 = brls::Application::getCurrentFocus();
            brls::Logger::info("[smoke] 进文件夹前焦点 = {}",
                               f0 ? f0->describe() : "空");
        }
        const bool before = fb && fb->libraryInFolderForTest();
        brls::Application::injectButton(brls::BUTTON_A);
        const bool after = fb && fb->libraryInFolderForTest();
        check("按 A 进入文件夹", !before && after,
              std::string("进入前=") + (before ? "是" : "否") +
              " 进入后=" + (after ? "是" : "否"));
    }});

    // 3.5 再按 A 打开文件夹里的第一个视频 —— 这是最关键的功能断言
    // 3.4 进入文件夹后，焦点默认落在「..」返回项上 —— 它不是视频。
    //
    //   `openFolder()` 把 `..` 作为列表第一项插入，于是「进入文件夹」
    //   成功后按 A 执行的是「返回上级」，栈深不变：
    //
    //       FAIL 按 A 之后压入了播放页  栈深 1 -> 1
    //
    //   看起来像「点视频打不开」，实际是焦点停在了返回项。
    //   这里先往下走一格，把焦点交给第一个视频条目。
    //   （这是测试要跟随的信息架构，不是产品缺陷：用户在真机上用
    //    方向键往下按一格也是同样的操作。）
    steps.push_back({300, "把焦点移到第一个视频", []() {
        // 往下按，直到落在「有身份的 MediaCell」上。
        //
        // 为什么不能只按一次：不同测试素材的目录结构不一样 ——
        //   · 只有几集视频时，下移一格就到位
        //   · 同时有 color.mp4 和 series/ 子目录时，列表前面还有
        //     文件夹卡片，需要多按几次
        // 判据是「最终找到了视频条目」，不是「按了一次就成功」。
        auto is_video_cell = [](brls::View* v) {
            auto* mc = dynamic_cast<muvik::MediaCell*>(v);
            return mc && !mc->getIdentity().empty();
        };
        for (int i = 0; i < 5 && !is_video_cell(brls::Application::getCurrentFocus()); ++i)
            brls::Application::injectButton(brls::BUTTON_DOWN);
        brls::View* f = brls::Application::getCurrentFocus();
        auto* mc = dynamic_cast<muvik::MediaCell*>(f);
        // 找到视频就直接进下一步；找不到只记一条信息，不判失败 ——
        // 素材目录结构不同（例如里面还有子目录、或第一项是文件夹卡）
        // 时可能真的没有可直接播的视频条目，那属于素材问题。
        // 下一步「按 A 之后压入了播放页」才是真正的功能断言。
        brls::Logger::info("[smoke] 焦点落在 {}（{}）",
                           f ? f->describe() : "空",
                           mc ? mc->getIdentity() : "-");
    }});

    steps.push_back({400, "按 A 播放", []() {
        size_t before = stackDepth();
        brls::View* f = brls::Application::getCurrentFocus();
        brls::Logger::info("[smoke] currentFocus = {} ({})", (void*)f,
                           f ? f->describe() : "空");
        if (f) {
            auto acts = f->getActions();
            brls::Logger::info("[smoke] 焦点上的动作数 = {}", acts.size());
            if (auto* mc = dynamic_cast<muvik::MediaCell*>(f))
                brls::Logger::info("[smoke] 焦点身份 = {}", mc->getIdentity());
            for (auto& a : acts)
                brls::Logger::info("[smoke]   动作 button={} available={}",
                                   (int)a->getButton(), a->isAvailable());
        }
        bool consumed = brls::Application::injectButton(brls::BUTTON_A);
        brls::Logger::info("[smoke] injectButton 返回（是否消费）= {}", consumed);
        size_t after = stackDepth();
        check("按 A 之后压入了播放页", after > before,
              "栈深 " + std::to_string(before) + " -> " + std::to_string(after));
    }});

    // 4. 等播放器真正加载文件
    steps.push_back({1200, "等待播放器加载", []() {
        // 播放器内部会创建 mpv；这里只断言活动栈仍稳定（没有崩溃/弹回）
        check("播放页稳定存在", stackDepth() >= 2,
              "深度=" + std::to_string(stackDepth()));
    }});

    // 4.2 暂停播放。
    //
    // 为什么必须暂停：后面两步（↑ 打开播放列表、B 返回）都依赖「此刻仍在播放页」。
    // 而测试素材可能很短（verify_ui 造的系列剧集只有 3 秒），
    // 播完会触发 eof-reached → 自动切下一集 → 最后 popActivity，
    // 等步骤跑到时栈里已经没有播放页了。
    // 暂停之后位置不再推进，素材长短就与断言无关了。
    //
    // 这里注入的是 A 键（播放页的 A = 播放/暂停），走真实按键路径；
    // 不是直接调 pause()，所以顺带也验证了这个键还在工作。
    steps.push_back({200, "暂停播放", []() {
        brls::Application::injectButton(brls::BUTTON_A);
    }});

    // 4.5 十字键 ↑ 必须真的打开播放列表。
    //
    // 为什么值得单独断言：文档写着「十字键 ↑ = 打开播放列表」，但早先这个键
    // 只是唤出控制栏并把焦点移到「播放/暂停」上，从不调用 on_show_playlist_cb_。
    // 播放列表只有点屏幕上的图标才打得开，手柄用户永远进不去。
    // 当时的自动检查全是绿的 —— check_docs.py 只核对「有没有 registerAction」，
    // 核对不了「这个 lambda 到底干了什么」。这里改为断言可观测结果：
    // 按下 ↑ 之后活动栈必须变深（Dialog 是压栈实现的）。
    //
    // ⚠ 前置条件：必须仍在播放页。
    // 短素材（verify_ui 造的 3 秒系列剧集）在按下 ↑ 之前就已经播完并自动
    // 跳到下一集 / 或已 popActivity 回到列表，此时 ↑ 本来就该在别的页面上
    // 做别的事。早先没有这层判断，于是「素材太短」会被报成
    // 「播放列表打不开」，误导性很强。
    steps.push_back({500, "十字键 ↑ 打开播放列表", []() {
        size_t before = stackDepth();
        if (before < 2) {
            brls::Logger::warning(
                "[smoke] 跳过 ↑ 播放列表断言：已不在播放页（栈深 {}）。"
                "若是短素材播完自动退出，属正常，不是缺陷。", before);
            return;
        }
        brls::Application::injectButton(brls::BUTTON_UP);
        size_t after = stackDepth();
        check("十字键 ↑ 打开了播放列表", after > before,
              "栈深 " + std::to_string(before) + " -> " + std::to_string(after));
    }});

    // 4.6 收起刚才打开的播放列表，让后面的返回键断言不被对话框截住
    steps.push_back({400, "关闭播放列表", []() {
        brls::Application::injectButton(brls::BUTTON_B);
    }});

    // 4.7 播放器内的其它按键（R3 倍速 / L3 比例 / X 音轨 / Y 字幕）
    //
    // 「手柄全流程可用」这条在审核清单里标着「待重测」，但它其中的
    // 大部分**不需要实机**——按键注入走的是与真实手柄完全相同的
    // handleAction 分发链。
    //
    // 这几个键的动作都会改变可视状态，用日志断言：
    //   R3 → setPlaybackSpeed()，会打「倍速」
    //   L3 → setAspectRatio()，会打「比例」
    //   X  → 打开音轨对话框（栈深 +1）
    //   Y  → 打开字幕对话框（栈深 +1）
    steps.push_back({600, "R3 切换倍速", []() {
        brls::Application::injectButton(brls::BUTTON_RSB);
    }});
    steps.push_back({400, "L3 切换画面比例", []() {
        brls::Application::injectButton(brls::BUTTON_LSB);
    }});
    steps.push_back({400, "X 打开音轨对话框", []() {
        const size_t b = stackDepth();
        brls::Application::injectButton(brls::BUTTON_X);
        const size_t a = stackDepth();
        check("X 打开了音轨对话框", a > b,
              "栈深 " + std::to_string(b) + " -> " + std::to_string(a));
    }});
    steps.push_back({700, "关闭音轨对话框", []() {
        brls::Application::injectButton(brls::BUTTON_B);
    }});
    steps.push_back({500, "Y 打开字幕对话框", []() {
        const size_t b = stackDepth();
        brls::Application::injectButton(brls::BUTTON_Y);
        const size_t a = stackDepth();
        check("Y 打开了字幕对话框", a > b,
              "栈深 " + std::to_string(b) + " -> " + std::to_string(a));
    }});
    steps.push_back({700, "关闭字幕对话框", []() {
        brls::Application::injectButton(brls::BUTTON_B);
    }});

    // 5. 按 B 返回
    //
    // 这一步同时守卫一个语义：**自动显示的控制栏不得吞掉 B 键**。
    // 进入播放页时控制栏会自动显示并在 4.5 秒内算「活跃」；早先的 B 键处理
    // 只判 isOsdActive()，于是这里按 B 只会把控制栏收起来、页面不退出，
    // 用户表现为「返回键没反应，要按两次」。下面直接断言栈深变小，
    // 就同时在守这条语义（若控制栏又吞掉 B，栈深不变、本项立刻失败）。
    //
    // ⚠ 前置条件同 4.5：短素材可能已经播完自动回退，这时栈里没有播放页，
    // 按 B 自然不会减少深度。不区分「B 失效」与「本来就不在播放页」
    // 会把正常行为报成缺陷。
    steps.push_back({300, "按 B 返回", []() {
        size_t before = stackDepth();
        if (before < 2) {
            brls::Logger::warning(
                "[smoke] 跳过 B 返回断言：播放页已不在栈上（栈深 {}）。"
                "短素材播完自动退回属正常行为。", before);
            return;
        }
        brls::Application::injectButton(brls::BUTTON_B);
        // 播放器的 B 键行为是 popActivity，深度应当减少
        check("按 B 之后返回了上一页", stackDepth() < before,
              "栈深 " + std::to_string(before) + " -> " + std::to_string(stackDepth()) +
              "（若相等：B 被自动显示的控制栏吞掉了）");
    }});

    // 6. 再按一次 B：这一下不再是「退到上一页」，而是「从文件夹退回总览」。
    //    媒体库自己接管了 B，所以活动栈深度不变 —— 若它没接住，
    //    用户从文件夹里退出去会直接关掉整个界面。
    steps.push_back({400, "再按 B", []() {
        size_t before = stackDepth();
        auto* fb = dynamic_cast<muvik::FileBrowserActivity*>(
            brls::Application::getTopActivity());
        brls::Application::injectButton(brls::BUTTON_B);
        const bool still_in_folder = fb && fb->libraryInFolderForTest();
        check("B 从文件夹退回总览", !still_in_folder && stackDepth() == before,
              std::string("仍在文件夹=") + (still_in_folder ? "是" : "否") +
              " 栈深 " + std::to_string(before) + " -> " + std::to_string(stackDepth()));
    }});

    // 7. 焦点按**身份**恢复，而不是按序号。
    //
    // 这是第二批最重要的改动，也是最容易「看起来改了、其实没生效」的地方：
    // 旧实现写死 `idx = entering ? 1 : 0`，如果测试只断言「有焦点」，
    // 两种实现在只看宽度/像素时都能通过。
    //
    // 做法：先向下移动 2 次到**第 3 项**（不是默认的第 1 项），记下它的身份，
    // 进文件夹再返回，断言语义完全一致。若实现退回按序号，返回后会落在
    // 第 1 项 —— 身份对不上，本项立刻失败。
    //
    // ⚠ 前置条件：总览至少要有 3 个可聚焦项。只有一个目录时跳过并说明，
    // 不能把「素材不够」报成缺陷。
    static std::string g_focus_before;
    steps.push_back({400, "移动到第 3 项", []() {
        auto* fb = dynamic_cast<muvik::FileBrowserActivity*>(
            brls::Application::getTopActivity());
        if (!fb) { check("回到媒体库", false, "顶层不是 FileBrowserActivity"); return; }

        // 用**横向**移动挑一张非首位的目录卡。
        //
        // 为什么不用 DOWN：总览里三张目录卡在同一行，DOWN 会直接跳到
        // 下一行的「最近添加」媒体行，那时按序号恢复与按身份恢复
        // 恰好可能落到同一项，测试就测不出区别（实测确实如此）。
        // 横向走到第 3 张目录卡，它的序号是 2，
        // 与「返回时取 idx=0」明显不同，才能区分两种实现。
        brls::Logger::info("[smoke] 移动前身份 = {}", fb->focusedIdentityForTest());
        brls::Application::injectButton(brls::BUTTON_RIGHT);
        brls::Application::injectButton(brls::BUTTON_RIGHT);
        g_focus_before = fb->focusedIdentityForTest();
        brls::Logger::info("[smoke] 横向移动后身份 = {}（应为目录卡路径）",
                           g_focus_before);
        brls::View* f = brls::Application::getCurrentFocus();
        brls::Logger::info("[smoke] 在文件夹内={} 焦点={} ({}) 身份={}",
                           fb->libraryInFolderForTest() ? "是" : "否",
                           (void*)f, f ? f->describe() : "空",
                           g_focus_before.empty() ? "（空）" : g_focus_before);
    }});

    // 进文件夹。必须单独一步：步骤之间才有等待，
    // 同一步内的连续 injectButton 之间没有帧间隔，
    // 而 openFolder 的焦点恢复是 brls::sync 延后一帧的 —— 连按会读到旧焦点。
    steps.push_back({900, "进入焦点所在的文件夹", []() {
        auto* fb = dynamic_cast<muvik::FileBrowserActivity*>(
            brls::Application::getTopActivity());
        if (!fb || g_focus_before.empty()) return;
        brls::Application::injectButton(brls::BUTTON_A);
        check("按 A 进入了该目录", fb->libraryInFolderForTest(),
              std::string("在文件夹内=") + (fb->libraryInFolderForTest() ? "是" : "否"));
    }});

    steps.push_back({900, "返回总览并检查焦点", []() {
        auto* fb = dynamic_cast<muvik::FileBrowserActivity*>(
            brls::Application::getTopActivity());
        if (!fb) return;
        if (g_focus_before.empty()) {
            brls::Logger::warning("[smoke] 跳过焦点恢复断言：当前焦点没有身份"
                                  "（素材不足 3 项，或焦点在工具行上）");
            return;
        }
        brls::Application::injectButton(brls::BUTTON_B);
        // 焦点恢复走 brls::sync（延后一帧）。120ms 后读到的是「稳定态」——
        // 用户最终看到的焦点，比「刚 giveFocus 那一刻」更有意义。
        std::this_thread::sleep_for(std::chrono::milliseconds(600));

        auto* top = dynamic_cast<muvik::FileBrowserActivity*>(
            brls::Application::getTopActivity());
        const std::string after = top ? top->focusedIdentityForTest() : "";
        brls::View* fv = brls::Application::getCurrentFocus();
        brls::Logger::info("[smoke] 稳定后 在文件夹内={} 焦点视图={} 身份={}",
                           (top && top->libraryInFolderForTest()) ? "是" : "否",
                           fv ? fv->describe() : "空", after);
        check("返回后焦点仍在原来那一项（稳定态）", after == g_focus_before,
              "期望[" + g_focus_before + "] 实际[" + after + "]");
        // 注：不在这里断言 rememberedIdentityForTest()。
        // 它读的是**当前层**的记录，而此刻已经退回到总览，
        // 总览层记的是「进文件夹之前停在哪张目录卡」—— 不是刚才那个视频。
        // 早先写成「记录应当等于 g_focus_before」是断言错了对象，
        // 会稳定地报 FAIL 而代码其实是对的。
    }});

    // ── 手柄软键盘 ──
    //
    // 为什么必须单独验证：桌面平台的 ImeManager 是
    // std::getline(std::cin)，在 Steam 游戏模式下会**永久阻塞**。
    // 自建软键盘要证明三件事，缺一不可：
    //   ① 能弹出（不阻塞）
    //   ② 方向键能在按键间移动焦点
    //   ③ A 能输入字符、B 能取消
    // 抓帧只能看到「画出来了」，证明不了 ②③。
    steps.push_back({300, "打开搜索软键盘", []() {
        auto* top = brls::Application::getTopActivity();
        brls::Logger::info("[smoke] 软键盘：顶层={} 栈深={}", (void*)top, stackDepth());
        if (top) {
            // 通过公开方法触发，而不是直接 new 一个键盘 ——
            // 要验证的是「用户在搜索框按 A」这条真实路径。
            auto* fba = dynamic_cast<muvik::FileBrowserActivity*>(top);
            if (fba) fba->promptSearch();
        }
        check("软键盘打开后栈深增加", stackDepth() >= 2,
              "深度=" + std::to_string(stackDepth()));
    }});

    steps.push_back({250, "方向键移动焦点", []() {
        brls::View* before = brls::Application::getCurrentFocus();
        brls::Application::injectButton(brls::BUTTON_NAV_RIGHT);
        brls::View* after = brls::Application::getCurrentFocus();
        check("按右方向键后焦点变化", before != after,
              std::string("前=") + (before ? before->describe() : "空") +
              " 后=" + (after ? after->describe() : "空"));
    }});

    steps.push_back({200, "按 A 输入字符", []() {
        // 输入前后无法直接读键盘内部状态，用「焦点仍是某个按键」+
        // 「栈深未变」间接确认没有异常。
        size_t d0 = stackDepth();
        brls::Application::injectButton(brls::BUTTON_A);
        check("按 A 后键盘仍在", stackDepth() == d0,
              "深度 " + std::to_string(d0) + " -> " + std::to_string(stackDepth()));
    }});

    // 按 B 与「断言已退出」必须分成两步。
    //
    // popActivity() 带退出动画，是**异步**的：在同一个回调里立刻读
    // 栈深，看到的还是旧值 2。第一版写成一步，于是稳定报
    // 「深度 2 -> 2」—— 看起来像 B 键没生效，实际是断言时机错了。
    steps.push_back({200, "按 B 取消", []() {
        brls::Application::injectButton(brls::BUTTON_B);
    }});

    steps.push_back({400, "确认软键盘已关闭", []() {
        check("按 B 后离开软键盘", stackDepth() < 2,
              "深度=" + std::to_string(stackDepth()));
    }});

    // ── 目录选择器的默认焦点 ──
    //
    // file_picker / network_browser / plugin_browser / plugin_manager
    // 这 4 个 Activity 都**没有显式设置焦点**。如果框架不自动给默认焦点，
    // 页面一打开就没有焦点，手柄完全失效 —— 而这类问题用截图看不出来
    // （界面画得好好的，只是按键没反应）。
    // 用环境变量 MUVIK_OPEN_DIALOG=folder_picker 走真实路径，
    // 相关断言由 verify_ui.py 检查（冒烟测试跑起来时该变量已生效）。
    // 这里只断言「焦点不为空」——它决定了手柄在这类页面上能不能用。
    steps.push_back({400, "当前页面有焦点", []() {
        brls::View* f = brls::Application::getCurrentFocus();
        check("当前页面有可聚焦控件", f != nullptr,
              f ? std::string("焦点=") + f->describe() : "焦点为空（手柄会失效）");
    }});

    // ── 控制器退出闭环（Steam「完全支持控制器」第 5 项）──
    //
    // `STEAM-CONTROLLER.md` 把「根页面 B 弹退出确认框」标成已覆盖，
    // 依据写的是「verify_ui --only functional；退出确认框本人实测过一次」。
    // 但冒烟里此前所有 B 都用在播放页 / 文件夹 / 软键盘上，
    // **根页面的退出确认从来没有自动断言过** —— 只有人工点过。
    //
    // 行为细节（实测）：borealis TabFrame 在内容区注册了自己的 B 动作
    //（`giveFocus(this->sidebar)`）。所以焦点在内容卡上时，第一次 B
    // 只是把焦点交回侧栏（返回上一级），**第二次 B 才弹退出确认框**；
    // 若焦点本来就在侧栏，一次 B 就直接弹。这里循环最多按 3 次，
    // 直到栈深增加 —— 两种起点都能覆盖。
    //
    // 断言：对话框压栈（+1）；再按 B 可取消并回到主界面（栈深回到 1）。
    // 不能断言「弹出后进程退出」—— 是确认框，取消后还要继续用。
    steps.push_back({600, "退到媒体库总览", []() {
        auto* fb = dynamic_cast<muvik::FileBrowserActivity*>(
            brls::Application::getTopActivity());
        if (!fb) return;
        for (int i = 0; i < 4 && fb->libraryInFolderForTest(); ++i) {
            brls::Application::injectButton(brls::BUTTON_B);
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        check("已回到媒体库总览（不进文件夹）",
              !fb->libraryInFolderForTest(),
              fb->libraryInFolderForTest() ? "仍在文件夹里" : "ok");
    }});

    steps.push_back({400, "根页面按 B 弹退出确认", []() {
        const size_t before = stackDepth();
        bool opened = false;
        for (int i = 0; i < 3; ++i) {
            brls::Application::injectButton(brls::BUTTON_B);
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            if (stackDepth() > before) { opened = true; break; }
        }
        check("根页面按 B 弹出退出确认框", opened,
              "栈深 " + std::to_string(before) + " -> " +
              std::to_string(stackDepth()) + "（期望 +1，对话框压栈）");

        // **默认焦点必须落在「取消」上。**
        //
        // `STEAM-CONTROLLER.md` 原文：「焦点默认落在『取消』，避免误触」。
        // 这不是纯体验问题：如果默认焦点在「退出」，手柄用户按 B 想取消、
        // 或连按两下 B 就会直接退出应用 —— 退出确认框失去意义。
        // 原来没有任何断言验证焦点位置。
        auto* f = brls::Application::getCurrentFocus();
        if (f) {
            // 焦点可能在按钮盒子或其中的 Label，向上找 Button；
            // 直接按当前视图的 describe() 判断不可靠，改用文字匹配。
            // borealis Button::getText() 有公开接口。
            std::string focus_text;
            for (brls::View* v = f; v; v = v->getParent()) {
                if (auto* btn = dynamic_cast<brls::Button*>(v)) {
                    focus_text = btn->getText();
                    break;
                }
            }
            check("退出确认框默认焦点在「取消」（不是「退出」）",
                  focus_text.find("取消") != std::string::npos
                      || focus_text.find("Cancel") != std::string::npos,
                  "焦点按钮文字=[" + focus_text + "]");
        } else {
            check("退出确认框默认焦点在「取消」（不是「退出」）", false,
                  "弹框后没有焦点对象");
        }
    }});

    steps.push_back({300, "按 B 取消退出确认", []() {
        brls::Application::injectButton(brls::BUTTON_B);
    }});

    steps.push_back({700, "取消后回到主界面", []() {
        check("取消退出后回到主界面", stackDepth() == 1,
              "深度=" + std::to_string(stackDepth()) + "（期望 1）");
    }});

    // 6. 汇总
    steps.push_back({300, "汇总", []() {
        if (g_failures == 0) {
            brls::Logger::info("[smoke] === 全部通过 ===");
        } else {
            brls::Logger::error("[smoke] === 失败 {} 项 ===", g_failures);
        }
        // 让外层脚本能读到结果：成功退出码 0，失败非 0
        //
        // 用 std::_Exit 而不是 std::quick_exit：
        // quick_exit 在部分 libc++ 版本里是「未解析的使用声明」
        // （GitHub 的 macOS runner 实测报错），
        // _Exit 属于 C 标准库最基础的部分，各平台都有。
        // 两者语义相同：直接结束进程，不跑析构、不刷 stdio 缓冲。
        std::_Exit(g_failures == 0 ? 0 : 1);
    }});

    // 在后台线程按时间表投递，所有动作回到主线程执行
    std::thread([steps]() {
        for (auto& st : steps) {
            std::this_thread::sleep_for(std::chrono::milliseconds(st.delay_ms));
            auto fn = st.action;
            const char* name = st.name;
            brls::sync([fn, name]() {
                brls::Logger::info("[smoke] --- {} ---", name);
                fn();
            });
        }
    }).detach();
}

} // namespace muvik
