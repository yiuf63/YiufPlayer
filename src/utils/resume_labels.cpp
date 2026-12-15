#include "utils/resume_labels.hpp"

#include <cinttypes>
#include <cstdio>
#include <string>

#include "utils/i18n.hpp"

namespace muvik {

std::string resumeEpisodeLabel(int season, int episode) {
    // 真实季集号优先。缺集时（S01E05 + S01E08）用下标会写成「第 2 集」，
    // 用户会以为文件放错了 —— 见交接文档 01-findings.md。
    if (episode <= 0) return {};
    if (season > 0) {
        return i18n::tr("resume.season_prefix", i18n::tr("resume.ep_prefix", "第 ")) +
               std::to_string(season) +
               i18n::tr("resume.season_mid", " 季 第 ") +
               std::to_string(episode) +
               i18n::tr("resume.ep_suffix", " 集");
    }
    return i18n::tr("resume.season_prefix", i18n::tr("resume.ep_prefix", "第 ")) +
           std::to_string(episode) +
           i18n::tr("resume.ep_suffix", " 集");
}

std::string resumeTimeLabel(int64_t sec) {
    if (sec <= 0) return "00:00";
    const int64_t h = sec / 3600;
    const int64_t m = (sec % 3600) / 60;
    const int64_t s = sec % 60;
    char buf[32];
    if (h > 0) {
        std::snprintf(buf, sizeof(buf), "%" PRId64 ":%02" PRId64 ":%02" PRId64,
                      h, m, s);
    } else {
        std::snprintf(buf, sizeof(buf), "%02" PRId64 ":%02" PRId64, m, s);
    }
    return buf;
}

} // namespace muvik
