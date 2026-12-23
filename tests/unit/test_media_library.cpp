// 单元测试：媒体库（文件夹管理、递归扫描、过滤、持久化）
// 用临时目录构造真实文件树，走真实扫描逻辑。

#include "model/media_library.hpp"
#include "utils/app_paths.hpp"
#include "test_framework.hpp"
#include <cstdlib>
#include <fstream>
#include <filesystem>

using namespace muvik;
namespace fs = std::filesystem;

namespace {

void writeFile(const std::string& path) {
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream out(path);
    out << "dummy";
}

} // namespace

int main() {
    TEST_SUITE();
    setenv("XDG_CONFIG_HOME", "/tmp/muvik_test_library", 1);
    std::system("rm -rf /tmp/muvik_test_library /tmp/muvik_test_media");

    // 构造测试文件树
    const std::string root = "/tmp/muvik_test_media";
    writeFile(root + "/media/a.mp4");
    writeFile(root + "/media/b.mkv");
    writeFile(root + "/media/anim.swf");          // SWF 格式支持
    writeFile(root + "/media/sub/c.avi");
    writeFile(root + "/media/sub/subsub/d.webm");
    writeFile(root + "/media/readme.txt");        // 非媒体，应被过滤
    writeFile(root + "/media/.hidden.mp4");       // 隐藏文件，应被过滤
    writeFile(root + "/media/a.srt");             // 外挂字幕
    writeFile(root + "/music/song1.flac");
    writeFile(root + "/music/song2.mp3");

    auto& lib = MediaLibrary::getInstance();

    TEST_BEGIN("媒体库 / 文件夹路径含竖线");
    {
        // **`|` 是 libraries.dat 的字段分隔符，而文件夹路径里可能有它。**
        //
        // 实测缺陷（第 102 轮）：不转义时该行的列数变多，
        // 读回时字段整体错位 —— 媒体库名字变成路径的一部分、
        // 类型变成别的值，最终该库的条目全部消失。
        //
        // 这里验证写入 → 读出 的往返：路径原样保留。
        const std::string dir = "/tmp/muvik_test_media/有|竖线 的目录";
        std::filesystem::create_directories(dir);
        {
            std::ofstream f("/tmp/muvik_test_media/libraries_pipe.dat");
            f << "# Yiuf Player media libraries v1\n";
        }
        auto& libp = MediaLibrary::getInstance();
        libp.addFolder(dir, "竖线库");
        libp.save();
        libp.load();
        bool found = false;
        for (const auto& f : libp.getFolders()) {
            if (f.path == dir) { found = true; break; }
        }
        CHECK_TRUE(found, "含竖线的媒体库路径能原样读回");

        // **清理，避免污染后续用例。**
        // MediaLibrary 是单例，addFolder 会留在内存里，
        // 不清理会让后面的「文件夹数量」断言多出 2 个。
        libp.removeFolder(dir);
        libp.save();
    }

    TEST_BEGIN("媒体库 / 文件夹管理");
    CHECK_TRUE(lib.addFolder(root + "/media", "影视"), "添加 media 文件夹");
    CHECK_TRUE(lib.addFolder(root + "/music", "音乐"), "添加 music 文件夹");
    CHECK_FALSE(lib.addFolder(root + "/media"), "重复添加被拒绝");
    CHECK_FALSE(lib.addFolder("/tmp/definitely_not_exist_xyz"), "不存在的路径被拒绝");
    CHECK_EQ(lib.getFolders().size(), (size_t)2, "文件夹数量为 2");
    CHECK_TRUE(lib.hasFolder(root + "/media"), "hasFolder 正确");

    TEST_BEGIN("媒体库 / 递归扫描");
    lib.rebuild();
    auto videos = lib.getVideos();
    auto audios = lib.getAudios();
    CHECK_EQ(videos.size(), (size_t)5, "递归找到 5 个视频（含 SWF 与两层子目录）");
    CHECK_EQ(audios.size(), (size_t)2, "找到 2 个音频");

    bool has_swf = false;
    for (const auto& v : videos) {
        if (v.name == "anim.swf") has_swf = true;
    }
    CHECK_TRUE(has_swf, "SWF 文件成功作为视频媒体被索引");

    TEST_BEGIN("媒体库 / 过滤规则");
    bool has_txt = false, has_hidden = false, has_srt = false;
    for (const auto& item : lib.getItems()) {
        if (item.name.find("readme") != std::string::npos) has_txt = true;
        if (item.name.find(".hidden") != std::string::npos) has_hidden = true;
        if (item.name.find(".srt") != std::string::npos) has_srt = true;
    }
    CHECK_FALSE(has_txt, "非媒体文件被过滤");
    CHECK_FALSE(has_hidden, "隐藏文件被过滤");
    CHECK_FALSE(has_srt, "字幕文件不作为播放条目");

    TEST_BEGIN("媒体库 / 外挂字幕匹配");
    {
        bool matched = false;
        for (const auto& v : videos) {
            if (v.name == "a.mp4") matched = !v.matched_subtitles.empty();
        }
        CHECK_TRUE(matched, "a.mp4 匹配到同名外挂字幕 a.srt");
    }

    TEST_BEGIN("媒体库 / 持久化");
    lib.save();
    CHECK_TRUE(fs::exists(AppPaths::configFile("libraries.dat")) ||
               fs::exists("/tmp/muvik_test_library/yiufplayer/libraries.dat") ||
               fs::exists("/tmp/muvik_test_library/muvik/libraries.dat"),
               "libraries.dat 已生成");
    CHECK_TRUE(fs::exists(AppPaths::configFile("library_cache.dat")) ||
               fs::exists("/tmp/muvik_test_library/yiufplayer/library_cache.dat") ||
               fs::exists("/tmp/muvik_test_library/muvik/library_cache.dat"),
               "library_cache.dat 已生成");

    TEST_BEGIN("媒体库 / 移除文件夹");
    CHECK_TRUE(lib.removeFolder(root + "/media"), "移除 media");
    CHECK_EQ(lib.getVideos().size(), (size_t)0, "移除后视频清零");
    CHECK_EQ(lib.getAudios().size(), (size_t)2, "音乐不受影响");
    CHECK_FALSE(lib.removeFolder("/tmp/not_in_library"), "移除不存在的文件夹返回 false");

    // ── 旧缓存升级（v2 无 first_indexed / 无外挂字幕 → v4 自动迁移）──
    //
    // 实测过的问题：只做内存兜底、不回写文件。塞一份 v2 缓存进去
    // 启动一次，文件仍是 v2 且第 7 列为空 —— 等于永远不升级，
    // 每次启动都要重新兜一次，而且用户看到的「最近添加」顺序
    // 在升级前后可能不一致。
    TEST_BEGIN("媒体库 / 旧缓存自动升级到 v4");
    {
        const std::string cfgroot = "/tmp/muvik_test_library/yiufplayer";
        const std::string cache = cfgroot + "/library_cache.dat";
        const std::string libs  = cfgroot + "/libraries.dat";

        fs::create_directories(cfgroot);
        {
            std::ofstream lf(libs);
            lf << "# Muvik media libraries v1\n";
            lf << "/tmp/muvik_test_media/media|media|0|1700000000\n";
        }
        // 手工写一份 **v2** 缓存：6 列，没有 first_indexed
        {
            std::ofstream cf(cache);
            cf << "# Muvik library cache v2\n";
            cf << "# path|name|type|size|ext|mtime\n";
            cf << "/tmp/muvik_test_media/media/a.mp4|a.mp4|v|2|mp4|1546272000\n";
            cf << "/tmp/muvik_test_media/media/b.mp4|b.mp4|v|2|mp4|1704038400\n";
        }

        // 重新加载：应当读入旧格式并回写
        auto& lib2 = MediaLibrary::getInstance();
        lib2.load();

        std::ifstream in(cache);
        std::string header, cols;
        std::getline(in, header);
        std::getline(in, cols);
        const bool v4 = header.find("v4") != std::string::npos;
        CHECK_TRUE(v4, v4 ? "缓存版本已升到 v4" : "缓存未升级到 v4");
        CHECK_TRUE(cols.find("first_indexed") != std::string::npos,
                   "列头含 first_indexed");
        CHECK_TRUE(cols.find("sub_count") != std::string::npos,
                   "列头含外挂字幕列 sub_count");

        // 旧条目缺入库时间时回退成 mtime，而不是「现在」；
        // 旧缓存没有外挂字幕列，升级时从磁盘重算（a.mp4 同目录有 a.srt）。
        std::string line;
        bool saw_a = false;
        bool saw_b = false;
        while (std::getline(in, line)) {
            if (line.empty() || line[0] == '#') continue;
            if (line.find("a.mp4") != std::string::npos) {
                saw_a = true;
                const bool ok_ep = line.find("|1546272000|1546272000") != std::string::npos;
                CHECK_TRUE(ok_ep, ok_ep ? "a.mp4 的 first_indexed 回退成 mtime"
                                        : "first_indexed 未回退成 mtime");
                CHECK_TRUE(line.find("|1|") != std::string::npos &&
                           line.find("a.srt") != std::string::npos,
                           "旧缓存升级后重算并写入 a.mp4 的外挂字幕");
            } else if (line.find("b.mp4") != std::string::npos) {
                saw_b = true;
                CHECK_TRUE(line.find("|0") != std::string::npos,
                           "无字幕的 b.mp4 写入 sub_count=0");
            }
        }
        CHECK_TRUE(saw_a, "a.mp4 仍在缓存里");
        CHECK_TRUE(saw_b, "b.mp4 仍在缓存里");

        // 确认缓存行写入了完整的外挂字幕路径（供下次启动直接读回）
        {
            std::ifstream check(cache);
            std::string cl;
            bool has_sub_path = false;
            while (std::getline(check, cl)) {
                if (cl.find("a.mp4") != std::string::npos &&
                    cl.find("/tmp/muvik_test_media/media/a.srt") != std::string::npos) {
                    has_sub_path = true;
                }
            }
            CHECK_TRUE(has_sub_path, "v4 缓存行写入完整外挂字幕路径");
        }
    }

    TEST_BEGIN("媒体库 / v4 缓存往返保留外挂字幕（重启后含字幕徽标不丢）");
    {
        const std::string root4 = "/tmp/muvik_test_subcache";
        const std::string cfgroot = "/tmp/muvik_test_library/yiufplayer";
        fs::remove_all(root4);
        writeFile(root4 + "/film.mkv");
        writeFile(root4 + "/film.zh.ass");
        auto& lib4 = MediaLibrary::getInstance();
        for (const auto& f : lib4.getFolders()) lib4.removeFolder(f.path);
        lib4.clearCache();
        CHECK_TRUE(lib4.addFolder(root4, "字幕缓存"), "添加字幕测试目录");
        lib4.rebuild();
        auto vids = lib4.getVideos();
        CHECK_EQ(vids.size(), (size_t)1, "扫描到 1 个视频");
        bool matched_now = !vids.empty() && !vids[0].matched_subtitles.empty();
        CHECK_TRUE(matched_now, "首次扫描匹配到外挂字幕");
        lib4.save();

        // 读回原始缓存，确认写入了字幕路径
        {
            std::ifstream in(cfgroot + "/library_cache.dat");
            std::string line;
            bool found_sub = false;
            while (std::getline(in, line)) {
                if (line.find("/film.mkv|") != std::string::npos &&
                    line.find("film.zh.ass") != std::string::npos) {
                    found_sub = true;
                }
            }
            CHECK_TRUE(found_sub, "缓存文件包含外挂字幕路径");
        }

        // 模拟重启：清掉内存（removeFolder 不落盘），再 load 读缓存
        lib4.removeFolder(root4);
        CHECK_EQ(lib4.getVideos().size(), (size_t)0, "移除后内存为空");
        lib4.load();
        auto reloaded = lib4.getVideos();
        CHECK_EQ(reloaded.size(), (size_t)1, "从缓存读回 1 个视频");
        if (!reloaded.empty()) {
            CHECK_EQ(reloaded[0].matched_subtitles.size(), (size_t)1,
                     "重启后仍保留 1 条外挂字幕");
            bool path_ok = !reloaded[0].matched_subtitles.empty() &&
                           reloaded[0].matched_subtitles[0].find("film.zh.ass") !=
                               std::string::npos;
            CHECK_TRUE(path_ok, "重启后字幕路径完整");
        }
        lib4.removeFolder(root4);
        lib4.clearCache();
        lib4.save();
        fs::remove_all(root4);
    }

    // ── clearCache 必须落盘（第 248 轮）──
    //
    // 实测缺陷：`clearCache()` 只清内存 items_/signatures_，**没写回
    // library_cache.dat**。用户点「清空扫描缓存」后不触发扫描、直接退出，
    // 下次启动 load() 把旧缓存原样读回来 —— 清空等于没清。
    // 修复前实测：1 → 0 → 重启后 1；修复后：1 → 0 → 重启后 0。
    TEST_BEGIN("媒体库 / clearCache 落盘（重启后不再回来）");
    {
        const std::string cfgroot = "/tmp/muvik_test_library/yiufplayer";
        const std::string cache = cfgroot + "/library_cache.dat";
        const std::string libs  = cfgroot + "/libraries.dat";
        fs::remove_all("/tmp/muvik_test_media2");
        fs::create_directories("/tmp/muvik_test_media2");
        {
            std::ofstream f("/tmp/muvik_test_media2/film.mp4");
            f << "x";
        }
        fs::create_directories(cfgroot);
        {
            std::ofstream lf(libs);
            lf << "# Yiuf Player media libraries v1\n";
            lf << "/tmp/muvik_test_media2|cc库|1|1700000000|\n";
        }
        auto& lib3 = MediaLibrary::getInstance();
        // `load()` 是**追加**到现有 folders_ 的（不先清空）—— 前面用例
        // 加过的目录还在内存里，不清掉会扫出别的视频（实测 4 而不是 1）。
        for (const auto& f : lib3.getFolders()) lib3.removeFolder(f.path);
        lib3.load();
        lib3.rebuild([](int, int, const std::string&) {});
        CHECK_EQ(lib3.getVideos().size(), (size_t)1, "扫描后库里有 1 个视频");
        CHECK_TRUE(fs::exists(cache) &&
                   fs::file_size(cache) > 80, "缓存文件已写入条目");
        lib3.clearCache();
        CHECK_EQ(lib3.getVideos().size(), (size_t)0, "清空后内存里没有条目");
        // **关键：重新 load() 模拟重启。** 若 clearCache 没落盘，
        // 旧缓存会被读回来 —— 修复前正是 1。
        lib3.load();
        CHECK_EQ(lib3.getVideos().size(), (size_t)0,
                 "重启（重新 load）后缓存里也没有条目");
    }

    TEST_BEGIN("媒体库 / 路径边界删除（/a/b 不误删 /a/bc）");
    {
        // 旧实现用字符串前缀 `rfind(path, 0) == 0`，删除 /a/b 时会把
        // /a/bc 下的条目一并清掉（第 104 轮审阅指出）。
        const std::string a = "/tmp/muvik_test_boundary";
        fs::remove_all(a);
        writeFile(a + "/b/movie.mp4");
        writeFile(a + "/bc/movie.mp4");
        auto& lb = MediaLibrary::getInstance();
        for (const auto& f : lb.getFolders()) lb.removeFolder(f.path);
        lb.clearCache();
        CHECK_TRUE(lb.addFolder(a + "/b", "b"), "添加 /a/b");
        CHECK_TRUE(lb.addFolder(a + "/bc", "bc"), "添加 /a/bc");
        lb.rebuild();
        CHECK_EQ(lb.getVideos().size(), (size_t)2, "两个目录各扫到 1 个视频");
        CHECK_TRUE(lb.removeFolder(a + "/b"), "移除 /a/b");
        auto remaining = lb.getVideos();
        CHECK_EQ(remaining.size(), (size_t)1, "只移除 /a/b 的条目");
        bool kept_bc = false;
        for (const auto& v : remaining) {
            if (v.path.find("/bc/") != std::string::npos) kept_bc = true;
        }
        CHECK_TRUE(kept_bc, "/a/bc 下的条目未被误删");
        CHECK_TRUE(lb.removeFolder(a + "/bc"), "清理 /a/bc");
        lb.clearCache();
        lb.save();
        fs::remove_all(a);
    }

    TEST_BEGIN("媒体库 / 扫描不跟随符号链接");
    {
        const std::string root2 = "/tmp/muvik_test_symlink_scan";
        const std::string outside = "/tmp/muvik_test_symlink_outside";
        fs::remove_all(root2);
        fs::remove_all(outside);
        writeFile(root2 + "/normal.mp4");
        writeFile(outside + "/secret.mp4");
        fs::create_directories(root2);
        std::error_code sec;
        fs::create_directory_symlink(outside, root2 + "/linked_dir", sec);
        CHECK_FALSE(sec, "创建目录符号链接");
        fs::create_symlink(outside + "/secret.mp4", root2 + "/linked.mp4", sec);
        CHECK_FALSE(sec, "创建文件符号链接");

        auto& ls = MediaLibrary::getInstance();
        for (const auto& f : ls.getFolders()) ls.removeFolder(f.path);
        ls.clearCache();
        CHECK_TRUE(ls.addFolder(root2, "symlink"), "添加含符号链接的目录");
        ls.rebuild();
        auto items = ls.getVideos();
        CHECK_EQ(items.size(), (size_t)1, "只扫描普通文件（符号链接被跳过）");
        bool has_normal = false, leaked = false;
        for (const auto& v : items) {
            if (v.name == "normal.mp4") has_normal = true;
            if (v.path.find("linked") != std::string::npos ||
                v.path.find("secret") != std::string::npos) leaked = true;
        }
        CHECK_TRUE(has_normal, "普通文件被扫描到");
        CHECK_FALSE(leaked, "符号链接目录与文件均未被跟随");
        CHECK_TRUE(ls.removeFolder(root2), "清理扫描目录");
        ls.clearCache();
        ls.save();
        fs::remove_all(root2);
        fs::remove_all(outside);
    }

    TEST_BEGIN("媒体库 / 扫描可取消");
    {
        const std::string rc = "/tmp/muvik_test_cancel_scan";
        fs::remove_all(rc);
        writeFile(rc + "/one.mp4");
        writeFile(rc + "/two.mp4");
        auto& lc = MediaLibrary::getInstance();
        for (const auto& f : lc.getFolders()) lc.removeFolder(f.path);
        lc.clearCache();
        CHECK_TRUE(lc.addFolder(rc, "cancel"), "添加目录");
        // 先请求取消，再 rebuild：取消标志在 rebuild 开始时重置，
        // 所以这里改为在进度回调里取消，验证扫描能在处理文件夹间停下。
        bool started = false;
        lc.rebuild([&](int done, int total, const std::string&) {
            if (!started && total > 0) {
                started = true;
                lc.requestCancel();
            }
        });
        CHECK_TRUE(started, "进度回调被调用");
        CHECK_FALSE(lc.isScanning(), "取消后扫描标记已复位（不会卡在扫描中）");
        lc.removeFolder(rc);
        lc.clearCache();
        lc.save();
        fs::remove_all(rc);
    }

    TEST_END();
    std::system("rm -rf /tmp/muvik_test_media /tmp/muvik_test_media2 "
                "/tmp/muvik_test_boundary /tmp/muvik_test_symlink_scan "
                "/tmp/muvik_test_symlink_outside /tmp/muvik_test_cancel_scan");
    return TEST_SUMMARY();
}
