#include "utils/i18n.hpp"

#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>
#include "utils/app_paths.hpp"
#include "utils/atomic_file.hpp"
#include "utils/resource_locator.hpp"

namespace muvik::i18n {

namespace {

std::mutex g_mutex;
std::string g_configured_lang = "auto";
std::string g_resolved_lang = "zh-Hans";

nlohmann::json g_current_json;
nlohmann::json g_zh_json;
nlohmann::json g_en_json;
bool g_initialized = false;

const std::vector<LanguageOption> kAvailableLanguages = {
    {"auto", "跟随系统 / Auto"},
    {"zh-Hans", "简体中文"},
    {"en-US", "English"},
};

std::string getLocaleFilePath() {
    return AppPaths::configDir() + "/locale";
}

nlohmann::json loadJsonFile(const std::string& path) {
    std::ifstream file(path);
    if (!file.is_open()) return nlohmann::json::object();
    try {
        nlohmann::json j;
        file >> j;
        return j;
    } catch (...) {
        return nlohmann::json::object();
    }
}

// 尝试从多个备选路径加载翻译文件
nlohmann::json loadLocaleCatalog(const std::string& locale) {
    std::vector<std::string> candidates;

    // 1. 通过 ResourceLocator 定位到的资源目录
    const std::string& res_dir = ResourceLocator::resourceDir();
    if (!res_dir.empty()) {
        candidates.push_back(res_dir + "/i18n/" + locale + "/muvik.json");
        candidates.push_back(res_dir + "/i18n/" + locale + "/deck_player.json");
    }

    // 2. 相对可执行文件目录
    //
    // 安装目录名必须同时覆盖 "yiufplayer"（当前 CMakeLists 的安装目标）与
    // "muvik"（旧版布局 / Flatpak）。之前只查 muvik，配合
    // install(DESTINATION share/yiufplayer)，装出来就是英文界面变中文 key、
    // 或者整块文字消失 —— 与 resource_locator 的同一处缺陷同源。
    const std::string exe_dir = ResourceLocator::executableDir();
    if (!exe_dir.empty()) {
        candidates.push_back(exe_dir + "/resources/i18n/" + locale + "/muvik.json");
        candidates.push_back(exe_dir + "/../resources/i18n/" + locale + "/muvik.json");
        for (const char* app : {"yiufplayer", "muvik"}) {
            candidates.push_back(exe_dir + "/share/" + app + "/resources/i18n/" + locale + "/muvik.json");
            candidates.push_back(exe_dir + "/../share/" + app + "/resources/i18n/" + locale + "/muvik.json");
        }
    }

    // 3. 环境变量 MUVIK_RESOURCES
    if (const char* env = std::getenv("MUVIK_RESOURCES")) {
        candidates.push_back(std::string(env) + "/i18n/" + locale + "/muvik.json");
    }

    // 4. 当前工作目录及相对路径
    candidates.push_back("resources/i18n/" + locale + "/muvik.json");
    candidates.push_back("./resources/i18n/" + locale + "/muvik.json");
    candidates.push_back("../resources/i18n/" + locale + "/muvik.json");
    candidates.push_back("resources/i18n/" + locale + "/deck_player.json");
    candidates.push_back("./resources/i18n/" + locale + "/deck_player.json");
    candidates.push_back("../resources/i18n/" + locale + "/deck_player.json");

    // 5. 常见系统安装路径（同样两个目录名都要覆盖）
    for (const char* app : {"yiufplayer", "muvik"}) {
        candidates.push_back(std::string("/app/share/") + app + "/resources/i18n/" + locale + "/muvik.json");
        candidates.push_back(std::string("/usr/share/") + app + "/resources/i18n/" + locale + "/muvik.json");
        candidates.push_back(std::string("/usr/local/share/") + app + "/resources/i18n/" + locale + "/muvik.json");
    }

    for (const auto& path : candidates) {
        nlohmann::json j = loadJsonFile(path);
        if (!j.empty()) return j;
    }
    return nlohmann::json::object();
}

// 从 POSIX locale 接口取语言，作为环境变量缺失时的兜底。
//
// **为什么需要**：Steam 启动子进程时不一定传 LANG/LC_ALL。
// 实测 Steam Deck 上通过 Steam 启动后这些变量可能全为空，
// 于是 detectSystemLanguage() 走到「默认中文」，英文用户看到中文界面。
//
// setlocale(LC_ALL, "") 读的是系统 locale 配置（不是环境变量），
// 返回形如 "zh_CN.UTF-8" / "en_US.UTF-8" / "C" 的字符串。
// 注意两者都用：环境变量优先（用户可显式覆盖），locale 兜底。
static std::string localeFromSystem() {
    // ① POSIX locale（环境变量缺失时的第一层兜底）。
    //    注意：环境变量全空时 setlocale(LC_ALL, "") 往往返回 "C"，
    //    也就是「未配置」——单靠它救不回来（Deck 实测就是 C）。
    const char* loc = std::setlocale(LC_ALL, "");
    if (loc && *loc) {
        std::string s(loc);
        if (s != "C" && s != "POSIX") return s;
    }

#if defined(__APPLE__)
    // ② macOS：读系统偏好设置里的语言列表。
    //    首选项是 AppleLanguages 数组的第一项，形如 ("zh-Hans-CN", "en-US")。
    //    直接调 defaults 命令太重（要 fork），用 CFPreferences 更快；
    //    但为保持 i18n.cpp 无额外链接依赖，这里退而求其次：
    //    读 ~/.GlobalPreferences.plist 太脆弱，改用 NSLocale 需要 ObjC。
    //    实际 macOS 上 LANG 通常有值，走不到这里，故不做额外处理。
#elif defined(__linux__)
    // ② Linux / SteamOS：读 /etc/locale.conf 与 /etc/default/locale。
    //    Steam Deck 上 LANG 常由这些文件设置；Steam 启动子进程时
    //    不一定继承环境变量，但文件总在。
    for (const char* f : {"/etc/locale.conf", "/etc/default/locale"}) {
        std::ifstream in(f);
        if (!in.is_open()) continue;
        std::string line;
        while (std::getline(in, line)) {
            if (line.rfind("LANG=", 0) == 0 || line.rfind("LANGUAGE=", 0) == 0) {
                std::string v = line.substr(line.find('=') + 1);
                if (v.size() >= 2 && (v.front() == '"' || v.front() == '\''))
                    v = v.substr(1, v.size() - 2);
                if (!v.empty()) return v;
            }
        }
    }
    // ③ 最后一层：glibc 的编译期默认 locale
    if (const char* env = std::getenv("LANGUAGE")) {
        if (*env) return env;
    }
#endif
    return "";
}

std::string detectSystemLanguage() {
    const char* env_lang = std::getenv("MUVIK_LANG");
    if (!env_lang || !*env_lang) env_lang = std::getenv("LC_ALL");
    if (!env_lang || !*env_lang) env_lang = std::getenv("LANG");
    if (!env_lang || !*env_lang) env_lang = std::getenv("LANGUAGE");

    // 环境变量全空时退回系统 locale（Steam 启动的常见情况）
    std::string sys_loc;
    if (!env_lang || !*env_lang) {
        sys_loc = localeFromSystem();
        if (!sys_loc.empty()) env_lang = sys_loc.c_str();
    }

    if (env_lang && *env_lang) {
        std::string s(env_lang);
        if (s.find("zh") != std::string::npos || s.find("CN") != std::string::npos || s.find("Hans") != std::string::npos) {
            return "zh-Hans";
        }
        if (s.find("en") != std::string::npos) {
            return "en-US";
        }
    }
    // 默认中文
    return "zh-Hans";
}

void reloadCatalogsLocked() {
    g_zh_json = loadLocaleCatalog("zh-Hans");
    g_en_json = loadLocaleCatalog("en-US");

    if (g_configured_lang == "auto") {
        g_resolved_lang = detectSystemLanguage();
        // 打印探测依据，否则用户报「语言不对」时无从判断是
        // 环境变量缺失、locale 读不到、还是识别规则不认这个值。
        {
            const char* l1 = std::getenv("MUVIK_LANG");
            const char* l2 = std::getenv("LC_ALL");
            const char* l3 = std::getenv("LANG");
            const char* l4 = std::getenv("LANGUAGE");
            // i18n.cpp 刻意不依赖 borealis（单元测试要用），所以走 stderr。
            std::fprintf(stderr,
                "[I18N] 探测结果=%s | MUVIK_LANG=%s LC_ALL=%s LANG=%s "
                "LANGUAGE=%s setlocale=%s\n",
                g_resolved_lang.c_str(),
                l1 ? l1 : "(空)", l2 ? l2 : "(空)", l3 ? l3 : "(空)",
                l4 ? l4 : "(空)",
                std::setlocale(LC_ALL, nullptr) ? std::setlocale(LC_ALL, nullptr) : "(空)");
        }
    } else {
        g_resolved_lang = g_configured_lang;
    }

    if (g_resolved_lang == "en-US") {
        g_current_json = g_en_json;
    } else {
        g_current_json = g_zh_json;
    }
}

} // namespace

void init() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_initialized) return;

    // 从配置文件读取
    std::ifstream file(getLocaleFilePath());
    if (file.is_open()) {
        std::string line;
        if (std::getline(file, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) {
                line.pop_back();
            }
            if (line == "zh-Hans" || line == "en-US" || line == "auto") {
                g_configured_lang = line;
            }
        }
    }

    // 允许通过环境变量临时覆盖
    if (const char* env = std::getenv("MUVIK_LANG")) {
        std::string s(env);
        if (s == "zh-Hans" || s == "en-US" || s == "auto") {
            g_configured_lang = s;
        }
    }

    reloadCatalogsLocked();
    g_initialized = true;
}

