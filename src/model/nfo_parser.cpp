#include "model/nfo_parser.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace muvik {

namespace fs = std::filesystem;

namespace {

// ── 极简 XML 取值 ──
//
// 为什么不用 tinyxml2：
//   它只存在于 external/borealis/library/include/borealis/extern/ 下，
//   那是 borealis 的内部路径。依赖它意味着本项目的解析层与 borealis 的
//   目录结构绑死 —— 上游一动就断。而 NFO 只需要「取某个标签的文本」，
//   手写 40 行足够，还不用处理命名空间、属性、schema。
//
// 局限（已知且可接受）：
//   · 不处理 CDATA（NFO 里少见）
//   · 不处理自闭合标签的嵌套
//   · 大小写敏感（Kodi 的标签都是小写）

std::string trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

// 解码最常见的 4 个 XML 实体。NFO 里片名含 & 的情况很常见
//（如 "Fast & Furious"），不解码会把 &amp; 原样显示出来。
std::string decodeEntities(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') { out += s[i]; continue; }
        if (s.compare(i, 5, "&amp;") == 0)  { out += '&'; i += 4; }
        else if (s.compare(i, 4, "&lt;") == 0)  { out += '<'; i += 3; }
        else if (s.compare(i, 4, "&gt;") == 0)  { out += '>'; i += 3; }
        else if (s.compare(i, 6, "&quot;") == 0) { out += '"'; i += 5; }
        else if (s.compare(i, 6, "&apos;") == 0) { out += '\''; i += 5; }
        else out += s[i];
    }
    return out;
}

// 取第一个 <tag ...>...</tag> 的文本内容。
// 找不到返回 false。自闭合写法（<tag/>）返回空串视为找到。
bool extractTag(const std::string& xml, const std::string& tag, std::string& out) {
    const std::string open = "<" + tag;
    size_t p = xml.find(open);
    while (p != std::string::npos) {
        // 必须确认是完整标签名：<title> 不能匹配 <originaltitle>
        const size_t after = p + open.size();
        if (after < xml.size() &&
            (xml[after] == '>' || xml[after] == ' ' || xml[after] == '/' ||
             xml[after] == '\t' || xml[after] == '\n' || xml[after] == '\r')) {
            break;
        }
        p = xml.find(open, p + 1);
    }
    if (p == std::string::npos) return false;

    const size_t gt = xml.find('>', p);
    if (gt == std::string::npos) return false;
    // 自闭合
    if (xml[gt - 1] == '/') { out.clear(); return true; }

    const std::string close = "</" + tag + ">";
    const size_t c = xml.find(close, gt + 1);
    if (c == std::string::npos) return false;
    out = decodeEntities(trim(xml.substr(gt + 1, c - gt - 1)));
    return true;
}

// 取所有同名标签的文本（用于多个 <genre>）。
std::vector<std::string> extractAllTags(const std::string& xml, const std::string& tag) {
    std::vector<std::string> out;
    const std::string open = "<" + tag;
    const std::string close = "</" + tag + ">";
    size_t p = 0;
    while ((p = xml.find(open, p)) != std::string::npos) {
        const size_t after = p + open.size();
        if (after >= xml.size() ||
            !(xml[after] == '>' || xml[after] == ' ' || xml[after] == '/' ||
              xml[after] == '\t' || xml[after] == '\n' || xml[after] == '\r')) {
            p = after;
            continue;
        }
        const size_t gt = xml.find('>', p);
        if (gt == std::string::npos) break;
        const size_t c = xml.find(close, gt + 1);
        if (c == std::string::npos) break;
        const std::string v = decodeEntities(trim(xml.substr(gt + 1, c - gt - 1)));
        if (!v.empty()) out.push_back(v);
        p = c + close.size();
    }
    return out;
}

bool fileExists(const std::string& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

// 在目录里按候选名单找第一个存在的文件。
// 扩展名大小写不敏感 —— 从 Windows 拷过来的片源常见 .JPG。
std::string findFirstInDir(const fs::path& dir, const std::vector<std::string>& stems,
                           const std::vector<std::string>& exts) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return {};
    for (const auto& stem : stems) {
        for (const auto& ext : exts) {
            // 先直接拼（覆盖绝大多数情况）
            const fs::path direct = dir / (stem + ext);
            if (fileExists(direct.string())) return direct.string();
        }
    }
    // 大小写不敏感兜底：遍历目录一次，比对小写名
    std::vector<std::string> want;
    for (const auto& stem : stems)
        for (const auto& ext : exts) {
            std::string w = stem + ext;
            std::transform(w.begin(), w.end(), w.begin(),
                           [](unsigned char c) { return std::tolower(c); });
            want.push_back(w);
        }
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        if (!e.is_regular_file()) continue;
        std::string name = e.path().filename().string();
        std::transform(name.begin(), name.end(), name.begin(),
                       [](unsigned char c) { return std::tolower(c); });
        for (const auto& w : want)
            if (name == w) return e.path().string();
    }
    return {};
}

const std::vector<std::string> kImageExts = {".jpg", ".jpeg", ".png", ".JPG", ".PNG"};

} // namespace

