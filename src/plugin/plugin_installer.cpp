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
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/wait.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#endif
#include <cerrno>
#include <cctype>

namespace fs = std::filesystem;

namespace muvik {

namespace {

// 执行命令并收集 stdout。
//
// 直接 fork + execvp，参数以数组传入、**不经过 shell**。原实现虽然把
// 每个参数都单引号转义后拼成一条字符串交给 popen()，实际仍经由
// /bin/sh 解析 —— 注释声称「不经过 shell」与事实不符，也意味着任何
// 转义疏漏都会变成命令注入。现在完全消除 shell 这一层。
#if defined(_WIN32)
// Windows: 走 fork+exec 的等价物 CreateProcessW，不经过 cmd.exe / shell。
// 不能使用 _popen：它会经过 cmd.exe，即使给参数加引号也会解释
// & | < > ^ % 等元字符，用户提供的 zip 路径可被构造成命令注入。
// 参数按 Windows C 运行时规则逐个加引号，lpApplicationName 直接给绝对路径。
std::wstring winUtf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(),
                                      static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                        out.data(), n);
    return out;
}


std::wstring quoteWinArgW(const std::wstring& a) {
    std::wstring out;
    out.push_back(L'"');
    size_t backslashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') {
            ++backslashes;
        } else if (c == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
            backslashes = 0;
        } else {
            out.append(backslashes, L'\\');
            backslashes = 0;
            out.push_back(c);
        }
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

