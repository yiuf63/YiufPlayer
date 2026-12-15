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

    // ── 旧缓存升级（v2 无 first_indexed → v3 自动迁移）──
    //
    // 实测过的问题：只做内存兜底、不回写文件。塞一份 v2 缓存进去
    // 启动一次，文件仍是 v2 且第 7 列为空 —— 等于永远不升级，
    // 每次启动都要重新兜一次，而且用户看到的「最近添加」顺序
    // 在升级前后可能不一致。
    TEST_BEGIN("媒体库 / 旧缓存自动升级到 v3");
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
        const bool v3 = header.find("v3") != std::string::npos;
        CHECK_TRUE(v3, v3 ? "缓存版本已升到 v3" : "缓存未升级到 v3");
        CHECK_TRUE(cols.find("first_indexed") != std::string::npos,
                   "列头含 first_indexed");

        // 旧条目缺入库时间时回退成 mtime，而不是「现在」
        std::string line;
        bool saw_a = false;
        while (std::getline(in, line)) {
            if (line.empty() || line[0] == '#') continue;
            if (line.find("a.mp4") == std::string::npos) continue;
            saw_a = true;
            const bool ok_ep = line.find("|1546272000|1546272000") != std::string::npos;
            CHECK_TRUE(ok_ep, ok_ep ? "a.mp4 的 first_indexed 回退成 mtime"
                                    : "first_indexed 未回退成 mtime");
        }
        CHECK_TRUE(saw_a, "a.mp4 仍在缓存里");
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

    TEST_END();
    std::system("rm -rf /tmp/muvik_test_media /tmp/muvik_test_media2");
    return TEST_SUMMARY();
}