std::string getLanguage() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_initialized) {
        // 懒初始化
        reloadCatalogsLocked();
        g_initialized = true;
    }
    return g_configured_lang;
}

std::string getResolvedLanguage() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_initialized) {
        reloadCatalogsLocked();
        g_initialized = true;
    }
    return g_resolved_lang;
}

void setLanguage(const std::string& lang) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (lang != "zh-Hans" && lang != "en-US" && lang != "auto") {
        return;
    }
    g_configured_lang = lang;
    reloadCatalogsLocked();
    g_initialized = true;

    // 持久化保存（原子写入，写入中断不会留下空文件把语言重置）
    AppPaths::ensureDir(AppPaths::configDir());
    atomicWriteFile(getLocaleFilePath(), g_configured_lang + "\n");
}

const std::vector<LanguageOption>& getAvailableLanguages() {
    return kAvailableLanguages;
}

std::string tr(const std::string& key, const std::string& fallback) {
    if (key.empty()) return fallback;

    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_initialized) {
        reloadCatalogsLocked();
        g_initialized = true;
    }

    // 将 key 按 '.' 或 '/' 拆解成 JSON 指针路径
    std::vector<std::string> parts;
    std::string token;
    for (char c : key) {
        if (c == '.' || c == '/') {
            if (!token.empty()) {
                parts.push_back(token);
                token.clear();
            }
        } else {
            token.push_back(c);
        }
    }
    if (!token.empty()) {
        parts.push_back(token);
    }

    auto lookup = [&parts](const nlohmann::json& root) -> std::string {
        if (root.empty() || parts.empty()) return "";
        const nlohmann::json* cur = &root;
        for (const auto& part : parts) {
            if (!cur->is_object() || !cur->contains(part)) {
                return "";
            }
            cur = &(*cur)[part];
        }
        if (cur->is_string()) {
            return cur->get<std::string>();
        }
        return "";
    };

    // 1. 优先查当前语言
    std::string val = lookup(g_current_json);
    if (!val.empty()) return val;

    // 2. 回退查默认中文语言
    val = lookup(g_zh_json);
    if (!val.empty()) return val;

    // 3. 最终返回 fallback 或 key
    return fallback.empty() ? key : fallback;
}

} // namespace muvik::i18n