bool isRegularWinFile(const std::wstring& path) {
    if (path.empty()) return false;
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES &&
           (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring stripExtensionLower(std::wstring path) {
    const size_t slash = path.find_last_of(L"\\/");
    const size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos ||
        (slash != std::wstring::npos && dot < slash)) {
        return {};
    }
    std::wstring ext = path.substr(dot);
    for (auto& c : ext) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return ext;
}

// 在 PATH 中解析可执行文件的完整路径；不启动 shell。
bool resolveWinTool(const std::string& tool, std::wstring& out) {
    const std::wstring w = winUtf8ToWide(tool);
    if (w.empty()) return false;
    if (tool.find('/') != std::string::npos ||
        tool.find('\\') != std::string::npos) {
        if (!isRegularWinFile(w)) return false;
        wchar_t full[32768];
        const DWORD n = GetFullPathNameW(w.c_str(), 32768, full, nullptr);
        if (n > 0 && n < 32768) {
            out.assign(full, static_cast<size_t>(n));
            return true;
        }
        out = w;
        return true;
    }
    // 只接受 PE 可执行文件；.cmd/.bat 必须经 cmd.exe 执行，会重新引入
    // shell 注入面，因此不在这里支持。
    for (const wchar_t* ext : {static_cast<const wchar_t*>(nullptr), L".exe"}) {
        wchar_t buf[32768];
        const DWORD n = SearchPathW(nullptr, w.c_str(), ext, 32768, buf, nullptr);
        if (n == 0 || n >= 32768) continue;
        const std::wstring found(buf, static_cast<size_t>(n));
        if (!isRegularWinFile(found)) continue;
        const std::wstring found_ext = stripExtensionLower(found);
        if (found_ext != L".exe" && found_ext != L".com") continue;
        out = found;
        return true;
    }
    return false;
}

std::string runCommand(const std::vector<std::string>& argv, int& exit_code) {
    exit_code = -1;
    if (argv.empty()) return "";
    std::wstring exe_w;
    if (!resolveWinTool(argv[0], exe_w)) return "";

    // 命令行按 Windows C 运行时规则逐个参数加引号；lpApplicationName
    // 直接给绝对路径，不把命令交给 cmd.exe 解析。
    std::wstring cmdline;
    auto add_arg = [&cmdline](const std::wstring& a) {
        if (!cmdline.empty()) cmdline.push_back(L' ');
        cmdline += quoteWinArgW(a);
    };
    add_arg(exe_w);
    for (size_t i = 1; i < argv.size(); ++i)
        add_arg(winUtf8ToWide(argv[i]));

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE read_h = nullptr;
    HANDLE write_h = nullptr;
    if (!CreatePipe(&read_h, &write_h, &sa, 0)) return "";
    SetHandleInformation(read_h, HANDLE_FLAG_INHERIT, 0);

    HANDLE nul_h = CreateFileW(L"NUL", GENERIC_READ,
                               FILE_SHARE_READ | FILE_SHARE_WRITE,
                               &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = write_h;
    si.hStdError = write_h;
    si.hStdInput = (nul_h != INVALID_HANDLE_VALUE)
                       ? nul_h : GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutable_cmd(cmdline.begin(), cmdline.end());
    mutable_cmd.push_back(L'\0');
    const BOOL ok = CreateProcessW(exe_w.c_str(), mutable_cmd.data(),
                                   nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                                   nullptr, nullptr, &si, &pi);
    CloseHandle(write_h);
    if (nul_h != INVALID_HANDLE_VALUE) CloseHandle(nul_h);
    if (!ok) {
        CloseHandle(read_h);
        return "";
    }

    // 边读边等，避免子进程写满管道缓冲后与父进程互相等待。
    std::string out;
    std::array<char, 4096> buf{};
    DWORD n = 0;
    while (ReadFile(read_h, buf.data(), static_cast<DWORD>(buf.size()),
                    &n, nullptr) && n > 0) {
        out.append(buf.data(), static_cast<size_t>(n));
    }
    CloseHandle(read_h);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    if (GetExitCodeProcess(pi.hProcess, &code)) {
        exit_code = static_cast<int>(code);
    }
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return out;
}
#else
std::string runCommand(const std::vector<std::string>& argv, int& exit_code) {
    exit_code = -1;
    if (argv.empty()) return "";

    int fds[2];
    if (pipe(fds) != 0) return "";

    pid_t pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        return "";
    }
    if (pid == 0) {
        // 子进程：stdin 接 /dev/null，stdout/stderr 合并到管道
        close(fds[0]);
        int devnull = open("/dev/null", O_RDONLY);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            close(devnull);
        }
        dup2(fds[1], STDOUT_FILENO);
        dup2(fds[1], STDERR_FILENO);
        close(fds[1]);

        std::vector<char*> cargv;
        cargv.reserve(argv.size() + 1);
        for (const auto& a : argv) cargv.push_back(const_cast<char*>(a.c_str()));
        cargv.push_back(nullptr);
        execvp(cargv[0], cargv.data());
        _exit(127);
    }

    close(fds[1]);
    std::string out;
    std::array<char, 4096> buf{};
    for (;;) {
        ssize_t n = read(fds[0], buf.data(), buf.size());
        if (n > 0) {
            out.append(buf.data(), static_cast<size_t>(n));
        } else if (n == 0) {
            break;
        } else if (errno != EINTR) {
            break;
        }
    }
    close(fds[0]);

    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return out;
}
#endif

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

