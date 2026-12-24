#include "utils/crash_log.hpp"

#include "utils/app_paths.hpp"

// borealis 只在有它时包含。
//
// 为什么需要这个守卫：本模块的核心价值（日志落盘 + 崩溃信号处理）
// **不依赖 borealis**，但单元测试不链接 borealis（太重、需要窗口环境）。
// 加守卫之后测试能直接验证落盘与滚动逻辑，同时生产构建仍然把
// borealis 的日志接进来。
#ifdef MUVIK_WITH_BOREALIS
#include <borealis.hpp>
#endif

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>

#include <unistd.h>

namespace muvik {

namespace {
// SIGTERM/SIGINT 的退出请求。volatile sig_atomic_t 是信号处理器里
// 唯一可移植的写入类型。
volatile sig_atomic_t g_quit_requested = 0;

void quitHandler(int) { g_quit_requested = 1; }
} // namespace

[[nodiscard]] bool quitRequested() { return g_quit_requested != 0; }
namespace {

// 日志文件句柄。信号处理里也要用，所以不能是 C++ 对象。
std::FILE* g_log_file = nullptr;
std::string g_log_path;

// 单个日志文件上限。掌机 /home 空间有限，不能让日志无限增长。
constexpr long MAX_LOG_BYTES = 2 * 1024 * 1024;   // 2 MB

// 异步信号安全的整数转字符串。
//
// 信号处理里不能调用 printf/fprintf（不是 async-signal-safe），
// 但 write() 是。这里手工把数字转成十进制字符串，再用 write 输出。
void writeStr(int fd, const char* s) {
    size_t n = std::strlen(s);
    while (n > 0) {
        const ssize_t w = ::write(fd, s, n);
        if (w <= 0) return;
        s += w;
        n -= static_cast<size_t>(w);
    }
}

void writeNum(int fd, long v) {
    char buf[24];
    int i = sizeof(buf) - 1;
    buf[i] = '\0';
    if (v == 0) {
        buf[--i] = '0';
    } else {
        const bool neg = v < 0;
        unsigned long u = neg ? static_cast<unsigned long>(-v) : static_cast<unsigned long>(v);
        while (u > 0) {
            buf[--i] = static_cast<char>('0' + (u % 10));
            u /= 10;
        }
        if (neg) buf[--i] = '-';
    }
    writeStr(fd, &buf[i]);
}

// 崩溃信号处理。
//
// 只做「记录 + 退出」，不做任何恢复尝试 —— 进程状态已不可信，
// 继续运行可能写坏用户数据（播放历史、配置）。
extern "C" void crashHandler(int sig) {
    const int fd = g_log_file ? ::fileno(g_log_file) : STDERR_FILENO;

    writeStr(fd, "\n========== 崩溃 ==========\n信号: ");
    switch (sig) {
        case SIGSEGV: writeStr(fd, "SIGSEGV (11) 段错误，通常是空指针或越界访问"); break;
#ifdef SIGBUS
        case SIGBUS:  writeStr(fd, "SIGBUS (10) 总线错误，通常是内存映射文件被截断"); break;
#endif
        case SIGFPE:  writeStr(fd, "SIGFPE (8) 算术异常，通常是整数除零"); break;
        case SIGILL:  writeStr(fd, "SIGILL (4) 非法指令"); break;
        case SIGABRT: writeStr(fd, "SIGABRT (6) 主动中止，通常是 std::terminate 或断言失败"); break;
        default:      writeStr(fd, "未知信号 "); writeNum(fd, sig); break;
    }
    writeStr(fd, "\n日志文件: ");
    if (!g_log_path.empty()) writeStr(fd, g_log_path.c_str());
    writeStr(fd, "\n请把整个日志文件提供给开发者。\n");
    writeStr(fd, "==========================\n");

    if (g_log_file) ::fflush(g_log_file);

    // 恢复默认处理并重新触发，让系统生成 core dump（若有配置），
    // 同时保证退出码符合「被信号杀死」的语义。
    ::signal(sig, SIG_DFL);
    ::raise(sig);
}

std::string uniqueLogPath() {
    const std::string dir = AppPaths::configDir();
    if (!AppPaths::ensureDir(dir)) return {};
    return dir + "/yiufplayer.log";
}

// 若已有日志超过上限，删掉重来。
//
// 只保留一个文件而不是滚动归档：用户报问题只会发目录里那一个文件，
// 多个历史文件反而让人困惑「该发哪个」。
void rotateIfNeeded(const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return;
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    std::fclose(f);
    if (sz > MAX_LOG_BYTES) std::remove(path.c_str());
}

} // namespace

std::string setupCrashLogging() {
    g_log_path = uniqueLogPath();
    if (g_log_path.empty()) return {};

    rotateIfNeeded(g_log_path);

    g_log_file = std::fopen(g_log_path.c_str(), "w");
    if (!g_log_file) {
        g_log_path.clear();
        return {};
    }
    // **日志也收紧为仅属主可读写（0600）。**
    //
    // 日志里有 WebPortal 的访问令牌（`访问令牌: <token>`）——
    // 该令牌能读写 `/api/plugins`（返回网盘 token）与注入按键。
    // 虽然每次启动都会换一个新 token，但同机其他用户在进程存活期间
    // 读到日志就能拿到它。和 network_sources.json 一样按 0600 处理。
    AppPaths::restrictToOwner(g_log_path);

    // 无缓冲：崩溃时缓冲区里的内容会丢，恰恰是最关键的那几行。
    std::setvbuf(g_log_file, nullptr, _IONBF, 0);

#ifdef MUVIK_WITH_BOREALIS
    // 日志写文件，**同时**继续输出到 stdout。
    //
    // 为什么必须双写：本项目有 28 项验证脚本检查项依赖读 stdout 里的
    // 日志（字体加载、输入类型、解码器初始化……）。一旦只把
    // setLogOutput 指向文件，那些检查全部静默失效 —— 实测一次全量
    // verify_ui 因此红了 28 项，而程序本身完全正常。
    //
    // setLogOutput 只能指定单一输出，所以这里用日志事件订阅做一份
    // 转发。代价是每条日志多一次 fprintf，量级可忽略。
    brls::Logger::setLogOutput(g_log_file);
    brls::Logger::getLogEvent()->subscribe([](brls::Logger::TimePoint,
                                              brls::LogLevel,
                                              const std::string& msg) {
        std::fprintf(stdout, "%s\n", msg.c_str());
        std::fflush(stdout);
    });
#endif

    // 写会话头。时间戳对「用户说是几点崩的」很有用。
    const std::time_t now = std::time(nullptr);
    char buf[64] = {};
    std::tm tm_buf{};
#if defined(_WIN32)
    localtime_s(&tm_buf, &now);
#else
    localtime_r(&now, &tm_buf);
#endif
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm_buf);
    std::fprintf(g_log_file, "===== Yiuf Player 启动 %s =====\n", buf);
    std::fflush(g_log_file);

