#pragma once

#include <string>
#include <string>
#include <cstdint>

namespace muvik {

// 从媒体文件名推断用于刮削的搜索词与年份。
//
// 典型输入：
//   "The.Matrix.1999.1080p.BluRay.x264-GROUP.mkv"
// 输出：
//   query = "The Matrix"
//   year  = 1999
//
// 该逻辑独立成模块以便单元测试（原先内嵌在 UI 代码中，无法测试）。
class MediaNameParser {
public:
    // 解析文件名。out_query 为清洗后的搜索词，out_year 为 0 表示未找到年份。
    static void parse(const std::string& filename,
                      std::string& out_query,
                      int64_t& out_year);

    // 便捷版本：只取搜索词
    static std::string queryFromFilename(const std::string& filename);

    // 从文件名识别集号（1 起）。识别不到返回 0。
    // 支持 S01E02 / 1x02 / EP02 / E02 / 第 2 集 / [02] / 前缀纯序号。
    static int episodeNumber(const std::string& filename);

    // 剧集条目里可区分的「文件短名」：去掉剧名公共词、技术标签、年份后
    // 剩下的差异部分（例如 Evangelion.S01E01 → S01E01）。
    // 无法提取时返回去掉扩展名的原始文件名。
    static std::string episodeShortName(const std::string& filename,
                                        const std::string& seriesTitle);
};

} // namespace muvik
