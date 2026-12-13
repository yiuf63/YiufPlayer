// 单元测试：ui_settings.dat 统一读写
//
// 这个类存在的唯一理由是「多个设置类各自读写会互相覆盖」。
// 所以测试的核心是：**先写 A、再写 B，A 还在**。
//
// 用临时目录避免动到真实配置（XDG_CONFIG_HOME 指向 tmp）。

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "utils/ui_settings.hpp"
#include "test_framework.hpp"

using muvik::UISettings;

namespace fs = std::filesystem;

int main() {
    // 必须在任何 AppPaths 调用之前设好，否则会写到真实配置目录
    const std::string tmp = fs::temp_directory_path().string() +
                            "/yiuf_ui_settings_test";
    fs::remove_all(tmp);
    fs::create_directories(tmp);
    ::setenv("XDG_CONFIG_HOME", tmp.c_str(), 1);

    TEST_SUITE();

    auto& s = UISettings::instance();

    // 默认值
    CHECK_TRUE(s.get("nonexistent", "fallback") == "fallback", "不存在的键返回默认值");
    CHECK_EQ(s.getInt("no_int", 42), 42, "不存在的 int 返回默认值");

    // 基本读写
    s.set("alpha", "one");
    CHECK_TRUE(s.get("alpha") == "one", "写入后可读");

    // **核心场景：写第二个键不能抹掉第一个**
    s.set("beta", "two");
    CHECK_TRUE(s.get("alpha") == "one", "写 beta 后 alpha 仍在");
    CHECK_TRUE(s.get("beta") == "two", "beta 也写入了");

    // 模拟「新进程重新加载」：直接读文件内容确认两个键都在
    {
        std::ifstream in(UISettings::filePath());
        CHECK_TRUE(in.is_open(), "设置文件已创建");
        std::string all, line;
        while (std::getline(in, line)) all += line + "\n";
        CHECK_TRUE(all.find("alpha=one") != std::string::npos, "文件里有 alpha");
        CHECK_TRUE(all.find("beta=two") != std::string::npos, "文件里有 beta");
        // 只断言「有注释头」，不绑定具体产品名 ——
        // 第一版写死 `# Muvik`，项目改名后测试就红了，
        // 而实际功能（保留注释头）完全正常。
        CHECK_TRUE(all.find("# ") != std::string::npos, "保留了注释头");
    }

    // 类型封装
    s.setInt("n", 7);
    CHECK_EQ(s.getInt("n", 0), 7, "int 往返");
    s.setFloat("f", 1.25f);
    CHECK_TRUE(std::abs(s.getFloat("f", 0.0f) - 1.25f) < 0.001f, "float 往返");
    s.setBool("b", true);
    CHECK_TRUE(s.getBool("b", false), "bool true 往返");
    s.setBool("b", false);
    CHECK_FALSE(s.getBool("b", true), "bool false 往返");

    // 覆盖同一个键
    s.set("alpha", "updated");
    CHECK_TRUE(s.get("alpha") == "updated", "覆盖后可读新值");
    CHECK_TRUE(s.get("beta") == "two", "覆盖 alpha 不影响 beta");

    fs::remove_all(tmp);
    return TEST_SUMMARY();
}
