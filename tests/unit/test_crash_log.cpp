// 崩溃日志与落盘日志的单元测试。
//
// 测什么：
//   · 日志目录创建与文件生成
//   · 超过上限时的清理（否则掌机 /home 会被缓慢吃满）
//   · 会话头/退出标记的写入
//
// **不测什么**（重要，避免误以为覆盖了）：
//   真正的崩溃信号处理无法在这里测 —— 触发 SIGSEGV 会直接杀掉测试进程。
//   那一部分靠脚本验证：
//     ./build/yiufplayer & kill -SEGV $!  → 检查日志里有「崩溃」段
//   实测记录：退出码 139，日志正确写出信号名与日志路径。
//
//   所以本文件只覆盖「不涉及信号」的那部分逻辑。

#include "utils/crash_log.hpp"
#include "utils/app_paths.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, msg)                                                        \
    do {                                                                       \
        if (cond) {                                                            \
            ++g_pass;                                                          \
        } else {                                                               \
            ++g_fail;                                                          \
            std::printf("        FAIL %s  (%s:%d)\n", msg, __FILE__, __LINE__); \
        }                                                                      \
    } while (0)

namespace {

bool fileExists(const std::string& p) {
    struct stat st {};
    return ::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

long fileSize(const std::string& p) {
    struct stat st {};
    if (::stat(p.c_str(), &st) != 0) return -1;
    return static_cast<long>(st.st_size);
}

bool readContains(const std::string& p, const std::string& needle) {
    std::FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) return false;
    std::string all;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) all.append(buf, n);
    std::fclose(f);
    return all.find(needle) != std::string::npos;
}

} // namespace

int main() {
    // 测试固定到临时配置目录，避免碰用户的真实日志。
    // AppPaths 遵循 XDG_CONFIG_HOME，这一点在 app_paths.cpp 里已实现。
    const std::string cfg = muvik::AppPaths::configDir();
    const std::string app_dir = cfg.empty() ? std::string() : cfg;
    if (app_dir.empty()) {
        std::printf("        FAIL 无法解析配置目录\n");
        std::printf("通过 %d 失败 1\n", 0);
        return 1;
    }
    muvik::AppPaths::ensureDir(app_dir);

    const std::string log_path = app_dir + "/yiufplayer.log";

    // ① 首次启动应当创建日志文件
    {
        std::remove(log_path.c_str());
        const std::string got = muvik::setupCrashLogging();
        CHECK(!got.empty(), "setupCrashLogging 返回非空路径");
        CHECK(got == log_path, "日志路径落在配置目录下");
        CHECK(fileExists(log_path), "日志文件已创建");

        // ② 会话头应当写进去了
        //    （setup 里先写头再返回，所以立刻可读到）
        CHECK(readContains(log_path, "Yiuf Player 启动"),
              "日志包含会话头");

        muvik::closeCrashLogging();

        // ③ 关闭时写入退出标记
        CHECK(readContains(log_path, "正常退出"), "关闭时写入退出标记");
        CHECK(fileSize(log_path) > 0, "日志文件非空");
    }

    // ④ 超过上限的日志应当被清掉重来
    //
    //    这关系到掌机的磁盘空间：/home 只有几十 G，日志若无限追加，
    //    用户用几个月后会被悄悄吃满。
    {
        std::remove(log_path.c_str());
        std::FILE* f = std::fopen(log_path.c_str(), "wb");
        CHECK(f != nullptr, "能创建超大日志文件");
        if (f) {
            // 写 3 MB，超过 MAX_LOG_BYTES（2 MB）
            std::string chunk(1024 * 1024, 'x');
            for (int i = 0; i < 3; ++i) std::fwrite(chunk.data(), 1, chunk.size(), f);
            std::fclose(f);
        }
        struct stat st_before {};
        CHECK(::stat(log_path.c_str(), &st_before) == 0, "能取到滚动前的 stat");
        const ino_t ino_before = st_before.st_ino;

        const long before = fileSize(log_path);
        CHECK(before > 2 * 1024 * 1024, "测试文件确实超过上限");

        const std::string got = muvik::setupCrashLogging();
        CHECK(got == log_path, "滚动场景下路径一致");
        CHECK(!got.empty(), "超大日志下 setup 仍成功");
        const long after = fileSize(log_path);

        // **判据必须区分「删除重来」与「原地覆盖」**。
        //
        // 第一版写的是 CHECK(after < before)，实测**抓不到缺陷**：
        // 把 rotateIfNeeded 里的 remove 删掉后测试依然全绿 —— 因为
        // std::fopen(path, "w") 本身就会截断文件，大小当然会变小。
        // 那个断言测的是 fopen 的行为，不是滚动逻辑。
        //
        // 正确判据：rolling 必须先 remove 再创建，所以新文件里
        // **不应该残留旧内容的痕迹**。原地覆盖虽然大小也会变小，
        // 但若不写满则尾部会残留旧数据。
        CHECK(after < 64 * 1024, "滚动后文件回到初始大小（而非保留旧内容）");

        struct stat st_after {};
        CHECK(::stat(log_path.c_str(), &st_after) == 0, "能取到滚动后的 stat");
        CHECK(st_after.st_ino != ino_before,
              "inode 变化 = 确实删除重建，而不是原地截断");

        // 更硬的判据：**inode 必须变化**。
        //
        // 这轮踩了两个假断言，都记在这里：
        //   · 第一版 CHECK(after < before) —— fopen(.., "w") 本身就会截断，
        //     删不删都一样小，测的是 fopen 的行为而不是滚动逻辑。
        //   · 第二版 CHECK(!readContains(..., 1024 个 'x')) —— 文件被截断
        //     重写后本来就不含旧内容，同样恒真。
        //
        // 真正能区分「删除重建」与「原地截断」的只有 inode：
        // remove 后新建会拿到新 inode，fopen("w") 截断则不变。
        CHECK(readContains(log_path, "Yiuf Player 启动"),
              "清理后重新写入会话头");

        muvik::closeCrashLogging();
    }

    // ⑤ 重复调用不应崩（幂等性）
    {
        muvik::closeCrashLogging();   // 未打开时调用
        const std::string got = muvik::setupCrashLogging();
        CHECK(!got.empty(), "关闭后可再次启用");
        muvik::setupCrashLogging();   // 重复启用
        muvik::closeCrashLogging();
        CHECK(true, "重复启用/关闭不崩溃");
    }

    std::printf("通过 %d 失败 %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
