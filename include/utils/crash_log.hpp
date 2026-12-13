#pragma once

// 日志落盘与崩溃诊断。
//
// 为什么需要（Steam 上架语境）：
//   掌机上用户崩溃后**没有任何途径把日志交给你**。Steam 的「报告问题」
//   不带应用的 stdout，Deck 的游戏模式也没有终端可看。
//   没有落盘日志 = 用户报「闪退了」，你什么也查不到。
//
//   这也是 Steamworks 审核会问的点：Valve 关心的是「出问题时开发者能不能
//   定位」，而不是「你保证不会崩」。
//
// 做三件事：
//   1. 把 borealis 的日志重定向到文件（同时保留终端输出，方便开发）
//   2. 注册崩溃信号处理，把信号信息写进日志再退出
//   3. 单文件滚动：超过上限时只保留最近一次会话
//
// 不做的事（刻意）：
//   · 不做堆栈符号化 —— 掌机上通常没装 gdb/addr2line，且 Release 构建
//     已 strip。写清楚信号名与地址，配合构建时保留的二进制仍可事后符号化。
//   · 不上报远端 —— 未经用户同意收集数据不适合这个项目。

#include <string>

namespace muvik {

// 在 main() 里尽量早调用。
// 返回日志文件路径；失败返回空串（此时程序照常运行，只是没有落盘）。
std::string setupCrashLogging();

// 关闭日志文件。main() 返回前调用。
void closeCrashLogging();

// 是否收到了 SIGTERM / SIGINT 的退出请求。
//
// 信号处理器只置一个 sig_atomic_t，主循环轮询这里再走正常退出流程。
// 不接管这两个信号的后果是：进程被直接杀掉，Application::exit()
// 的清理全部跳过 —— 实测会在退出时报 `free(): chunks in smallbin
// corrupted` 并 core dump（Deck 上 10/10 复现）。
[[nodiscard]] bool quitRequested();

} // namespace muvik
