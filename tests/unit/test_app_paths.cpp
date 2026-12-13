// 单元测试：界面路径显示（AppPaths::shortenForDisplay）
//
// 这个函数是给 UI 卡片显示路径用的。真实缺陷催生的：
// 插件管理页原来直接打绝对路径，在沙箱/临时环境下会显示
// /var/folders/7b/.../shots_xxxx/config/yiufplayer/plugins，
// 卡片宽度固定，被硬截断成半截乱码。

#include <string>

#include "utils/app_paths.hpp"
#include "test_framework.hpp"

using namespace muvik;

int main() {
    TEST_SUITE();

    const std::string home = AppPaths::homeDir();
    CHECK_TRUE(!home.empty(), "能取到主目录");

    // ① 主目录下的路径缩成 ~
    {
        const std::string p = home + "/.config/yiufplayer/plugins";
        const std::string got = AppPaths::shortenForDisplay(p);
        const std::string why = "主目录内路径应以 ~ 开头，实际=" + got;
        CHECK_TRUE(got.rfind("~", 0) == 0, why.c_str());
        const std::string why2 = "应保留末尾目录名，实际=" + got;
        CHECK_TRUE(got.find("plugins") != std::string::npos, why2.c_str());
    }

    // ② 主目录外的长路径只留末尾两段
    {
        const std::string p =
            "/var/folders/7b/xxxx/T/shots_abc/config/yiufplayer/plugins";
        const std::string got = AppPaths::shortenForDisplay(p);
        const std::string why = "长路径应被缩短（实际 " +
                                std::to_string(got.size()) + " 字符）";
        CHECK_TRUE(got.size() < 40, why.c_str());
        const std::string why2 = "应保留末尾两段，实际=" + got;
        CHECK_TRUE(got.find("yiufplayer/plugins") != std::string::npos,
                   why2.c_str());
    }

    // ③ **前缀相似但不是子目录的不能误缩。**
    //    /home/deck2 不应被当成 /home/deck 的子路径。
    {
        const std::string p = home + "2/some/dir/plugins";
        const std::string got = AppPaths::shortenForDisplay(p);
        const std::string why = "相似前缀不应误缩，实际=" + got;
        CHECK_TRUE(got.rfind("~2", 0) != 0, why.c_str());
    }

    // ④ 短路径原样返回
    {
        const std::string got = AppPaths::shortenForDisplay("/tmp/x");
        const std::string why = "短路径应原样返回，实际=" + got;
        CHECK_TRUE(got == "/tmp/x", why.c_str());
    }

    return TEST_SUMMARY();
}
