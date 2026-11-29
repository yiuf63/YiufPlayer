#include "model/scraper_binding.hpp"

#include <string>

namespace muvik {

namespace {
constexpr const char* kOff = "off";
constexpr const char* kSrcPrefix = "src:";
} // namespace

std::string encodeBinding(const ScraperBinding& b) {
    switch (b.mode) {
        case ScraperBinding::Mode::Off:
            return kOff;
        case ScraperBinding::Mode::UseSource:
            // 没有 id 的 UseSource 是无效状态（UI 不该产生），
            // 编码成空串即 Inherit —— 写一个 "src:" 空值进去，
            // 下次读出来是 UseSource+空 id，反而更难排查。
            if (b.source_id.empty()) return {};
            return std::string(kSrcPrefix) + b.source_id;
        case ScraperBinding::Mode::Inherit:
        default:
            return {};
    }
}

ScraperBinding decodeBinding(const std::string& raw) {
    ScraperBinding b;
    if (raw.empty()) {
        b.mode = ScraperBinding::Mode::Inherit;
        return b;
    }
    if (raw == kOff) {
        b.mode = ScraperBinding::Mode::Off;
        return b;
    }
    const std::string prefix = kSrcPrefix;
    if (raw.size() > prefix.size() &&
        raw.compare(0, prefix.size(), prefix) == 0) {
        b.mode = ScraperBinding::Mode::UseSource;
        b.source_id = raw.substr(prefix.size());
        return b;
    }
    // 无法识别：退回 Inherit，而不是 Off。
    // 一个手抖写坏的字符不应该把整个目录的刮削关掉（那更难发现）。
    b.mode = ScraperBinding::Mode::Inherit;
    return b;
}

bool shouldScrape(const ScraperBinding& b, bool global_enabled) {
    if (b.mode == ScraperBinding::Mode::Off) return false;
    if (b.mode == ScraperBinding::Mode::UseSource) return !b.source_id.empty();
    return global_enabled;
}

bool resolveScraperSource(const ScraperBinding& b,
                          const std::string& default_source_id,
                          std::string& out) {
    out.clear();
    switch (b.mode) {
        case ScraperBinding::Mode::Off:
            return false;
        case ScraperBinding::Mode::UseSource:
            if (b.source_id.empty()) return false;
            out = b.source_id;
            return true;
        case ScraperBinding::Mode::Inherit:
        default:
            // 目录没指定时用全局默认；默认也没有就不刮。
            if (default_source_id.empty()) return false;
            out = default_source_id;
            return true;
    }
}

} // namespace muvik
