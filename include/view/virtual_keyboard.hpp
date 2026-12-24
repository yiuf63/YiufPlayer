#pragma once

// 手柄可操作的屏幕软键盘对话框。
//
// 为什么需要（Steam Deck Verified 的硬性条件）：
//   Valve 的「完全支持控制器」要求：任何需要文本输入的场景都必须能
//   **纯手柄完成**，「不得卡在桌面输入法」。
//
//   而 borealis 桌面平台的 DesktopImeManager 实现是：
//
//       static std::string terminalInput(...) {
//           std::getline(std::cin, line);      // ← 从终端读
//       }
//
//   在 Steam 游戏模式下没有终端可读，std::getline 会**永久阻塞**：
//   用户在搜索框按 A，界面直接冻住，只能强制退出。这不是观感问题，
//   是 Deck Verified 会卡住的一项。
//
// 设计取舍：
//   · 不做九宫格 T9 —— 用户要输 URL、密码、搜索词，字符集要全
//   · 十字键在键位间移动，A 输入，X 退格，Y 切换大小写/符号页，
//     B 取消，LB/RB 左右移光标
//   · 布局用「全键盘」而不是手机 T9：掌机屏幕 1280×720 放得下，
//     且减少跨页次数（输 URL 时高频用到 / : . - 等符号）
//
// 不做 IME 候选词：中文输入需要词库与组词引擎，属于另一个量级的工程。
// 本键盘覆盖 ASCII，中文搜索请用英文片名或已刮削的标题。

#include <functional>
#include <string>
#include <vector>

namespace muvik::view {

// 输入场景：搜索 / URL / 通用。搜索符号行给常用文件名字符，
// URL 保留 http(s):// 与域名快捷键并替换已有协议前缀。
enum class InputKind {
    Generic = 0,
    MediaSearch = 1,
    Url = 2,
};

// 兼容 borealis 的 openForText 调用约定，便于批量替换。
//
// 为什么提供这个：DesktopImeManager::openForText 是 std::getline(std::cin)，
// 在 Steam 游戏模式下永久阻塞。项目里曾有 14 处调用它 —— 只改搜索框
// 是不够的，其余 13 处同样会冻住界面。包成同名函数后，调用点只需
// 把 `brls::Application::getImeManager()->openForText` 换成
// `muvik::view::openForText`，参数完全不变。
void openForText(std::function<void(std::string)> f, const std::string& headerText = "",
                 const std::string& subText = "", int maxStringLength = 64,
                 const std::string& initialText = "",
                 InputKind kind = InputKind::Generic);

class VirtualKeyboard {
public:
    // 实时搜索反馈：数量行（强调色）+ 首项名称（主文字色）。
    struct Status {
        std::string count;      // 例如 "找到 1 项" / "无匹配结果"
        std::string title;      // 例如 "罗小黑战记2"
        int result_count = 0;   // >0 时完成键显示「查看结果（N）」
        bool has_input = false;
        bool no_results = false; // true 时状态行用警示色「未找到匹配媒体」
    };

    // 弹出手柄文本输入。完成时回调 (text, confirmed)；confirmed=false 表示取消。
    static void show(const std::string& header, const std::string& initial,
                     std::function<void(std::string, bool)> onDone,
                     int maxLength = 128,
                     const std::string& hint = std::string(),
                     std::function<Status(const std::string&)> statusProvider = {},
                     InputKind kind = InputKind::Generic);
};

} // namespace muvik::view
