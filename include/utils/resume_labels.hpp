#pragma once

// 首页「继续观看」主视觉的文案生成（纯函数，可单测）。
//
// ## 为什么抽出来
//
// `ResumeHero` 头文件包含 borealis，单元测试编不过（需要 BRLS_RESOURCES）；
// 而下面两条规则正是这个功能里最容易错、也最该被钉住的部分：
//
//   1. **必须用真实季集号**。早年用「该文件在目录里的下标」，缺集时
//      （S01E05 + S01E08）E08 会写成「第 2 集」，用户以为文件放错了。
//   2. 时长文案要区分 MM:SS 与 H:MM:SS；<=0 返回 "00:00"。
//
// 此前它们只是 `resume_hero.cpp` 的匿名命名空间里的局部函数，
// 没有任何测试（第 230 轮）。
//
// 说明：季集文案走 i18n（英文界面应显示对应英文），所以带 i18n 依赖；
// 时长是纯 ASCII 数字格式，不依赖语言。

#include <cstdint>
#include <string>

namespace muvik {

// 「第 2 季 第 3 集」/「第 3 集」/ 空串（episode<=0）。
std::string resumeEpisodeLabel(int season, int episode);

// 「MM:SS」或「H:MM:SS」；<=0 返回 "00:00"。
std::string resumeTimeLabel(int64_t sec);

} // namespace muvik
