// 单元测试：文件名 -> 刮削搜索词 的解析逻辑
// 覆盖真实模块 utils/media_name_parser，不再复刻实现。

#include "utils/media_name_parser.hpp"
#include "utils/video_probe.hpp"
#include "test_framework.hpp"

using namespace muvik;

namespace {

struct Case {
    const char* filename;
    const char* expect_query;
    int64_t expect_year;
};

void runCase(const Case& c) {
    std::string q;
    int64_t y = 0;
    MediaNameParser::parse(c.filename, q, y);

    ++testing::g_checks;
    if (q == c.expect_query && y == c.expect_year) {
        std::printf("    \033[32mPASS\033[0m %-46s -> q='%s' y=%lld\n",
                    c.filename, q.c_str(), (long long)y);
    } else {
        std::printf("    \033[31mFAIL\033[0m %-46s -> q='%s' y=%lld\n",
                    c.filename, q.c_str(), (long long)y);
        std::printf("         期望 q='%s' y=%lld\n",
                    c.expect_query, (long long)c.expect_year);
        ++testing::g_failures;
    }
}

} // namespace

int main() {
    TEST_SUITE();
    TEST_BEGIN("文件名解析 / 常见影视命名");

    const Case cases[] = {
        // 标准电影命名
        {"The.Matrix.1999.1080p.BluRay.x264.mkv", "The Matrix", 1999},
        {"Inception.2010.720p.BRRip.mkv",          "Inception", 2010},
        {"Interstellar (2014) remux.mkv",          "Interstellar", 2014},
        {"My_Movie_2020_WEB-DL.mkv",               "My Movie", 2020},

        // 已经清洗过的名字
        {"Simple Movie.mkv",            "Simple Movie", 0},
        {"No.Extension.In.Name.2015.mp4", "No Extension In Name", 2015},

        // 中文片名
        {"纪录片.2019.4K.mkv", "纪录片", 2019},
        {"流浪地球.2019.1080p.mkv", "流浪地球", 2019},

        // 无年份
        {"[Group] Some Anime - 01 [1080p].mkv", "Group Some Anime 01", 0},

        // 边界：无扩展名
        {"SomeShowWithoutExtension.2018", "SomeShowWithoutExtension", 2018},
    };
    for (const auto& c : cases) runCase(c);

    TEST_BEGIN("文件名解析 / 边界与异常输入");

    {
        std::string q;
        int64_t y = 0;
        MediaNameParser::parse("", q, y);
        CHECK_TRUE(q.empty(), "空文件名返回空查询");
        CHECK_EQ(y, (int64_t)0, "空文件名年份为 0");
    }
    {
        // 长度不足 4 位数字不应被当作年份
        std::string q;
        int64_t y = 0;
        MediaNameParser::parse("Movie.123.mkv", q, y);
        CHECK_EQ(y, (int64_t)0, "3 位数字不被识别为年份");
    }
    {
        // 超出合理年份范围
        std::string q;
        int64_t y = 0;
        MediaNameParser::parse("Weird.1800.mkv", q, y);
        CHECK_EQ(y, (int64_t)0, "1800 年超出范围被忽略");
    }
    {
        // 长数字串中的 4 位不应被误取（如 12345 里取 2345）
        std::string q;
        int64_t y = 0;
        MediaNameParser::parse("Code.1234567.mkv", q, y);
        CHECK_EQ(y, (int64_t)0, "长数字串内不误取年份");
    }
    {
        // 便捷接口一致性
        CHECK_EQ(MediaNameParser::queryFromFilename("A.B.2001.mkv"),
                 std::string("A B"), "queryFromFilename 与 parse 一致");
    }

    TEST_BEGIN("集号识别与剧集短名");
    CHECK_EQ(MediaNameParser::episodeNumber("Evangelion.S01E01.mp4"), 1, "S01E01 -> 1");
    CHECK_EQ(MediaNameParser::episodeNumber("Evangelion.S01E03.mp4"), 3, "S01E03 -> 3");
    CHECK_EQ(MediaNameParser::episodeNumber("Show 第 2 集.mp4"), 2, "第 2 集 -> 2");
    CHECK_EQ(MediaNameParser::episodeNumber("movie.2024.1080p.mp4"), 0, "电影无集号");
    CHECK_EQ(MediaNameParser::episodeShortName("Evangelion.S01E01.mp4", "Evangelion 1.11"),
             std::string("S01E01"), "去掉剧名/技术词后得到 S01E01");
    CHECK_EQ(MediaNameParser::episodeShortName("Show.S02E05.1080p.WEB-DL.mkv", "Show"),
             std::string("S02E05"), "技术标签不进入短名");
    CHECK_EQ(MediaNameParser::episodeShortName("Show.2024.mp4", "Show"),
             std::string("Show.2024"), "无差异可提取时退回原始文件名 stem");

    TEST_BEGIN("分辨率档位统一（含宽银幕不降档）");
    CHECK_EQ(resolutionLabelFor(1920, 804), std::string("1080p"),
             "1920x804 宽银幕仍归 1080p，不按短边降成 720p");
    CHECK_EQ(resolutionLabelFor(1280, 720), std::string("720p"), "1280x720 -> 720p");
    CHECK_EQ(resolutionLabelFor(3840, 2160), std::string("2160p"), "3840x2160 -> 2160p");
    CHECK_EQ(resolutionLabelFor(720, 1280), std::string("720p"), "竖屏按长边归 720p");
    CHECK_EQ(resolutionLabelFor(0, 0), std::string(""), "未知尺寸返回空（不默认 720p）");
    {
        VideoProbe p;
        p.width = 1920;
        p.height = 804;
        CHECK_EQ(p.resolutionLabel(), std::string("1080p"), "VideoProbe 与统一口径一致");
    }

    TEST_END();
    return TEST_SUMMARY();
}
