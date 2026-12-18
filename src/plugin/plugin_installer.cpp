#include <string>
#include <vector>
#include "plugin/plugin_installer.hpp"
#include "utils/app_paths.hpp"
#include <borealis/core/logger.hpp>
#include <filesystem>
#include <cstdio>
#include <cstdlib>
#include <array>
#include <sstream>
#include <sys/wait.h>
#include <cctype>

namespace fs = std::filesystem;

namespace muvik {

namespace {

// 执行命令并收集 stdout。参数以数组传入，不经过 shell，
// 从根本上避免文件名中的空格/引号导致的命令注入。
std::string runCommand(const std::vector<std::string>& argv, int& exit_code) {
    exit_code = -1;
    if (argv.empty()) return "";

    std::string cmd;
    for (size_t i = 0; i < argv.size(); ++i) {
        if (i) cmd += ' ';
        // 单引号包裹，内部单引号转义为 '\''
        cmd += "'";
        for (char c : argv[i]) {
            if (c == '\'') cmd += "'\\''";
            else cmd += c;
        }
        cmd += "'";
    }

    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) return "";

    std::string out;
    std::array<char, 4096> buf{};
    while (fgets(buf.data(), (int)buf.size(), pipe)) out += buf.data();
    int status = pclose(pipe);
    exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return out;
}

bool endsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() &&
           s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

} // namespace

namespace {

// 找一个可用的解压命令。
//
// **为什么需要这个（真实缺陷）**：
//   原实现直接调 `unzip`。而 ubuntu 容器 / CI 镜像**不预装 unzip**，
//   于是在那些环境里插件安装整组失败，报「无法读取压缩包内容
//   （文件损坏或不是有效 ZIP）」—— 用户会以为自己的包坏了。
//
//   实测：容器里 6 项 plugin_installer 断言全挂，全指向同一个根因。
//
// SteamOS / 嵌入式设备的预装情况同样不确定，所以按常见实现依次尝试：
//   unzip（Debian/Arch 通常有）、busybox unzip（嵌入式常见）、
//   bsdtar（libarchive 自带，能读 zip）、7z。
// 找到第一个可用的就用它，都没有时给出明确的安装提示。
struct UnzipTool {
    std::string name;       // 用于报错信息
    std::string list_cmd;   // 列出条目（每行一个路径）
    std::string extract_cmd;// 解压到目录
};

bool toolExists(const std::string& probe) {
    int rc = -1;
    runCommand({"/bin/sh", "-c", probe + " >/dev/null 2>&1"}, rc);
    return rc == 0;
}

std::string g_unzip_tool;   // 缓存：探测一次就够

bool resolveUnzip(std::string& err) {
    if (!g_unzip_tool.empty()) return true;
    for (const char* cand : {"unzip", "busybox", "bsdtar", "7z"}) {
        if (toolExists(std::string("command -v ") + cand)) {
            g_unzip_tool = cand;
            return true;
        }
    }
    err = "系统缺少解压工具（unzip / busybox / bsdtar / 7z 都没找到）。"
          "请先安装其一，例如 Debian 系：sudo apt install unzip";
    return false;
}

} // namespace

bool PluginInstaller::validateZipEntries(const std::string& zip_path, std::string& err) {
    if (!resolveUnzip(err)) return false;
    int rc = -1;
    // 不同实现的列举参数不同
    std::string listing;
    if (g_unzip_tool == "unzip") {
        listing = runCommand({g_unzip_tool, "-Z1", zip_path}, rc);
    } else if (g_unzip_tool == "busybox") {
        listing = runCommand({g_unzip_tool, "unzip", "-l", zip_path}, rc);
    } else if (g_unzip_tool == "bsdtar") {
        listing = runCommand({g_unzip_tool, "-tf", zip_path}, rc);
    } else {
        listing = runCommand({g_unzip_tool, "l", "-ba", zip_path}, rc);
    }
    if (rc != 0) {
        err = "无法读取压缩包内容（文件损坏或不是有效 ZIP）";
        return false;
    }

    std::istringstream iss(listing);
    std::string entry;
    bool has_library = false;
    while (std::getline(iss, entry)) {
        if (!entry.empty() && entry.back() == '\r') entry.pop_back();
        if (entry.empty()) continue;

        // Zip Slip 防护：绝对路径与上跳目录一律拒绝
        if (!entry.empty() && entry[0] == '/') {
            err = "压缩包内含有绝对路径条目，已拒绝安装：" + entry;
            return false;
        }
        if (entry.find("..") != std::string::npos) {
            err = "压缩包内含有路径穿越条目，已拒绝安装：" + entry;
            return false;
        }
        // 允许任何相对路径的 .js 入口（manifest.main 可指向 entry/main.js），
        // 不再只认根目录 main.js。真正加载时 JSPlugin 还会校验入口是
        // 插件目录内的相对路径。
        if (endsWith(entry, ".so") || endsWith(entry, ".dylib") || endsWith(entry, ".dll") ||
            endsWith(entry, "manifest.json") || endsWith(entry, ".js")) {
            has_library = true;
        }
    }

    if (!has_library) {
        err = "压缩包内未找到有效插件（需包含 main.js、manifest.json 或动态库）";
        return false;
    }
    return true;
}

