// 单元测试：插件 ZIP 安装器
// 重点：路径穿越（Zip Slip）、越界卸载、回滚等安全边界。
// 测试会构造真实的恶意 ZIP 包，确认防护确实生效。

#include "plugin/plugin_installer.hpp"
#include "plugin/plugin_manager.hpp"
#include "utils/app_paths.hpp"
#include "test_framework.hpp"
#include <cstdlib>
#include <fstream>
#include <vector>
#include <filesystem>

using namespace muvik;
namespace fs = std::filesystem;

namespace {

// 用 python3 的 zipfile 造包，**不再依赖系统 zip 命令**。
//
// 为什么换：原来用 `zip -q ...`，而容器 / CI 的 ubuntu 镜像不装 zip，
// 于是 plugin_installer 测试整组失败，报「无法读取压缩包内容
// （文件损坏或不是有效 ZIP）」—— 看起来像安装器坏了，实际是
// 造包工具不存在。本项目别的测试已经在用 python3 造包（makeSlipZip），
// 这里统一过去。
bool makeGoodZip(const std::string& zip_path) {
    std::system("rm -rf /tmp/muvik_test_zip && mkdir -p /tmp/muvik_test_zip");
    std::string py =
        "import zipfile\n"
        "z = zipfile.ZipFile('" + zip_path + "', 'w')\n"
        "z.writestr('demo_plugin.dylib', 'fake dylib content')\n"
        "z.writestr('README.txt', 'plugin readme')\n"
        "z.close()\n";
    std::ofstream("/tmp/muvik_test_zip/mk_good.py") << py;
    return std::system("python3 /tmp/muvik_test_zip/mk_good.py") == 0;
}

// 用真实的已编译插件构造一个可加载的包（用于验证「扫描器会进入子目录」）
bool makeRealZip(const std::string& zip_path) {
    namespace fs = std::filesystem;
    // **不能硬编码开发者主目录。**
    //
    // 原来写死了 /Users/yiuf/.config/...，在 CI（以及任何别的机器）上
    // 这个文件不存在，函数直接返回 false，测试报「构造真实插件包失败」。
    // 改成按 XDG_CONFIG_HOME 与平台可能的扩展名去找。
    std::vector<std::string> cands;
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    std::string base = xdg ? std::string(xdg)
                           : (std::string(std::getenv("HOME") ? std::getenv("HOME") : "")
                              + "/.config");
#ifdef __APPLE__
    const char* ext = "dylib";
#else
    const char* ext = "so";
#endif
    cands.push_back(base + "/yiufplayer/plugins/demo_plugin." + ext);
    cands.push_back(base + "/muvik/plugins/demo_plugin." + ext);
    for (const auto& c : cands) {
        if (!fs::exists(c)) continue;
        std::system("rm -rf /tmp/muvik_test_zip/real && "
                    "mkdir -p /tmp/muvik_test_zip/real");
        std::error_code ec;
        fs::copy_file(c, "/tmp/muvik_test_zip/real/demo_plugin.dylib",
                      fs::copy_options::overwrite_existing, ec);
        if (ec) continue;
        std::string cmd = "cd /tmp/muvik_test_zip/real && zip -q " +
                          zip_path + " demo_plugin.dylib";
        return std::system(cmd.c_str()) == 0;
    }
    return false;
}

// 生成一个不含动态库的包（同样不依赖 zip 命令）
bool makeNoLibZip(const std::string& zip_path) {
    std::system("mkdir -p /tmp/muvik_test_zip");
    std::string py =
        "import zipfile\n"
        "z = zipfile.ZipFile('" + zip_path + "', 'w')\n"
        "z.writestr('note.txt', 'no library here')\n"
        "z.close()\n";
    std::ofstream("/tmp/muvik_test_zip/mk_nolib.py") << py;
    return std::system("python3 /tmp/muvik_test_zip/mk_nolib.py") == 0;
}

// 自定义入口（entry/main.js）的合法 JS 插件包：验证 ZIP 安装器不再
// 只认根目录 main.js。
bool makeCustomEntryZip(const std::string& zip_path) {
    std::system("mkdir -p /tmp/muvik_test_zip");
    std::string py =
        "import zipfile\n"
        "z = zipfile.ZipFile('" + zip_path + "', 'w')\n"
        "z.writestr('manifest.json', '{\"id\":\"com.test.zip-custom\",\"name\":\"Zip 自定义入口\",\"main\":\"entry/main.js\"}')\n"
        "z.writestr('entry/main.js', 'async function search(){return [];}\\n')\n"
        "z.close()\n";
    std::ofstream("/tmp/muvik_test_zip/mk_custom.py") << py;
    return std::system("python3 /tmp/muvik_test_zip/mk_custom.py") == 0;
}

// 生成一个含符号链接条目的恶意包：link -> /tmp/MUVIK_SYMLINK_OUTSIDE
// （以及 link 下的 config.json）。解压后通过链接写入可逃逸插件目录。
bool makeSymlinkZip(const std::string& zip_path) {
    std::system("mkdir -p /tmp/muvik_test_zip");
    std::string py =
        "import zipfile, stat\n"
        "z = zipfile.ZipFile('" + zip_path + "', 'w')\n"
        "z.writestr('ok.js', 'function search(){return [];}')\n"
        "info = zipfile.ZipInfo('link')\n"
        "info.create_system = 3\n"
        "# Unix 模式位：S_IFLNK | 0777\n"
        "info.external_attr = (stat.S_IFLNK | 0o777) << 16\n"
        "z.writestr(info, '/tmp/MUVIK_SYMLINK_OUTSIDE')\n"
        "z.writestr('link/config.json', '{}')\n"
        "z.close()\n";
    std::ofstream("/tmp/muvik_test_zip/mk_symlink.py") << py;
    return std::system("python3 /tmp/muvik_test_zip/mk_symlink.py") == 0;
}

// 生成一个带路径穿越条目的恶意包
bool makeSlipZip(const std::string& zip_path) {
    std::string py =
        "import zipfile\n"
        "z = zipfile.ZipFile('" + zip_path + "', 'w')\n"
        "z.writestr('ok.dylib', 'x')\n"
        "z.writestr('../../../tmp/MUVIK_PWNED.txt', 'malicious')\n"
        "z.close()\n";
    std::ofstream("/tmp/muvik_test_zip/mk.py") << py;
    return std::system("python3 /tmp/muvik_test_zip/mk.py") == 0;
}

} // namespace

