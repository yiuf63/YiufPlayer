#include "model/scraper_binding.hpp"

#include <string>
#include <vector>

#include <fstream>

#include "utils/app_paths.hpp"
#include "utils/atomic_file.hpp"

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

namespace {

// 配置文件只有一行 key=value，不值得为它引 JSON。
std::string confPath() { return AppPaths::configFile("scraper.conf"); }

} // namespace

std::string ScraperDefaults::getDefaultSource() {
    std::ifstream in(confPath());
    if (!in.is_open()) return {};
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        if (line.substr(0, eq) == "default_source") return line.substr(eq + 1);
    }
    return {};
}

void ScraperDefaults::setDefaultSource(const std::string& id) {
    AppPaths::ensureDir(AppPaths::configDir());

    // 先读后写：scraper.conf 将来可能还有别的键，
    // 整文件覆写会把它们抹掉。
    std::vector<std::string> keep;
    {
        std::ifstream in(confPath());
        std::string line;
        while (std::getline(in, line)) {
            if (line.empty() || line[0] == '#') continue;
            if (line.rfind("default_source=", 0) == 0) continue;
            keep.push_back(line);
        }
    }
    if (!id.empty()) keep.push_back("default_source=" + id);

    std::string content = "# Yiuf Player 刮削设置\n";
    for (const auto& l : keep) {
        content += l;
        content += '\n';
    }
    atomicWriteFile(confPath(), content);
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