    // SIGSEGV / SIGBUS / SIGFPE / SIGILL / SIGABRT 都接管。
#ifdef SIGBUS
    const int sigs[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT};
#else
    const int sigs[] = {SIGSEGV, SIGFPE, SIGILL, SIGABRT};
#endif
#if defined(_WIN32)
    // Windows CRT 没有 sigaction；使用 signal() 注册同一组崩溃信号。
    for (int s : sigs) ::signal(s, crashHandler);
#else
    for (int s : sigs) {
        struct sigaction sa {};
        sa.sa_handler = crashHandler;
        sigemptyset(&sa.sa_mask);
        // SA_RESETHAND 让信号处理只生效一次，避免处理函数内再次崩溃导致递归。
        sa.sa_flags = SA_RESETHAND;
        sigaction(s, &sa, nullptr);
    }
#endif

    // **SIGTERM / SIGINT 也要接管，但只置标志让主循环优雅退出。**
    //
    // 原来注释写「那是正常的退出信号」所以不接管 —— 净效果是：
    // 进程被直接杀掉，`Application::exit()` 完全不执行，
    // 视图/线程/mpv 上下文都不清理。实测（Steam Deck）：
    //
    //     Exiting...                       ← 已经开始清理了
    //     free(): chunks in smallbin corrupted
    //     Aborted (core dumped)
    //
    // 10 次连续运行里 10 次都报堆损坏。Steam 退出游戏发的正是 SIGTERM，
    // 所以这不只是测试环境问题 —— 用户每次退出都可能看到崩溃报告。
    //
    // 处理器里只写一个 sig_atomic_t，真正的退出在主循环里判断
    //（信号处理器里不能做 malloc / 加锁 / 抛异常）。
    const int quit_sigs[] = {SIGTERM, SIGINT};
#if defined(_WIN32)
    for (int s : quit_sigs) ::signal(s, quitHandler);
#else
    for (int s : quit_sigs) {
        struct sigaction sa {};
        sa.sa_handler = quitHandler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_RESTART;   // 别打断阻塞调用，交给主循环轮询
        sigaction(s, &sa, nullptr);
    }
#endif

    return g_log_path;
}

void closeCrashLogging() {
    if (g_log_file) {
        std::fprintf(g_log_file, "===== 正常退出 =====\n");
        std::fflush(g_log_file);

        // **先把 Logger 的输出目标改回 stdout，再关文件。**
        //
        // setupCrashLogging() 里调过 brls::Logger::setLogOutput(g_log_file)，
        // Logger 内部一直保存着这个 FILE*。如果直接 fclose 而不改回去，
        // 之后任何一次 Logger::info 都会往已关闭的 FILE* 写 —— 段错误。
        //
        // 而 main() 返回之后还有静态对象要析构，它们会打日志。实测栈：
        //
        //   #4 fwrite
        //   #5 brls::Logger::log<>
        //   #6 brls::closeSessionBus(DBusConnection*)   ← Logger::info("DBus closed")
        //   #7 unique_ptr<DBusConnection, ...>::~unique_ptr()   ← 文件级 static
        //   #9 exit()
        //
        // 也就是**每次退出都崩**（正常关窗、SIGTERM、抓帧退出全都一样）。
        // 之前看到的 `free(): chunks in smallbin corrupted` 与
        // `corrupted double-linked list` 都是同一处代码在不同堆状态下的表现。
#ifdef MUVIK_WITH_BOREALIS
        brls::Logger::setLogOutput(stdout);
#endif

        std::fclose(g_log_file);
        g_log_file = nullptr;
    }
    // 恢复默认信号处理，避免退出阶段误触发我们的处理函数
#ifdef SIGBUS
    const int sigs[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT,
                        SIGTERM, SIGINT};
#else
    const int sigs[] = {SIGSEGV, SIGFPE, SIGILL, SIGABRT,
                        SIGTERM, SIGINT};
#endif
    for (int s : sigs) ::signal(s, SIG_DFL);
}

} // namespace muvik
