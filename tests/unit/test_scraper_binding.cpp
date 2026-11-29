// 单元测试：目录级刮削源绑定
//
// 这块的风险集中在两处，都必须测到：
//   1. **旧文件兼容**：libraries.dat 原来是 4 列，升级后写成 5 列。
//      旧文件读进来必须与升级前行为一致（Inherit），不能因为缺列就
//      把某个目录的刮削静默关掉。
//   2. **无法识别的值**：用户手改配置文件、或将来格式演进时，
//      坏值不能变成「这个目录不刮了」——那是最难发现的故障。

#include "model/scraper_binding.hpp"
#include "test_framework.hpp"

#include <cstdlib>
#include <filesystem>
#include <string>

using namespace muvik;

int main() {
    TEST_SUITE();

    TEST_BEGIN("编码解码 / 三种状态往返一致");
    {
        ScraperBinding a;   // 默认 Inherit
        CHECK_EQ(encodeBinding(a), std::string(""), "Inherit 编码为空串");
        CHECK_TRUE(decodeBinding("").mode == ScraperBinding::Mode::Inherit,
                   "空串解码为 Inherit");

        ScraperBinding off;
        off.mode = ScraperBinding::Mode::Off;
        CHECK_EQ(encodeBinding(off), std::string("off"), "Off 编码为 off");
        CHECK_TRUE(decodeBinding("off").mode == ScraperBinding::Mode::Off,
                   "off 解码为 Off");

        ScraperBinding use;
        use.mode = ScraperBinding::Mode::UseSource;
        use.source_id = "tmdb_scraper";
        const std::string enc = encodeBinding(use);
        CHECK_EQ(enc, std::string("src:tmdb_scraper"), "UseSource 带 src: 前缀");
        const auto dec = decodeBinding(enc);
        CHECK_TRUE(dec.mode == ScraperBinding::Mode::UseSource, "解码回 UseSource");
        CHECK_EQ(dec.source_id, std::string("tmdb_scraper"), "id 一致");
    }

    TEST_BEGIN("编码 / 无效的 UseSource（空 id）退成 Inherit");
    {
        ScraperBinding bad;
        bad.mode = ScraperBinding::Mode::UseSource;
        bad.source_id = "";
        // 不写成 "src:"（空 id），否则下次读出来是 UseSource+空 id，
        // 更难排查；直接当作 Inherit。
        CHECK_EQ(encodeBinding(bad), std::string(""), "空 id 编码为空串");
    }

    TEST_BEGIN("解码 / 无法识别的值退回 Inherit（不能变成 Off）");
    {
        // 这一条是本模块最重要的断言：
        // 把坏值当成 Off 会让「刮削莫名其妙不工作」，且用户完全看不出
        // 是配置文件哪个字符的问题。退回 Inherit 至少行为是「照常」。
        const char* bads[] = {"garbage", "OFF", "off ", "src", "src:", "1", "true"};
        for (const char* b : bads) {
            const auto r = decodeBinding(b);
            const bool ok = (r.mode == ScraperBinding::Mode::Inherit);
            CHECK_TRUE(ok, ok ? "坏值退回 Inherit" : "坏值被误判为 Off 或 UseSource");
        }
    }

    TEST_BEGIN("解码 / src: 后带任意 id 都能解析");
    {
        const auto r = decodeBinding("src:a/b/c.dylib");
        CHECK_TRUE(r.mode == ScraperBinding::Mode::UseSource, "路径式 id 可解析");
        CHECK_EQ(r.source_id, std::string("a/b/c.dylib"), "id 原样保留");
    }

    TEST_BEGIN("合成 / shouldScrape 三种状态与全局开关");
    {
        ScraperBinding inherit;
        CHECK_TRUE(shouldScrape(inherit, true), "Inherit + 全局开 → 刮");
        CHECK_TRUE(!shouldScrape(inherit, false), "Inherit + 全局关 → 不刮");

        ScraperBinding off;
        off.mode = ScraperBinding::Mode::Off;
        CHECK_TRUE(!shouldScrape(off, true), "Off + 全局开 → 仍不刮（目录优先）");

        ScraperBinding use;
        use.mode = ScraperBinding::Mode::UseSource;
        use.source_id = "x";
        CHECK_TRUE(shouldScrape(use, false), "UseSource + 全局关 → 仍刮（目录指定优先）");
    }

    TEST_BEGIN("合成 / resolveScraperSource 选哪个插件");
    {
        ScraperBinding inherit;
        std::string out;
        CHECK_TRUE(resolveScraperSource(inherit, "default_plug", out), "Inherit 用默认");
        CHECK_EQ(out, std::string("default_plug"), "返回默认源");
        CHECK_TRUE(!resolveScraperSource(inherit, "", out), "没有默认源则不刮");

        ScraperBinding use;
        use.mode = ScraperBinding::Mode::UseSource;
        use.source_id = "chosen";
        CHECK_TRUE(resolveScraperSource(use, "default_plug", out), "UseSource 可用");
        CHECK_EQ(out, std::string("chosen"), "用目录指定的源，不看默认");

        ScraperBinding off;
        off.mode = ScraperBinding::Mode::Off;
        CHECK_TRUE(!resolveScraperSource(off, "default_plug", out), "Off 不返回源");
    }

    TEST_BEGIN("向后兼容 / 旧文件没有第 5 列时等于 Inherit");
    {
        // 旧 libraries.dat 只有 4 列。读入时 scraper_binding_raw 为空，
        // decode 出来必须是 Inherit —— 行为与升级前完全一致。
        const std::string old_file_value = "";   // 缺列 => 空串
        const auto b = decodeBinding(old_file_value);
        CHECK_TRUE(b.mode == ScraperBinding::Mode::Inherit, "旧文件语义为 Inherit");
        CHECK_TRUE(shouldScrape(b, true), "旧文件目录照常刮削（不静默关闭）");
    }

    TEST_BEGIN("全局默认源 / 持久化往返");
    {
        setenv("XDG_CONFIG_HOME", "/tmp/muvik_test_scraper_conf", 1);
        std::filesystem::remove_all("/tmp/muvik_test_scraper_conf");

        CHECK_EQ(ScraperDefaults::getDefaultSource(), std::string(""),
                 "未设置时为空");

        ScraperDefaults::setDefaultSource("/plugins/tmdb.dylib");
        CHECK_EQ(ScraperDefaults::getDefaultSource(),
                 std::string("/plugins/tmdb.dylib"), "读回同一个值");

        // 清除：写空应当把键删掉，而不是留一个 "default_source="
        ScraperDefaults::setDefaultSource("");
        CHECK_EQ(ScraperDefaults::getDefaultSource(), std::string(""),
                 "空值等于清除");
    }

    TEST_BEGIN("全局默认源 / 与目录绑定的合成");
    {
        setenv("XDG_CONFIG_HOME", "/tmp/muvik_test_scraper_conf", 1);
        ScraperDefaults::setDefaultSource("/plugins/default.dylib");

        // Inherit 的目录应当用全局默认
        ScraperBinding inherit;
        std::string out;
        CHECK_TRUE(resolveScraperSource(inherit, ScraperDefaults::getDefaultSource(), out),
                   "Inherit 能解析出源");
        CHECK_EQ(out, std::string("/plugins/default.dylib"), "用的是全局默认");

        // 目录指定的应当覆盖默认
        ScraperBinding use;
        use.mode = ScraperBinding::Mode::UseSource;
        use.source_id = "/plugins/other.dylib";
        CHECK_TRUE(resolveScraperSource(use, ScraperDefaults::getDefaultSource(), out),
                   "UseSource 能解析");
        CHECK_EQ(out, std::string("/plugins/other.dylib"), "目录指定优先于默认");

        // 目录关闭时，即使有默认也不刮
        ScraperBinding off;
        off.mode = ScraperBinding::Mode::Off;
        CHECK_TRUE(!resolveScraperSource(off, ScraperDefaults::getDefaultSource(), out),
                   "Off 优先于默认");
    }

    std::filesystem::remove_all("/tmp/muvik_test_scraper_conf");
    TEST_SUMMARY();
}
