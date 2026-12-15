// 单元测试：首页「继续观看」主视觉的文案生成（utils/resume_labels）。
//
// 两条规则是 ResumeHero 头文件里写死的设计约束：
//   1. **必须用真实季集号** —— 缺集时（S01E05 + S01E08）用下标会写成
//      「第 2 集」，用户以为文件放错了。
//   2. 时长文案要能区分 MM:SS 与 H:MM:SS；<=0 返回 "00:00"。
// 此前它们只是 resume_hero.cpp 里的局部函数，**没有任何测试**（第 230 轮）。

#include "utils/resume_labels.hpp"
#include "utils/i18n.hpp"
#include "test_framework.hpp"

using namespace muvik;

int main() {
    TEST_SUITE();
    setenv("XDG_CONFIG_HOME", "/tmp/muvik_test_resume_hero", 1);
    std::system("rm -rf /tmp/muvik_test_resume_hero");
    i18n::setLanguage("zh-Hans");

    TEST_BEGIN("季集文案：真实季集号");
    {
        const std::string got = resumeEpisodeLabel(2, 3);
        CHECK_CONTAINS(got, "2", "含季号 2");
        CHECK_CONTAINS(got, "3", "含集号 3");
        CHECK_CONTAINS(got, "第", "是「第 N 季 第 M 集」格式");
    }

    TEST_BEGIN("季集文案：只有集号没有季号");
    {
        const std::string got = resumeEpisodeLabel(0, 5);
        CHECK_CONTAINS(got, "5", "含集号 5");
        CHECK_TRUE(got.find("季") == std::string::npos,
                   "没有季号时不该出现「季」");
    }

    TEST_BEGIN("季集文案：不是剧集时为空");
    CHECK_EQ(resumeEpisodeLabel(0, 0), std::string(""), "无季无集返回空串");

    TEST_BEGIN("季集文案：缺集时按真实集号，不按目录下标");
    {
        // 注释里说的坑：目录里只有 S01E05 与 S01E08，
        // 若按「在该目录里的下标」标注，E08 会变成「第 2 集」。
        const std::string e05 = resumeEpisodeLabel(1, 5);
        const std::string e08 = resumeEpisodeLabel(1, 8);
        CHECK_CONTAINS(e05, "5", "E05 显示 5");
        CHECK_CONTAINS(e08, "8", "E08 显示 8");
        CHECK_TRUE(e08.find("2") == std::string::npos,
                   "E08 的文案里不该出现下标 2");
    }

    TEST_BEGIN("时长为 0 或负数 → 00:00");
    CHECK_EQ(resumeTimeLabel(0), std::string("00:00"), "0 秒");
    CHECK_EQ(resumeTimeLabel(-5), std::string("00:00"), "负数");

    TEST_BEGIN("时长文案：MM:SS");
    CHECK_EQ(resumeTimeLabel(59), std::string("00:59"), "59 秒");
    CHECK_EQ(resumeTimeLabel(60), std::string("01:00"), "60 秒");
    CHECK_EQ(resumeTimeLabel(480), std::string("08:00"), "480 秒");

    TEST_BEGIN("时长文案：H:MM:SS");
    CHECK_EQ(resumeTimeLabel(3600), std::string("1:00:00"), "1 小时");
    CHECK_EQ(resumeTimeLabel(3661), std::string("1:01:01"), "3661 秒");

    std::system("rm -rf /tmp/muvik_test_resume_hero");
    TEST_SUMMARY();
}
