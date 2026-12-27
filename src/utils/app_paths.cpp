#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

#include <sys/stat.h>
#include <sys/types.h>

#include "utils/app_paths.hpp"

#if defined(ANDROID)
#include <SDL2/SDL_system.h>
#endif

#include <filesystem>

namespace fs = std::filesystem;

namespace muvik {

std::string AppPaths::homeDir() {
#if defined(_WIN32)
    const char* profile = std::getenv("USERPROFILE");
    if (profile && *profile) return profile;
#endif
    const char* home = std::getenv("HOME");
    if (home && *home) return home;
    return "";
}

std::string AppPaths::configDir() {
#if defined(ANDROID)
    if (const char* internal = SDL_AndroidGetInternalStoragePath();
        internal && *internal) {
        return std::string(internal) + "/yiufplayer";
    }
    if (const char* tmp = std::getenv("TMPDIR"); tmp && *tmp) {
        return std::string(tmp) + "/yiufplayer";
    }
    return "/data/local/tmp/yiufplayer";
#elif defined(_WIN32)
    // Windows 使用 %APPDATA%\yiufplayer，避免受当前工作目录影响。
    const char* appdata = std::getenv("APPDATA");
    if (appdata && *appdata) return std::string(appdata) + "/yiufplayer";
    const char* profile = std::getenv("USERPROFILE");
    if (profile && *profile) return std::string(profile) + "/AppData/Roaming/yiufplayer";
    return "./yiufplayer";
#else
    std::string base;
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg) {
        base = std::string(xdg);
    } else {
        const char* home = std::getenv("HOME");
        if (home && *home) {
            base = std::string(home) + "/.config";
        }
    }
    if (!base.empty()) {
        std::string new_path = base + "/yiufplayer";
        std::string old_path = base + "/muvik";
        std::error_code ec;
        if (fs::exists(new_path, ec)) return new_path;
        if (fs::exists(old_path, ec)) {
            // 平滑无感自动迁移旧版目录
            fs::rename(old_path, new_path, ec);
            if (!ec) return new_path;
            return old_path;
        }
        return new_path;
    }
    return "./yiufplayer";
#endif
}

std::string AppPaths::pluginsDir() {
    return configDir() + "/plugins";
}

std::string AppPaths::themesDir() {
    std::string d = configDir() + "/themes";
    ensureDir(d);
    return d;
}

std::string AppPaths::steamAppId() {
    const char* env_id = std::getenv("STEAM_APP_ID");
    if (!env_id || !*env_id) env_id = std::getenv("MUVIK_STEAM_APP_ID");
    if (env_id && *env_id) return env_id;
    // **占位符，待 owner 在 Steamworks 创建应用后替换为真实 AppID。**
    // 旧默认值 3290940 经公开 Steam API 查询属于另一款产品的 DLC，
    // 不能再作为默认值（SteamPipe 模板同样保留 123456/123457 占位）。
    // 在 owner 提供真实 ID 前，不要上传 depot / 发布。
    return "123456";
}

std::vector<std::string> AppPaths::workshopSearchPaths(const std::string& app_id_arg) {
    // 空串 = 用统一的 AppID 解析（环境变量优先）。
    const std::string app_id =
        app_id_arg.empty() ? steamAppId() : app_id_arg;
    std::vector<std::string> paths;
    const char* env_ws = std::getenv("STEAM_WORKSHOP_PATH");
    if (!env_ws || !*env_ws) env_ws = std::getenv("MUVIK_WORKSHOP_DIR");
    if (env_ws && *env_ws) {
        if (fs::exists(env_ws)) paths.push_back(env_ws);
    }

    std::string home = homeDir();
    std::vector<std::string> candidates = {
        home + "/.local/share/Steam/steamapps/workshop/content/" + app_id,
        home + "/.steam/steam/steamapps/workshop/content/" + app_id,
        home + "/.steam/root/steamapps/workshop/content/" + app_id,
        home + "/Library/Application Support/Steam/steamapps/workshop/content/" + app_id,
    };

    for (const auto& c : candidates) {
        if (fs::exists(c) && std::find(paths.begin(), paths.end(), c) == paths.end()) {
            paths.push_back(c);
        }
    }
    return paths;
}

std::string AppPaths::configFile(const std::string& filename) {
    return configDir() + "/" + filename;
}

bool AppPaths::ensureDir(const std::string& dir) {
    if (dir.empty()) return false;
    std::error_code ec;
    if (fs::exists(dir, ec)) return fs::is_directory(dir, ec);
    return fs::create_directories(dir, ec) && !ec;
}

bool AppPaths::restrictToOwner(const std::string& path) {
#if !defined(_WIN32)
    // POSIX：0600 = 属主读写，组与其他用户无权限。
    // 先 chmod 再确认 —— 有些文件系统（如某些 FUSE 挂载）会静默忽略。
    if (::chmod(path.c_str(), S_IRUSR | S_IWUSR) != 0) return false;
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) return false;
    return (st.st_mode & (S_IRWXG | S_IRWXO)) == 0;
#else
    (void)path;
    return false;
#endif
}

bool AppPaths::isTrimUI() {
    if (const char* env = std::getenv("MUVIK_FORCE_TRIMUI")) {
        return *env && *env != '0';
    }
    std::error_code ec;
    return fs::exists("/etc/trimui_device.txt", ec) ||
           fs::exists("/usr/trimui", ec) ||
           fs::exists("/mnt/SDCARD/trimui", ec);
}

std::string AppPaths::abbreviateHome(const std::string& path) {
    const std::string home = homeDir();
    if (home.empty() || path.size() < home.size()) return path;
    if (path.compare(0, home.size(), home) != 0) return path;
    // 必须落在路径分隔处，避免 /home/deck2 被误认为 /home/deck 的子路径
    if (path.size() > home.size() && path[home.size()] != '/'
            && path[home.size()] != '\\') {
        return path;
    }
    return "~" + path.substr(home.size());
}

std::string AppPaths::shortenForDisplay(const std::string& path) {
    // 先试 ~ 缩写（最常见、最可读）
    const std::string abbrev = abbreviateHome(path);
    if (abbrev != path && abbrev.size() <= 42) return abbrev;

    // 缩不到（路径不在主目录下，如沙箱 / 临时目录）或仍然太长：
    // 只保留末尾两段，前面加省略号。
    //
    // 为什么不显示全路径：界面卡片宽度固定，长路径会被硬截断成
    // 半截乱码；而且对用户来说「…/yiufplayer/plugins」比
    //「/var/folders/7b/.../shots_xxx/config/yiufplayer/plugins」
    // 有用得多 —— 他要认的是最后那个 plugins 目录。
    std::vector<std::string> segs;
    std::string cur;
    for (char c : path) {
        if (c == '/' || c == '\\') {
            if (!cur.empty()) { segs.push_back(cur); cur.clear(); }
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) segs.push_back(cur);

    if (segs.size() <= 2) return path;
    return "…/" + segs[segs.size() - 2] + "/" + segs.back();
}

} // namespace muvik
