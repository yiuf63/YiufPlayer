#pragma once

#include <string>
#include <vector>

namespace muvik {

// 应用数据目录的统一解析。遵循 XDG 规范，兼容 Linux / SteamOS、macOS 与 Android。
class AppPaths {
public:
    // 用户主目录，如 /home/deck 或 /Users/xxx
    static std::string homeDir();

    // 配置根目录，如 ~/.config/muvik（必要时创建）
    static std::string configDir();

    // 插件目录 ~/.config/muvik/plugins（必要时创建）
    static std::string pluginsDir();

    // 主题目录 ~/.config/muvik/themes（必要时创建）
    static std::string themesDir();

    // Steam AppID：`STEAM_APP_ID` / `MUVIK_STEAM_APP_ID` 环境变量优先，
    // 否则返回占位符 "123456"（**待 owner 创建 Steamworks app 后替换为真实 AppID**）。
    // 旧默认值 3290940 经查属于另一款产品的 DLC，不可再用。
    //
    // **必须只有这一处解析。** 此前 `PluginManager::getSteamAppId()` 会读
    // 环境变量，而 `muvik_theme.cpp` 的创意工坊主题扫描走的是
    // `workshopSearchPaths()` 的**默认参数**（硬编码旧 AppID）——
    // 环境变量覆盖 AppID 时工坊主题的路径就扫错了（第 232 轮）。
    static std::string steamAppId();

    // Steam 创意工坊搜索路径列表
    //（传空串或省略 = 用 steamAppId()）。
    static std::vector<std::string> workshopSearchPaths(const std::string& app_id = "");

    // 配置文件完整路径，如 ~/.config/muvik/<name>
    static std::string configFile(const std::string& filename);

    // 确保某个目录存在，返回是否成功
    static bool ensureDir(const std::string& dir);

    // **把文件权限收紧为「仅属主可读写」（0600）。**
    //
    // 为什么需要：`network_sources.json` 存 WebDAV 密码、`plugin_config.dat`
    // 存插件 API key、`history.dat` 存播放记录。默认 umask 022 下它们是
    // 0644 —— **同机其他用户可读**（第 199 轮实测确认）。
    //
    // 只对含凭据的文件调用；普通配置文件（库列表、缓存）保持默认权限
    // 也无妨，但统一收紧更省心。
    //
    // 失败不致命（只读文件系统 / 不支持的平台）—— 返回 false，调用方忽略。
    static bool restrictToOwner(const std::string& path);

    // 把绝对路径里的主目录缩写成 `~`，便于在界面里显示。
    //
    // 例：/home/deck/.config/yiufplayer/plugins
    //   → ~/.config/yiufplayer/plugins
    //
    // 界面卡片宽度有限，绝对路径常被截断；而且用户看不出那是自己的
    // 配置目录。缩写后既短又表意。不在主目录下的路径原样返回。
    static std::string abbreviateHome(const std::string& path);

    // 界面上显示的路径：优先 ~ 缩写，缩不到或太长时只留末尾两段。
    static std::string shortenForDisplay(const std::string& path);

    // 检查当前设备是否为 TrimUI 系列掌机 (TrimUI Smart Pro / Brick / Smart)
    static bool isTrimUI();
};

} // namespace muvik