// 在 PATH 中查找可执行文件，不启动 shell。
bool toolExists(const std::string& tool) {
    if (tool.empty()) return false;
#if defined(_WIN32)
    std::wstring resolved;
    return resolveWinTool(tool, resolved);
#else
    if (tool.find('/') != std::string::npos) {
        return access(tool.c_str(), X_OK) == 0;
    }
    const char* path_env = std::getenv("PATH");
    if (!path_env) return false;
    std::string paths(path_env);
    size_t start = 0;
    while (start <= paths.size()) {
        size_t end = paths.find(':', start);
        std::string dir = (end == std::string::npos)
            ? paths.substr(start) : paths.substr(start, end - start);
        if (dir.empty()) dir = ".";
        std::string full = dir + "/" + tool;
        struct stat st{};
        if (stat(full.c_str(), &st) == 0 && S_ISREG(st.st_mode) &&
            access(full.c_str(), X_OK) == 0) {
            return true;
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return false;
#endif
}

std::string g_unzip_tool;   // 缓存：探测一次就够

bool resolveUnzip(std::string& err) {
    if (!g_unzip_tool.empty()) return true;
    for (const char* cand : {"unzip", "busybox", "bsdtar", "7z"}) {
        if (toolExists(cand)) {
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
    // 不同实现的列举参数不同。
    //
    // **必须检查文件类型**：`unzip -Z1` / `bsdtar -tf` 只给名字，ZIP 里的
    // 符号链接条目（Unix 模式位 S_IFLNK）会以普通文件身份解出来变成
    // 链接，随后条目 `link/config.json` 就能借它把内容写到插件目录之外
    // （第 104 轮审阅指出）。改用带权限位的详细列表并检查每一行首字符，
    // 同时拒绝硬链接 / 设备等非常规条目。
    std::string listing;
    if (g_unzip_tool == "unzip") {
        // `-Z -l` 每行形如 `lrwxrwxrwx  2.0 unx       10 b- ... link`
        // 行首是 Unix 权限字符串；? 表示 MS-DOS 属性（普通文件/目录）。
        listing = runCommand({g_unzip_tool, "-Z", "-l", zip_path}, rc);
    } else if (g_unzip_tool == "busybox") {
        listing = runCommand({g_unzip_tool, "unzip", "-l", zip_path}, rc);
    } else if (g_unzip_tool == "bsdtar") {
        // `-tvf` 每行形如 `lrwxrwxrwx  0 ... link -> ../../outside`
        listing = runCommand({g_unzip_tool, "-tvf", zip_path}, rc);
    } else {
        listing = runCommand({g_unzip_tool, "l", "-slt", zip_path}, rc);
    }
    if (rc != 0) {
        err = "无法读取压缩包内容（文件损坏或不是有效 ZIP）";
        return false;
    }

    std::istringstream iss(listing);
    std::string line;
    bool has_library = false;
    bool parsed_any = false;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;

        std::string entry;
        char type = '?';
        if (g_unzip_tool == "unzip" || g_unzip_tool == "bsdtar") {
            // 行首权限串：首字符 l=符号链接 d=目录 -=普通文件 ?=DOS 属性
            // 跳过文件头/统计行（它们首字符不是这些）。
            if (line.size() < 10) continue;
            const char c0 = line[0];
            if (c0 != 'l' && c0 != 'd' && c0 != '-' && c0 != '?' &&
                c0 != 'h' && c0 != 'b' && c0 != 'c' && c0 != 'p') {
                continue;
            }
            // 找到这一行的路径列：unzip 的详细列表把权限串后的列对齐，
            // 文件名字段位于最后一个（或由 bsdtar 的 ` name -> target`）。
            type = c0;
            if (g_unzip_tool == "unzip") {
                // unzip -Z -l：`... stor 26-Dec-23 13:26 name`
                // 从行首跳过 8 个空白分隔字段，剩余部分即文件名。
                std::istringstream ls(line);
                std::string tok;
                int skipped = 0;
                std::streampos name_pos = 0;
                while (skipped < 8 && ls >> tok) {
                    name_pos = ls.tellg();
                    if (name_pos < 0) break;
                    ++skipped;
                }
                if (skipped >= 8) {
                    std::string rest;
                    std::getline(ls, rest);
                    while (!rest.empty() && rest.front() == ' ') rest.erase(rest.begin());
                    entry = rest;
                }
                if (entry.empty()) continue;
            } else {
                // bsdtar -tvf：`lrwxrwxrwx  0 0 0 0 Jan 1 00:00 name -> target`
                // 找到 ` -> ` 之前的部分，再从开头跳过 8 个字段。
                std::string name_part = line;
                const size_t arrow = name_part.find(" -> ");
                if (type == 'l') {
                    // 符号链接本身：无论指向哪里都拒绝
                    const std::string target = (arrow == std::string::npos)
                        ? std::string() : name_part.substr(arrow + 4);
                    const std::string link_name = (arrow == std::string::npos)
                        ? name_part : name_part.substr(0, arrow);
                    err = "压缩包内含有符号链接条目，已拒绝安装："
                          + link_name.substr(0, link_name.size() > 120 ? 120 : link_name.size())
                          + " -> " + target;
                    return false;
                }
                if (arrow != std::string::npos) name_part = name_part.substr(0, arrow);
                // 权限串 1 + 链接数/属主/属组/大小/月份/日期/时间 = 8 列之后
                std::istringstream ls(name_part);
                std::string tok;
                for (int i = 0; i < 8; ++i) {
                    if (!(ls >> tok)) break;
                }
                std::string rest;
                std::getline(ls, rest);
                while (!rest.empty() && rest.front() == ' ') rest.erase(rest.begin());
                entry = rest;
            }
            if (type == 'l' || type == 'h') {
                err = "压缩包内含有符号链接或硬链接条目，已拒绝安装：" + entry;
                return false;
            }
            if (type == 'b' || type == 'c' || type == 'p') {
                err = "压缩包内含有非常规文件条目，已拒绝安装：" + entry;
                return false;
            }
            // 目录条目也走下面的路径检查
            if (type == 'd' && !entry.empty() && entry.back() != '/') entry += '/';
        } else {
            // 7z -slt 输出：`Path = ...` / `Attributes = l...`
            if (line.rfind("Path = ", 0) == 0) {
                entry = line.substr(7);
            } else if (line.rfind("Attributes = ", 0) == 0) {
                const std::string attrs = line.substr(13);
                if (!attrs.empty() && (attrs[0] == 'l' || attrs[0] == 'L')) {
                    err = "压缩包内含有符号链接条目，已拒绝安装：" + entry;
                    return false;
                }
                continue;
            } else {
                continue;
            }
        }
        if (entry.empty()) continue;
        parsed_any = true;

        // Zip Slip 防护：绝对路径与上跳目录一律拒绝
        if (entry[0] == '/') {
            err = "压缩包内含有绝对路径条目，已拒绝安装：" + entry;
            return false;
        }
        if (entry.find("..") != std::string::npos) {
            err = "压缩包内含有路径穿越条目，已拒绝安装：" + entry;
            return false;
        }
        if (entry.find('\\') != std::string::npos) {
            err = "压缩包内含有可疑路径条目，已拒绝安装：" + entry;
            return false;
        }
#if defined(_WIN32)
        // Windows 上冒号可用于盘符绝对路径（C:/...）或 NTFS 数据流；
        // 不同解压工具对它的处理不一致，直接拒绝以防路径逃逸。
        if (entry.find(':') != std::string::npos) {
            err = "压缩包内含有可疑路径条目（盘符/冒号），已拒绝安装：" + entry;
            return false;
        }
#endif
        // 允许任何相对路径的 .js 入口（manifest.main 可指向 entry/main.js），
        // 不再只认根目录 main.js。真正加载时 JSPlugin 还会校验入口是
        // 插件目录内的相对路径。
        if (endsWith(entry, ".so") || endsWith(entry, ".dylib") || endsWith(entry, ".dll") ||
            endsWith(entry, "manifest.json") || endsWith(entry, ".js")) {
            has_library = true;
        }
    }
    if (!parsed_any) {
        err = "无法读取压缩包内容（文件损坏或不是有效 ZIP）";
        return false;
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
    std::error_code ec;
    const fs::path canonical_base = fs::weakly_canonical(base, ec);
    if (ec || canonical_base.empty()) return false;
    ec.clear();
    const fs::path canonical_target = fs::weakly_canonical(install_dir, ec);
    if (ec || canonical_target.empty()) return false;

    // **必须按路径组件判断，不能做字符串前缀比较。**
    // 旧实现 `canonical_target.rfind(canonical_base, 0) == 0` 会把
    // `.../plugins_evil` 当成 `.../plugins` 的子路径（第 104 轮审阅指出）。
    // fs::relative() 会正确处理路径边界与 `..`。
    ec.clear();
    const fs::path rel = fs::relative(canonical_target, canonical_base, ec);
    if (ec || rel.empty()) return false;
    // 目标必须严格位于 base 之下（base 自身、`..` 都拒绝）
    for (const auto& part : rel) {
        if (part == ".." || part == ".") return false;
    }
    if (canonical_target == canonical_base) return false;

    // 目标自身若是指向 base 之外的符号链接，weakly_canonical 已解析到真实
    // 路径，上面的组件检查会拒绝；这里再确认它不是 base 本身。
    std::error_code rc;
    fs::remove_all(canonical_target, rc);
    return !rc;
}

} // namespace muvik