int main() {
    TEST_SUITE();
    setenv("MUVIK_ENABLE_NATIVE_PLUGINS", "1", 1);
    setenv("XDG_CONFIG_HOME", "/tmp/muvik_test_installer", 1);
    std::system("rm -rf /tmp/muvik_test_installer /tmp/MUVIK_PWNED.txt "
                "/tmp/muvik_test_zip /tmp/good_plugin.zip /tmp/nolib.zip /tmp/slip.zip");

    // **先确认环境有解压工具。**
    //
    // 安装器依赖外部 unzip（或 busybox/bsdtar/7z）。容器和精简镜像常常
    // 一个都没有 —— 那种情况下所有安装断言都会失败，但它们测的是
    //「环境缺工具」而不是「安装器坏了」。与其报一堆假失败，不如
    // 明确跳过并说清缺什么。
    //
    // 注意：安装器本身已改成多候选探测（见 plugin_installer.cpp 的
    // resolveUnzip），所以只剩「真的一无所有」时才会走到这里。
    {
        bool have_tool = false;
        for (const char* t : {"unzip", "busybox", "bsdtar", "7z"}) {
            if (std::system((std::string("command -v ") + t + " >/dev/null 2>&1").c_str()) == 0) {
                have_tool = true;
                break;
            }
        }
        if (!have_tool) {
            printf("跳过整组：系统没有任何解压工具"
                   "（unzip / busybox / bsdtar / 7z）。\n"
                   "  这是环境缺失，不是安装器缺陷。\n"
                   "  Debian 系可装：sudo apt install unzip\n");
            printf("通过 0 失败 0（跳过）\n");
            return 0;
        }
    }

    CHECK_TRUE(makeGoodZip("/tmp/good_plugin.zip"), "构造正常插件包");
    CHECK_TRUE(makeNoLibZip("/tmp/nolib.zip"), "构造无动态库的包");
    CHECK_TRUE(makeSlipZip("/tmp/slip.zip"), "构造路径穿越的恶意包");
    CHECK_TRUE(makeSymlinkZip("/tmp/symlink_plugin.zip"),
               "构造含符号链接的恶意包");
    CHECK_TRUE(makeCustomEntryZip("/tmp/custom_entry_plugin.zip"),
               "构造自定义入口插件包");

    TEST_BEGIN("安装器 / 正常安装");
    auto good = PluginInstaller::installFromZip("/tmp/good_plugin.zip");
    CHECK_TRUE(good.ok, "合法插件包安装成功");
    CHECK_FALSE(good.install_dir.empty(), "返回安装目录");

    TEST_BEGIN("安装器 / Zip Slip 防护");
    auto slip = PluginInstaller::installFromZip("/tmp/slip.zip");
    CHECK_FALSE(slip.ok, "路径穿越包被拒绝");
    CHECK_CONTAINS(slip.message, std::string("穿越"), "错误信息指明路径穿越");
    CHECK_FALSE(fs::exists("/tmp/MUVIK_PWNED.txt"),
                "恶意文件未被写到插件目录之外");

    TEST_BEGIN("安装器 / ZIP 符号链接防护");
    {
        auto sym = PluginInstaller::installFromZip("/tmp/symlink_plugin.zip");
        CHECK_FALSE(sym.ok, "含符号链接条目的包被拒绝");
        CHECK_CONTAINS(sym.message, std::string("符号链接"),
                       "错误信息指明符号链接");
        CHECK_FALSE(fs::exists("/tmp/MUVIK_SYMLINK_OUTSIDE"),
                    "链接目标未被写入");
        CHECK_FALSE(fs::exists("/tmp/muvik_test_installer/yiufplayer/plugins/symlink_plugin"),
                    "拒绝后不遗留安装目录");
    }

    TEST_BEGIN("安装器 / 内容校验");
    {
        auto nolib = PluginInstaller::installFromZip("/tmp/nolib.zip");
        CHECK_FALSE(nolib.ok, "不含动态库的包被拒绝");
        CHECK_CONTAINS(nolib.message, std::string("动态库"), "错误信息指明缺少动态库");
    }
    {
        auto missing = PluginInstaller::installFromZip("/tmp/does_not_exist.zip");
        CHECK_FALSE(missing.ok, "不存在的文件被拒绝");
    }
    {
        auto wrongext = PluginInstaller::installFromZip("/tmp/good_plugin.zip.bak");
        CHECK_FALSE(wrongext.ok, "非 .zip 后缀被拒绝");
    }

    TEST_BEGIN("安装器 / 自定义入口 .js 插件包");
    {
        auto custom = PluginInstaller::installFromZip("/tmp/custom_entry_plugin.zip");
        CHECK_TRUE(custom.ok, "manifest.main 指向子目录入口的包可安装");
        if (custom.ok) {
            CHECK_TRUE(fs::exists(custom.install_dir + "/entry/main.js"),
                       "子目录入口脚本按相对路径解压");
            CHECK_TRUE(PluginInstaller::uninstall(custom.install_dir),
                       "自定义入口插件可卸载");
        }
    }

    TEST_BEGIN("安装器 / 重复安装");
    {
        auto dup = PluginInstaller::installFromZip("/tmp/good_plugin.zip");
        CHECK_FALSE(dup.ok, "同名插件不被覆盖");
        CHECK_CONTAINS(dup.message, std::string("同名"), "错误信息指明同名");
    }

    TEST_BEGIN("安装器 / 列表与卸载");
    {
        auto dirs = PluginInstaller::listInstalledDirs();
        CHECK_EQ(dirs.size(), (size_t)1, "列出 1 个已安装插件目录");
        if (!dirs.empty()) {
            CHECK_TRUE(PluginInstaller::uninstall(dirs[0]), "卸载成功");
            CHECK_TRUE(PluginInstaller::listInstalledDirs().empty(), "卸载后列表为空");
        }
    }

    TEST_BEGIN("安装器 / 卸载越界防护");
    CHECK_FALSE(PluginInstaller::uninstall("/tmp"), "拒绝卸载 /tmp");
    CHECK_FALSE(PluginInstaller::uninstall("/etc"), "拒绝卸载 /etc");
    CHECK_FALSE(PluginInstaller::uninstall(""), "拒绝空路径");
    {
        // 前缀绕过回归：plugins_evil 与 plugins 共享字符串前缀但不是子目录
        const std::string base = AppPaths::pluginsDir();
        const std::string evil = fs::path(base).parent_path().string() + "/plugins_evil";
        fs::create_directories(evil);
        { std::ofstream f(evil + "/marker.txt"); f << "keep"; }
        CHECK_FALSE(PluginInstaller::uninstall(evil),
                    "拒绝卸载 plugins_evil（非 plugins 子目录）");
        CHECK_TRUE(fs::exists(evil + "/marker.txt"),
                   "plugins_evil 未被误删");
        CHECK_FALSE(PluginInstaller::uninstall(base + "/../plugins_evil"),
                    "拒绝卸载 plugins/../plugins_evil");
        CHECK_FALSE(PluginInstaller::uninstall(base),
                    "拒绝卸载插件根目录本身");
        CHECK_FALSE(PluginInstaller::uninstall(base + "/."),
                    "拒绝卸载插件根目录的 . 变体");
        CHECK_TRUE(fs::exists(evil + "/marker.txt"),
                   "越界尝试后 plugins_evil 仍存在");
        fs::remove_all(evil);
    }

    TEST_BEGIN("安装器 / 子目录插件能被扫描加载（回归）");
    // 安装器把插件解压到 plugins/<包名>/ 子目录。
    // 扫描器曾只处理顶层文件，导致「从 ZIP 安装的插件永远不加载」。
    {
        // 把已有的散装插件临时移走，确保加载到的只可能来自本次安装
        const fs::path pdir = AppPaths::pluginsDir();
        std::error_code ec0;
        fs::create_directories(pdir, ec0);
        std::vector<std::pair<fs::path, fs::path>> stash;
        for (const auto& e : fs::directory_iterator(pdir, ec0)) {
            if (ec0) break;
            fs::path dst = fs::path("/tmp") / ("stash_" + e.path().filename().string());
            std::error_code ec;
            fs::rename(e.path(), dst, ec);
            if (!ec) stash.emplace_back(dst, e.path().filename());
        }

        // 必须用真实 dylib，否则 dlopen 会因「非 Mach-O」失败，
        // 那样测的是二进制有效性而非「扫描器是否进入子目录」。
        const bool have_real = makeRealZip("/tmp/real_plugin.zip");
        if (!have_real) {
            printf("跳过：找不到可用的真实插件用于构造测试包\n");
        } else {
        auto r = PluginInstaller::installFromZip("/tmp/real_plugin.zip");
        CHECK_TRUE(r.ok, "安装成功");
        if (r.ok) {
            auto& pm = PluginManager::getInstance();
            pm.unloadAll();
            size_t n = pm.loadAll();
            printf("plugins 目录清空后安装，加载到 %zu 个插件\n", n);
            CHECK_TRUE(n >= 1, "子目录中的插件被加载（回归：曾为 0）");
            pm.unloadAll();
            PluginInstaller::uninstall(r.install_dir);
        }
        }

        for (const auto& [src, name] : stash) {
            std::error_code ec;
            fs::rename(src, pdir / name, ec);
        }
    }

    TEST_END();
    std::system("rm -rf /tmp/muvik_test_zip /tmp/good_plugin.zip "
                "/tmp/nolib.zip /tmp/slip.zip /tmp/custom_entry_plugin.zip "
                "/tmp/symlink_plugin.zip /tmp/muvik_test_installer");
    return TEST_SUMMARY();
}