PluginInstaller::Result PluginInstaller::installFromZip(const std::string& zip_path,
                                                        const std::string& install_name) {
    Result r;

    std::error_code ec;
    if (!fs::exists(zip_path, ec) || !fs::is_regular_file(zip_path, ec)) {
        r.message = "文件不存在：" + zip_path;
        return r;
    }
    if (!endsWith(zip_path, ".zip")) {
        r.message = "目前仅支持 .zip 格式的插件包";
        return r;
    }

    std::string err;
    if (!validateZipEntries(zip_path, err)) {
        r.message = err;
        return r;
    }

    // 子目录名：优先使用调用方指定，否则用包文件名
    std::string name = install_name;
    if (name.empty()) {
        name = fs::path(zip_path).stem().string();
    }
    // 目录名净化：只允许字母数字下划线和短横线
    for (char& c : name) {
        if (!isalnum((unsigned char)c) && c != '_' && c != '-') c = '_';
    }
    if (name.empty()) name = "plugin";

    std::string base = AppPaths::pluginsDir();
    AppPaths::ensureDir(base);
    std::string target = base + "/" + name;

    // 目标已存在则拒绝，避免覆盖正在使用的插件
    if (fs::exists(target, ec)) {
        r.message = "已存在同名插件目录：" + name + "\n请先卸载或换一个包名";
        return r;
    }

    if (!AppPaths::ensureDir(target)) {
        r.message = "无法创建插件目录：" + target;
        return r;
    }

    // 解压到子目录
    int rc = -1;
    // 解压也要用探测到的工具，不能写死 unzip（同 validateZipEntries 的理由）
    if (!resolveUnzip(err)) {
        r.message = err;
        return r;
    }
    if (g_unzip_tool == "unzip") {
        runCommand({g_unzip_tool, "-o", "-q", zip_path, "-d", target}, rc);
    } else if (g_unzip_tool == "busybox") {
        runCommand({g_unzip_tool, "unzip", "-o", "-q", zip_path, "-d", target}, rc);
    } else if (g_unzip_tool == "bsdtar") {
        std::error_code mk_ec;
        fs::create_directories(target, mk_ec);
        runCommand({g_unzip_tool, "-xf", zip_path, "-C", target}, rc);
    } else {
        std::error_code mk_ec;
        fs::create_directories(target, mk_ec);
        runCommand({g_unzip_tool, "x", "-y", "-o" + target, zip_path}, rc);
    }
    if (rc != 0) {
        std::error_code rc2;
        fs::remove_all(target, rc2);
        r.message = "解压失败，已回滚";
        return r;
    }

    // 校验解压结果里确实有插件
    bool found = false;
    try {
        for (const auto& e : fs::recursive_directory_iterator(target)) {
            if (!e.is_regular_file()) continue;
            std::string ext = e.path().extension().string();
            std::string fname = e.path().filename().string();
            if (ext == ".so" || ext == ".dylib" || ext == ".dll" ||
                ext == ".js" || fname == "manifest.json") {
                found = true;
                break;
            }
        }
    } catch (...) {}

    if (!found) {
        std::error_code rc2;
        fs::remove_all(target, rc2);
        r.message = "解压后未找到有效插件内容，已回滚";
        return r;
    }

    r.ok = true;
    r.install_dir = target;
    r.message = "安装成功：" + name;
    brls::Logger::info("插件包已安装到 {}", target);
    return r;
}

std::vector<std::string> PluginInstaller::listInstalledDirs() {
    std::vector<std::string> out;
    std::string base = AppPaths::pluginsDir();
    std::error_code ec;
    if (!fs::exists(base, ec)) return out;
    try {
        for (const auto& e : fs::directory_iterator(base)) {
            if (e.is_directory()) out.push_back(e.path().string());
        }
    } catch (...) {}
    return out;
}

bool PluginInstaller::uninstall(const std::string& install_dir) {
    if (install_dir.empty()) return false;
    // 安全检查：只允许删除插件目录之下的路径
    std::string base = AppPaths::pluginsDir();
    std::string canonical_base, canonical_target;
    std::error_code ec;
    canonical_base = fs::weakly_canonical(base, ec).string();
    canonical_target = fs::weakly_canonical(install_dir, ec).string();
    if (canonical_base.empty() || canonical_target.empty()) return false;
    if (canonical_target.rfind(canonical_base, 0) != 0) return false;
    if (canonical_target == canonical_base) return false;

    std::error_code rc;
    fs::remove_all(canonical_target, rc);
    return !rc;
}

} // namespace muvik
