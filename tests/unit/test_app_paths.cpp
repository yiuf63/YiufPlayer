// 单元测试：界面路径显示（AppPaths::shortenForDisplay）
//
// 这个函数是给 UI 卡片显示路径用的。真实缺陷催生的：
// 插件管理页原来直接打绝对路径，在沙箱/临时环境下会显示
// /var/folders/7b/.../shots_xxxx/config/yiufplayer/plugins，
// 卡片宽度固定，被硬截断成半截乱码。

#include <filesystem>
#include <string>

#include "utils/app_paths.hpp"
#include "test_framework.hpp"

using namespace muvik;
namespace fs = std::filesystem;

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

    // ── Steam AppID 解析：唯一来源 ──────────────────────────
    //
    // 第 232 轮：`PluginManager::getSteamAppId()` 会读环境变量，
    // 而 `muvik_theme.cpp` 的创意工坊主题扫描走的是
    // `workshopSearchPaths()` 的硬编码默认参数 —— AppID 被覆盖时
    // 工坊主题路径扫错。现在统一到 `AppPaths::steamAppId()`。
    {
        unsetenv("STEAM_APP_ID");
        unsetenv("MUVIK_STEAM_APP_ID");
        CHECK_EQ(AppPaths::steamAppId(), std::string("123456"),
                 "默认 AppID 是占位符 123456（待 owner 替换）");

        setenv("STEAM_APP_ID", "654321", 1);
        CHECK_EQ(AppPaths::steamAppId(), std::string("654321"),
                 "STEAM_APP_ID 覆盖生效");
        unsetenv("STEAM_APP_ID");

        setenv("MUVIK_STEAM_APP_ID", "987654", 1);
        CHECK_EQ(AppPaths::steamAppId(), std::string("987654"),
                 "MUVIK_STEAM_APP_ID 覆盖生效");
        unsetenv("MUVIK_STEAM_APP_ID");

        // **关键**：不传 app_id 的 workshopSearchPaths() 必须跟着环境变量走
        //（旧实现用默认参数硬编码旧 AppID → 扫错目录）。
        const std::string fake_home = "/tmp/test_muvik_appid_home";
        fs::create_directories(fake_home + "/.local/share/Steam/steamapps/"
                               "workshop/content/777777");
        setenv("HOME", fake_home.c_str(), 1);
        setenv("STEAM_APP_ID", "777777", 1);
        auto ws = AppPaths::workshopSearchPaths();
        bool found = false;
        for (const auto& p : ws) {
            if (p.find("workshop/content/777777") != std::string::npos) {
                found = true;
            }
        }
        CHECK_TRUE(found, "workshopSearchPaths() 跟随 STEAM_APP_ID 环境变量");
        unsetenv("STEAM_APP_ID");
        fs::remove_all(fake_home);
    }

    return TEST_SUMMARY();
}
