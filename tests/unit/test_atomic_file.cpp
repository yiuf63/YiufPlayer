// 单元测试：统一原子写入工具（utils/atomic_file）
#include "utils/atomic_file.hpp"
#include "test_framework.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <vector>

using namespace muvik;
namespace fs = std::filesystem;

int main() {
    TEST_SUITE();
    const std::string root = "/tmp/muvik_test_atomic";
    fs::remove_all(root);
    fs::create_directories(root);

    TEST_BEGIN("原子写入 / 基本往返");
    {
        const std::string f = root + "/sub/settings.conf";
        CHECK_TRUE(atomicWriteFile(f, "alpha=1\nbeta=2\n"), "写入成功");
        std::string out;
        CHECK_TRUE(readWholeFile(f, out), "读回成功");
        CHECK_EQ(out, std::string("alpha=1\nbeta=2\n"), "内容一致");
        CHECK_TRUE(fs::exists(f), "目标文件存在");
        // 临时文件必须被 rename 消费掉，不能残留在目录里
        int leftovers = 0;
        for (const auto& e : fs::directory_iterator(fs::path(f).parent_path())) {
            if (e.path().filename().string().find(".tmp") != std::string::npos) ++leftovers;
        }
        CHECK_EQ(leftovers, 0, "目录内没有临时文件残留");
    }

    TEST_BEGIN("原子写入 / 覆盖与空内容");
    {
        const std::string f = root + "/sub/settings.conf";
        CHECK_TRUE(atomicWriteFile(f, "gamma=3\n"), "覆盖写入成功");
        std::string out;
        CHECK_TRUE(readWholeFile(f, out), "覆盖后读回成功");
        CHECK_EQ(out, std::string("gamma=3\n"), "旧内容被替换");
        CHECK_TRUE(atomicWriteFile(f, ""), "写入空内容成功");
        CHECK_TRUE(readWholeFile(f, out), "空文件可读");
        CHECK_EQ(out, std::string(""), "内容为空");
    }

    TEST_BEGIN("原子写入 / 仅属主权限");
    {
        const std::string f = root + "/secret.json";
        CHECK_TRUE(atomicWriteFile(f, "{\"password\":\"x\"}", true), "写入成功");
        struct stat st{};
        CHECK_TRUE(::stat(f.c_str(), &st) == 0, "stat 成功");
        CHECK_TRUE((st.st_mode & (S_IRWXG | S_IRWXO)) == 0,
                   "组与其他用户无权限（0600）");
        CHECK_TRUE((st.st_mode & S_IRUSR) != 0, "属主可读");
    }

    TEST_BEGIN("原子写入 / 读不存在文件");
    {
        std::string out = "unchanged";
        CHECK_FALSE(readWholeFile(root + "/missing.conf", out),
                    "不存在的文件返回 false");
        CHECK_EQ(out, std::string("unchanged"), "失败时不修改输出参数");
    }

    fs::remove_all(root);
    TEST_END();
    return TEST_SUMMARY();
}
