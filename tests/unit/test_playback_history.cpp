// 单元测试：播放历史与「已看完」判定
// 回归保护：短内容曾被错误标记为已看完，导致永远无法续播。

#include "utils/playback_history.hpp"
#include "utils/url_redact.hpp"
#include "test_framework.hpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <thread>
#include <sys/stat.h>

using namespace muvik;

int main() {
    TEST_SUITE();
    setenv("XDG_CONFIG_HOME", "/tmp/muvik_test_history", 1);
    std::system("rm -rf /tmp/muvik_test_history");

    auto& h = PlaybackHistory::getInstance();

    TEST_BEGIN("播放历史 / 文件名含竖线");
    {
        // **回归保护：`|` 是字段分隔符，而文件名里可能有它。**
        //
        // 实测缺陷（第 103 轮）：`playback_history.cpp` 用
        // `getline(iss, path, '|')` 解析，文件名含竖线时 path 被截断，
        // 该条记录读不回来 —— 续播点丢失且无任何提示。
        //
        // 这里验证数据层往返：写入 → 重新从磁盘加载 → 记录仍在。
        const std::string tricky = "/m/电影|竖线 (2024).mp4";
        h.updateProgress(tricky, 42, 3600, 1, 1);

        // **直接检查落盘格式**，而不是只看「能不能读回」。
        //
        // 第一版只验 getRecord，结果去掉转义后测试仍然 PASS ——
        // 因为 `splitFields` 里有旧数据兼容（列数 > 7 时把前几段拼回
        // path），把未转义的行也能读回来。于是测试测的是兼容逻辑，
        // 不是转义本身（反向验证时才发现）。
        //
        // 正确判据：磁盘上的那一行必须含 `\|`（转义形式），
        // 且不能出现裸的 `|` 夹在路径中间。
        h.load();   // 触发一次落盘
        // getHistoryFilePath() 是私有的，用测试已知的固定路径
        std::ifstream inf("/tmp/muvik_test_history/yiufplayer/history.dat");
        std::string line, pipe_line;
        while (std::getline(inf, line)) {
            if (line.find("竖线") != std::string::npos) { pipe_line = line; break; }
        }
        CHECK_TRUE(!pipe_line.empty(), "磁盘上找到了该条记录");
        CHECK_TRUE(pipe_line.find("\\|") != std::string::npos,
                   "路径里的竖线已转义为 \\|");
        CHECK_TRUE(pipe_line.find("/m/电影\\|竖线") != std::string::npos,
                   "转义位置正确（在文件名内部，不是字段分隔处）");

        // 从磁盘重新加载后数据仍完整
        h.load();
        HistoryRecord rr;
        CHECK_TRUE(h.getRecord(tricky, rr), "含竖线的路径能读回记录");
        CHECK_EQ(rr.position, (int64_t)42, "位置未丢失");
        CHECK_EQ(rr.duration, (int64_t)3600, "时长未丢失");
    }

    TEST_BEGIN("播放历史 / 旧格式兼容不能误吞损坏行");
    {
        // 修复前的数据里，含竖线的路径是**未转义**的，整行会变成 8 列。
        // 兼容逻辑会把多出来的段拼回 path —— 但这条规则有个陷阱：
        // 如果文件本身损坏（数据列错乱成 `/m/a.mp4|1|2|3|...`），
        // 盲目拼回去会把数字拼进路径，**静默造出一条错误记录**
        // （path="/m/a.mp4|1|2"、position=3），比跳过更糟。
        //
        // 这里直接构造两种行，验证：
        //   · 正常旧格式（多出的段不是纯数字）→ 能读回
        //   · 损坏行（多出的段是纯数字）→ 跳过
        const std::string hf = "/tmp/muvik_test_history/yiufplayer/history.dat";
        std::filesystem::create_directories(
            "/tmp/muvik_test_history/yiufplayer");
        {
            std::ofstream f(hf);
            f << "# Yiuf Player Playback History\n";
            f << "/m/旧|竖线.mp4|12|20|100|1|1|0\n";   // 8 列，正常旧格式
            f << "/m/a.mp4|1|2|3|4|5|6|7|8\n";        // 9 列，数据错乱
        }
        h.load();
        HistoryRecord rr;
        CHECK_TRUE(h.getRecord("/m/旧|竖线.mp4", rr),
                   "正常旧格式（含竖线）能读回");
        CHECK_EQ(rr.position, (int64_t)12, "旧格式位置正确");
        CHECK_FALSE(h.getRecord("/m/a.mp4|1|2", rr),
                    "损坏行不会被拼成假路径");
    }

    TEST_BEGIN("播放历史 / 网络源凭据不落盘");
    {
        // **回归保护：history.dat 里不能出现明文密码。**（第 197 轮）
        //
        // WebDAV 的播放地址是 `http://alice:s3cret@host/dav/film.mp4`，
        // 原实现直接拿它当键写进 history.dat —— 明文密码落盘。
        // 这里验证：
        //   1. 落盘文件里没有 s3cret（已脱敏成 ***@）
        //   2. 用**带凭据的原 URL** 仍能查到记录（归一化一致）
        //   3. 用**脱敏后的 URL** 也能查到（跨会话读回时用的是脱敏键）
        const std::string url =
            "http://alice:s3cret@192.168.1.50:5244/dav/film.mp4";
        h.updateProgress(url, 300, 3600, 1, 1);

        // 直接读磁盘文件
        std::ifstream inf("/tmp/muvik_test_history/yiufplayer/history.dat");
        std::string all, line;
        while (std::getline(inf, line)) all += line + "\n";
        CHECK_TRUE(all.find("s3cret") == std::string::npos,
                   "history.dat 里没有明文密码");
        CHECK_TRUE(all.find("***@192.168.1.50:5244") != std::string::npos,
                   "凭据已脱敏为 ***@ 且主机路径保留");

        h.load();
        HistoryRecord rr;
        CHECK_TRUE(h.getRecord(url, rr), "带凭据的原 URL 仍能查到记录");
        CHECK_EQ(rr.position, (int64_t)300, "位置正确（原 URL）");
        CHECK_TRUE(h.getRecord(
                       "http://***@192.168.1.50:5244/dav/film.mp4", rr),
                   "脱敏后的 URL 也能查到");
        CHECK_EQ(rr.position, (int64_t)300, "位置正确（脱敏 URL）");

        // 同一台机器、同一路径换了密码 → 仍是同一条记录
        h.updateProgress(
            "http://alice:NEWPASS@192.168.1.50:5244/dav/film.mp4",
            400, 3600, 1, 1);
        CHECK_TRUE(h.getRecord(url, rr), "改密码后仍命中同一条");
        CHECK_EQ(rr.position, (int64_t)400, "进度已更新");

        // 本地路径不受影响
        h.updateProgress("/m/local.mp4", 55, 3600, 1, 1);
        CHECK_TRUE(h.getRecord("/m/local.mp4", rr), "本地路径照常记录");
        CHECK_EQ(rr.position, (int64_t)55, "本地路径位置正确");
    }

    TEST_BEGIN("URL 脱敏 / query 里的密钥也不留");
    {
        // **回归保护：query 里的 api_key / token / sign 同样不能落盘。**
        // （第 198 轮）
        //
        // WebDAV 是 `user:pass@`，而**插件直链**常把密钥放 query：
        //   `https://api.themoviedb.org/3/search?api_key=ABC123&query=x`
        //   `https://host/dl?sign=abc&token=xyz&file=a.mkv`
        // 只脱敏 authority 是漏的 —— 这些 URL 会被当 path 写进 history。
        struct T { const char* in; const char* want; };
        T cases[] = {
            {"https://api.themoviedb.org/3/search/multi?api_key=ABC123&query=x",
             "https://api.themoviedb.org/3/search/multi?api_key=***&query=x"},
            {"https://host/dl?sign=abc&token=xyz&file=a.mkv",
             "https://host/dl?sign=***&token=***&file=a.mkv"},
            {"https://host/dl?file=a.mkv", "https://host/dl?file=a.mkv"},
            {"http://u:p@host/x?api_key=k", "http://***@host/x?api_key=***"},
            {"https://host/x?api_key=k#frag", "https://host/x?api_key=***#frag"},
            {"http://host/a?access_token=t&x=1",
             "http://host/a?access_token=***&x=1"},
            {"/tmp/local.mp4", "/tmp/local.mp4"},
            {"https://host/path@file.mkv", "https://host/path@file.mkv"},
        };
        for (auto& c : cases) {
            std::string got = muvik::redactUrlCredentials(c.in);
            // what 必须是 const char*（CHECK_EQ 直接传给 reportPass）
            const std::string label = std::string("脱敏: ") + c.in;
            CHECK_EQ(got, std::string(c.want), label.c_str());
        }

        // 插件直链写进历史：磁盘不能有密钥
        const std::string plug_url =
            "https://api.example.com/play?token=TOPSECRET&id=42";
        h.updateProgress(plug_url, 200, 1800, 1, 1);
        std::ifstream inf("/tmp/muvik_test_history/yiufplayer/history.dat");
        std::string all, line;
        while (std::getline(inf, line)) all += line + "\n";
        CHECK_TRUE(all.find("TOPSECRET") == std::string::npos,
                   "history.dat 里没有 query 密钥");
        CHECK_TRUE(all.find("token=***") != std::string::npos,
                   "query 密钥已脱敏");
    }

    TEST_BEGIN("播放历史 / 历史文件权限收紧");
    {
        // 播放历史含本地路径与网络源地址，同样收为 0600（第 199 轮）。
        h.updateProgress("/m/perm-test.mp4", 30, 60, 1, 1);
        struct stat st{};
        const std::string f =
            "/tmp/muvik_test_history/yiufplayer/history.dat";
        CHECK_TRUE(::stat(f.c_str(), &st) == 0, "history.dat 存在");
        const bool owner_only = (st.st_mode & (S_IRWXG | S_IRWXO)) == 0;
        CHECK_TRUE(owner_only, "history.dat 仅属主可读写");
    }

    TEST_BEGIN("播放历史 / 基础读写");
    h.updateProgress("/m/a.mkv", 120, 3600, /*sid*/2, /*aid*/3);
    HistoryRecord r;
    CHECK_TRUE(h.getRecord("/m/a.mkv", r), "能读回记录");
    CHECK_EQ(r.position, (int64_t)120, "进度正确");
    CHECK_EQ(r.duration, (int64_t)3600, "时长正确");
    CHECK_EQ(r.sid, 2, "字幕轨持久化");
    CHECK_EQ(r.aid, 3, "音轨持久化");
    CHECK_FALSE(r.completed, "播 120/3600 秒不算看完");

    TEST_BEGIN("播放历史 / 已看完判定（回归）");
    // 短音频：30 秒，只播 1 秒。曾因 duration-30 <= 0 被误判为已看完
    h.updateProgress("/m/short.mp3", 1, 30);
    CHECK_TRUE(h.getRecord("/m/short.mp3", r), "短音频记录存在");
    CHECK_FALSE(r.completed, "30 秒音频播 1 秒【不】算看完");

    h.updateProgress("/m/short.mp3", 10, 30);
    CHECK_TRUE(h.getRecord("/m/short.mp3", r), "中段记录存在");
    CHECK_FALSE(r.completed, "30 秒音频播 10 秒不算看完");

    h.updateProgress("/m/short.mp3", 29, 30);
    CHECK_TRUE(h.getRecord("/m/short.mp3", r), "接近结尾记录存在");
    CHECK_TRUE(r.completed, "30 秒音频播 29 秒算看完");

    TEST_BEGIN("播放历史 / 长视频的结尾判定");
    h.updateProgress("/m/long.mkv", 3590, 3600);   // 距结尾 10 秒
    h.getRecord("/m/long.mkv", r);
    CHECK_TRUE(r.completed, "距结尾 10 秒算看完");

    h.updateProgress("/m/long.mkv", 1700, 3600);   // 约 47%
    h.getRecord("/m/long.mkv", r);
    CHECK_FALSE(r.completed, "播 47% 不算看完");

    h.updateProgress("/m/long.mkv", 3500, 3600);   // 97%
    h.getRecord("/m/long.mkv", r);
    CHECK_TRUE(r.completed, "播 97% 算看完");

    TEST_BEGIN("播放历史 / 边界");
    // 0/0 表示「没有有效进度」：不创建记录（或已有记录时保持原样），
    // 都不应被判成「已看完」。注意不能用 r.completed 断言 ——
    // getRecord 返回 false 时 r 还保留着上一条记录的旧值，
    // 必须先确认返回值再读字段。
    h.updateProgress("/m/zero.mkv", 0, 0);
    HistoryRecord zero_rec;
    if (h.getRecord("/m/zero.mkv", zero_rec)) {
        CHECK_FALSE(zero_rec.completed, "时长为 0 时不判为看完");
    } else {
        CHECK_TRUE(true, "时长为 0 时不创建记录");
    }

    h.updateProgress("", 100, 200);
    CHECK_FALSE(h.getRecord("", r), "空路径不记录");

    // ── 回归：0/0 落盘曾把「已看完」抹成从头开始 ────────────────────
    //
    // 实测事故：MPVPlayerView::selectTrack() 在文件刚加载、time-pos 事件
    // 还没到的时候无条件落盘，把 3|20|...|completed=1 覆盖成 0|0|...|0。
    // 用户看到的是「已看完的片子点开一下，徽标变回 0%，续播点丢失」。
    TEST_BEGIN("播放历史 / 0/0 不覆盖已有进度（回归）");
    h.updateProgress("/m/finished.mkv", 19, 20, /*sid*/1, /*aid*/1);
    h.getRecord("/m/finished.mkv", r);
    CHECK_TRUE(r.completed, "先标记为已看完");

    // 模拟「刚打开文件就自动选轨」：此时 position/duration 都还是 0
    h.updateProgress("/m/finished.mkv", 0, 0, /*sid*/2, /*aid*/3);
    h.getRecord("/m/finished.mkv", r);
    CHECK_TRUE(r.completed, "0/0 落盘后仍保持「已看完」");
    CHECK_EQ(r.position, (int64_t)19, "0/0 落盘不抹掉进度");
    CHECK_EQ(r.duration, (int64_t)20, "0/0 落盘不抹掉时长");
    CHECK_EQ(r.sid, 2, "但轨道选择仍然更新");
    CHECK_EQ(r.aid, 3, "音轨选择也仍然更新");

    // 未播放过的文件收到 0/0 时应当**建一条空进度记录**，只为存住轨道偏好。
    // 这一条必须存在，否则「第一次打开就选字幕轨」的偏好无处可写，
    // 下次打开又变回第一条（第 38 轮修过的「选过不记住」会复发）。
    TEST_BEGIN("播放历史 / 0/0 首次写入只记轨道、不记进度");
    h.updateProgress("/m/never-played.mkv", 0, 0, /*sid*/3, /*aid*/2);
    HistoryRecord np;
    CHECK_TRUE(h.getRecord("/m/never-played.mkv", np),
               "没有旧记录时 0/0 也要建条目（供轨道偏好落地）");
    if (h.getRecord("/m/never-played.mkv", np)) {
        CHECK_EQ(np.position, (int64_t)0, "进度保持 0");
        CHECK_EQ(np.duration, (int64_t)0, "时长保持 0");
        CHECK_FALSE(np.completed, "不会被误解为已看完");
        CHECK_EQ(np.sid, 3, "字幕轨偏好被记住");
        CHECK_EQ(np.aid, 2, "音轨偏好被记住");
    }

    TEST_BEGIN("播放历史 / 0/0 不抹掉续播点");
    h.updateProgress("/m/half.mkv", 600, 3600);
    h.updateProgress("/m/half.mkv", 0, 0);
    h.getRecord("/m/half.mkv", r);
    CHECK_EQ(r.position, (int64_t)600, "续播点保留");
    CHECK_FALSE(r.completed, "仍未看完");

    TEST_BEGIN("播放历史 / 正常进度仍可覆盖");
    h.updateProgress("/m/finished.mkv", 100, 3600, 1, 1);
    h.getRecord("/m/finished.mkv", r);
    CHECK_EQ(r.position, (int64_t)100, "带进度的写入正常覆盖");
    CHECK_FALSE(r.completed, "重看时 completed 被正确清掉");

    // ── 历史列表必须按时间倒序、且受 limit 限制 ──────────────
    //
    // 历史页（`renderRecentContent`）依赖这两点：最新播放的在最上面、
    // 只列前 30 条。此前 `getRecentList()` 没有任何单测覆盖
    // （只有历史页渲染被像素级检查了，排序错了看不出来）。
    //
    // 时间戳是**秒**级，所以两条记录之间必须真的隔 1 秒以上。
    TEST_BEGIN("播放历史 / 最近列表按时间倒序并受 limit 限制");
    {
        // 清掉前面用例留下的记录，免得干扰排序断言
        for (const auto& r : h.getRecentList(100)) h.removeRecord(r.path);
        h.updateProgress("/m/old.mp4", 10, 100, 1, 1);
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        h.updateProgress("/m/new.mp4", 20, 100, 1, 1);
        const auto list = h.getRecentList(20);
        CHECK_EQ(list.size(), (size_t)2, "两条都在");
        CHECK_EQ(list[0].path, std::string("/m/new.mp4"), "最新的排第一");
        CHECK_EQ(list[1].path, std::string("/m/old.mp4"), "旧的排第二");
        CHECK_TRUE(list[0].timestamp > list[1].timestamp, "时间戳确实更新");

        // limit 生效：只取 1 条
        const auto one = h.getRecentList(1);
        CHECK_EQ(one.size(), (size_t)1, "limit=1 只返回一条");
        CHECK_EQ(one[0].path, std::string("/m/new.mp4"), "limit 截断后仍是最新那条");
    }

    TEST_END();
    return TEST_SUMMARY();
}