std::string NfoMetadata::genreString() const {
    std::string s;
    for (size_t i = 0; i < genres.size(); ++i) {
        if (i) s += ",";
        s += genres[i];
    }
    return s;
}

bool parseNfo(const std::string& xml, NfoMetadata& out, std::string* err) {
    out = NfoMetadata();

    if (xml.empty()) {
        if (err) *err = "empty";
        return false;
    }
    // 至少要有一个成对标签，否则不是 NFO。
    // 注意不检查 XML 声明：很多 NFO 没有声明也能用。
    if (xml.find('<') == std::string::npos || xml.find('>') == std::string::npos) {
        if (err) *err = "not_xml";
        return false;
    }

    extractTag(xml, "title", out.title);
    extractTag(xml, "originaltitle", out.original_title);
    extractTag(xml, "plot", out.plot);
    if (out.plot.empty()) extractTag(xml, "outline", out.plot);   // 旧版写法
    extractTag(xml, "tagline", out.tagline);
    out.genres = extractAllTags(xml, "genre");

    // 海报：<thumb aspect="poster"> 优先，其次 <poster>
    std::string poster;
    if (extractTag(xml, "thumb", poster) && !poster.empty()) out.poster = poster;
    std::string legacyPoster;
    if (extractTag(xml, "poster", legacyPoster) && !legacyPoster.empty() && out.poster.empty())
        out.poster = legacyPoster;

    // 背景图：<fanart><thumb>url</thumb></fanart>
    const size_t fan = xml.find("<fanart");
    if (fan != std::string::npos) {
        const size_t fanEnd = xml.find("</fanart>", fan);
        if (fanEnd != std::string::npos) {
            std::string fthumb;
            if (extractTag(xml.substr(fan, fanEnd - fan), "thumb", fthumb))
                out.fanart = fthumb;
        }
    }

    std::string v;
    if (extractTag(xml, "year", v)) {
        try { out.year = std::stoi(v); } catch (...) { out.year = 0; }
        // 明显非法的年份当作未知：Kodi 里常见 year=0 或 year=null
        if (out.year < 1870 || out.year > 2200) out.year = 0;
    }
    if (extractTag(xml, "premiered", v) || extractTag(xml, "releasedate", v)) {
        out.release_date = v;
        if (out.year == 0 && v.size() >= 4) {
            try { out.year = std::stoi(v.substr(0, 4)); } catch (...) {}
        }
    }
    if (extractTag(xml, "rating", v)) {
        try { out.rating = std::stod(v); } catch (...) { out.rating = -1.0; }
        // 0 或越界视为无评分。0 分不是有效评分，是占位。
        if (out.rating <= 0.0 || out.rating > 10.0) out.rating = -1.0;
    }
    if (extractTag(xml, "runtime", v)) {
        try { out.runtime_minutes = std::stoi(v); } catch (...) { out.runtime_minutes = -1; }
        if (out.runtime_minutes <= 0) out.runtime_minutes = -1;
    }

    // 「成功」的判据：至少解析出一个有用字段。
    // 只有 <movie></movie> 空壳的 NFO 不应该算成功，
    // 否则调用方会以为找到了元数据、从而不再回退到在线刮削。
    if (out.empty() && out.plot.empty() && out.year == 0 && out.rating < 0) {
        if (err) *err = "no_fields";
        return false;
    }
    return true;
}

std::string findNfoFor(const std::string& media_path) {
    if (media_path.empty()) return {};
    const fs::path mp(media_path);
    const fs::path dir = mp.parent_path();
    if (dir.empty()) return {};

    // 1) 同名 .nfo
    fs::path same = mp;
    same.replace_extension(".nfo");
    if (fileExists(same.string())) return same.string();

    // 2) 目录级 movie.nfo（一个目录一部片）
    const fs::path movie = dir / "movie.nfo";
    if (fileExists(movie.string())) return movie.string();

    // 3) 目录名 .nfo
    const std::string dirname = dir.filename().string();
    if (!dirname.empty()) {
        const fs::path byDir = dir / (dirname + ".nfo");
        if (fileExists(byDir.string())) return byDir.string();
    }
    return {};
}

std::string findLocalPoster(const std::string& media_path) {
    if (media_path.empty()) return {};
    const fs::path mp(media_path);
    const fs::path dir = mp.parent_path();
    if (dir.empty()) return {};
    const std::string base = mp.stem().string();

    std::vector<std::string> stems;
    if (!base.empty()) stems.push_back(base + "-poster");
    if (!base.empty()) stems.push_back(base);
    stems.push_back("poster");
    stems.push_back("folder");   // Windows/部分下载器用的命名
    return findFirstInDir(dir, stems, kImageExts);
}

std::string findLocalFanart(const std::string& media_path) {
    if (media_path.empty()) return {};
    const fs::path mp(media_path);
    const fs::path dir = mp.parent_path();
    if (dir.empty()) return {};
    const std::string base = mp.stem().string();

    std::vector<std::string> stems;
    if (!base.empty()) stems.push_back(base + "-fanart");
    stems.push_back("fanart");
    stems.push_back("backdrop");
    return findFirstInDir(dir, stems, kImageExts);
}

} // namespace muvik
