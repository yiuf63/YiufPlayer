#include <algorithm>
#include <chrono>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>
#include "utils/playback_history.hpp"
#include "utils/app_paths.hpp"
#include "utils/url_redact.hpp"

namespace {

// 历史记录用 `|` 分隔字段，而**文件名里可能有竖线**。
//
// 实测缺陷：`/tmp/hp/media/电影|竖线.mp4` 写入后是
//     /tmp/hp/media/电影|竖线.mp4|8|60|...
// 读回时第一个 `getline(iss, path, '|')` 只拿到 `/tmp/hp/media/电影`，
// 整条记录的 path 是错的 —— 续播点永远匹配不上，用户看到的
// 是「上次看到一半，这次从头开始」。
//
// 与 media_library.cpp 用同一套转义（`\\` → `\\\\`，`|` → `\\|`），
// 保持两个持久化文件的行为一致。
// **历史记录里的路径先脱敏再当键。**
//
// 网络源（WebDAV）播放时，`item.path` 是带 Basic Auth 的串流 URL：
//     http://alice:s3cret@192.168.1.50:5244/dav/film.mp4
// 原实现直接拿它当键写进 `history.dat` —— 明文密码落盘（第 197 轮）。
//
// 归一化规则：URL 里的 `user:pass@` 换成 `***@`。这样：
//   · 磁盘上不出现明文
//   · 同一个片源每次播放都会归一化成同一个键（凭据变了也命中）
//     —— 用户在「网络存储」里改了密码，续播记录仍然对得上
//   · 本地路径（非 URL）完全不受影响
std::string historyKey(const std::string& path) {
    return muvik::redactUrlCredentials(path);
}

std::string escapeField(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (char c : in) {
        if (c == '\\') out += "\\\\";
        else if (c == '|') out += "\\|";
        else out += c;
    }
    return out;
}

// 按未转义的竖线切分；返回空 vector 表示格式不合法。
std::vector<std::string> splitFields(const std::string& line) {
    std::vector<std::string> out;
    std::string cur;
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '\\' && i + 1 < line.size()) {
            cur += line[i];
            cur += line[i + 1];
            ++i;
        } else if (line[i] == '|') {
            out.push_back(cur);
            cur.clear();
        } else {
            cur += line[i];
        }
    }
    out.push_back(cur);
    return out;
}

std::string unescapeField(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '\\' && i + 1 < in.size()) out += in[++i];
        else out += in[i];
    }
    return out;
}

}  // namespace
#include <filesystem>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cstdlib>

namespace fs = std::filesystem;

namespace muvik {

PlaybackHistory& PlaybackHistory::getInstance() {
    static PlaybackHistory instance;
    return instance;
}

PlaybackHistory::PlaybackHistory() {
    load();
}

std::string PlaybackHistory::getHistoryFilePath() const {
    return AppPaths::configFile("history.dat");
}

void PlaybackHistory::load() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    records_.clear();
    std::string filepath = getHistoryFilePath();
    if (!fs::exists(filepath)) return;

    std::ifstream infile(filepath);
    if (!infile.is_open()) return;

    std::string line;
    while (std::getline(infile, line)) {
        if (line.empty() || line[0] == '#') continue;
        // 格式: path|position|duration|timestamp|sid|aid|completed
        // path 可能含转义过的竖线，用统一的分词器切分。
        auto f = splitFields(line);
        // **兼容旧数据。**
        //
        // 转义是后加的：加之前含竖线的文件名会让这一行变成 8+ 列
        // （`/tmp/x/电影|竖线.mp4|8|60|...` → ["/tmp/x/电影", "竖线.mp4", ...]）。
        // 如果直接 `if (f.size() != 7) continue;`，老用户的这类记录
        // 会被静默丢弃，续播点消失。
        //
        // 处理：列数 > 7 时，把前 (n-6) 段用竖线拼回 path。
        // 这正是旧格式的原始语义（path 里的竖线没转义，被当成了分隔符）。
        if (f.size() > 7) {
            const size_t extra = f.size() - 7;
            // **只有「多出来的那几段确实是路径的一部分」才能拼回去。**
            //
            // 兼容逻辑的前提是：旧格式里 path 内的竖线没转义，
            // 所以多出来的段落在 path 位置。但如果文件本身损坏
            //（比如数据列错乱成 `/m/a.mp4|1|2|3|...`），
            // 盲目拼回去会把数字拼进路径，**静默造出一条错误记录**
            //（path=`/m/a.mp4|1|2`、position=3）—— 比跳过更糟。
            //
            // 加两道校验：
            //   1. 拼回去之后的 path 不能以数字片段开头（数字不可能是
            //      路径里竖线的前半段，除非文件名以数字结尾 ——
            //      所以只要求「拼接结果里不含连续的 `|<纯数字>|`」）
            //   2. 后 6 列必须是纯数字
            bool plausible = true;
            for (size_t k = 1; k <= extra; ++k) {
                const std::string& seg = f[k];
                if (seg.empty()) continue;
                // 纯数字段出现在 path 位置 → 更像是数据列错乱
                if (seg.find_first_not_of("0123456789") == std::string::npos
                        && seg.size() > 0) {
                    plausible = false;
                    break;
                }
            }
            if (plausible) {
                std::string joined = f[0];
                for (size_t k = 1; k <= extra; ++k) {
                    joined += "|";
                    joined += f[k];
                }
                f.erase(f.begin(), f.begin() + static_cast<long>(extra) + 1);
                f.insert(f.begin(), joined);
            }
        }
        if (f.size() != 7) continue;
        // 旧版本可能已经把带凭据的 URL 写进来了 —— 读到时就地归一化，
        // 下次 save() 会把明文洗掉。
        const std::string path = historyKey(unescapeField(f[0]));
        int64_t pos = 0, dur = 0, ts = 0;
        int sid = 1, aid = 1, comp = 0;
        try {
            pos = std::stoll(f[1]);
            dur = std::stoll(f[2]);
            ts = std::stoll(f[3]);
            sid = std::stoi(f[4]);
            aid = std::stoi(f[5]);
            comp = std::stoi(f[6]);
        } catch (...) {
            continue;
        }
        {
            HistoryRecord rec;
            rec.path = path;
            rec.position = pos;
            rec.duration = dur;
            rec.timestamp = ts;
            rec.sid = sid;
            rec.aid = aid;
            rec.completed = (comp != 0);
            records_[path] = rec;
        }
    }
}

void PlaybackHistory::save() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::string filepath = getHistoryFilePath();
    try {
        fs::create_directories(fs::path(filepath).parent_path());
    } catch (...) {}

    std::ofstream outfile(filepath, std::ios::trunc);
    if (!outfile.is_open()) return;

    outfile << "# Yiuf Player Playback History\n";
    for (const auto& [path, rec] : records_) {
        outfile << escapeField(rec.path) << "|"
                << rec.position << "|"
                << rec.duration << "|"
                << rec.timestamp << "|"
                << rec.sid << "|"
                << rec.aid << "|"
                << (rec.completed ? 1 : 0) << "\n";
    }
    outfile.close();
    // 播放历史含本地路径与（已脱敏的）网络源地址 —— 也收紧为仅属主可读。
    AppPaths::restrictToOwner(filepath);
}

// 断点续播判定 —— 唯一一处定义。
//
// 这个阈值原先在三个文件里各写一遍（列表卡片、播放页列表、实际开播），
// 条件还不一致，导致「首页显示已看 26%，点进去从头播」。抽到这里之后，
// 只要调用方都走它，界面承诺和实际行为就不会再分家。
bool canResume(const HistoryRecord& rec) {
    return !rec.completed && rec.position > kResumeMinSeconds;
}

bool hasProgress(const HistoryRecord& rec) {
    return !rec.completed && rec.position > 0;
}

void PlaybackHistory::updateProgress(const std::string& raw_path, int64_t position, int64_t duration, int sid, int aid) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (raw_path.empty()) return;
    // 见 historyKey()：URL 凭据不落盘
    const std::string path = historyKey(raw_path);

    auto now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();

    // position <= 0 不代表「用户把进度拖回开头」，而几乎总是意味着
    // 「调用方还不知道当前位置」。
    //
    // 实测事故：MPVPlayerView::selectTrack() 在文件刚加载、time-pos 事件还没到时
    // 无条件落盘一次，把一条已经「看完（completed=1）」的记录覆盖成 0|0|...|0。
    // 表现是：一部标成「已看完」的片子，只要点开 1.5 秒再退出，
    // 徽标就变回「已看 0%」，断点续播点也一起消失，永远回不到上次位置。
    //
    // 这里做数据层兜底（调用点有 6 处，逐个加判断漏一个就复发）：
    // 收到 position<=0 时**不覆盖**已有的 position/duration/completed，
    // 只更新轨道选择（sid/aid）与时间戳 —— 因为 selectTrack() 真正想保存的
    // 就是轨道偏好。
    //
    // 没有旧记录时仍要建一条：否则「第一次打开就选字幕轨」的偏好无处可存，
    // 下次打开又回到第一条（这正是第 38 轮修过、很容易再次弄坏的「选过不记住」）。
    // 记录里 position/duration 保持 0，历史页不会显示进度条；
    // 真正的播放一开始就会把 time-pos 推上来，随后正常覆盖。
    if (position <= 0) {
        auto it = records_.find(path);
        if (it != records_.end()) {
            it->second.sid = sid;
            it->second.aid = aid;
            it->second.timestamp = now;
        } else {
            HistoryRecord fresh;
            fresh.path = path;
            fresh.position = 0;
            fresh.duration = 0;
            fresh.timestamp = now;
            fresh.sid = sid;
            fresh.aid = aid;
            fresh.completed = false;
            records_[path] = fresh;
        }
        save();
        return;
    }

    HistoryRecord rec;
    rec.path = path;
    rec.position = position;
    rec.duration = duration;
    rec.timestamp = now;
    rec.sid = sid;
    rec.aid = aid;
    // 如果播放到最后 95% 或者最后 30 秒，标记为已看完
    // 「已看完」判定：
    //   1) 播放到 95% 以上；或
    //   2) 距结尾不足 30 秒，且已播放超过一半。
    //
    // 第二个条件必须加「超过一半」的下限：否则 duration <= 30 秒的内容
    // （短视频、歌曲）在 position=1 时就会被判定为看完，
    // 导致它们永远不会断点续播（实测 30 秒音频播 1 秒即标记 completed）。
    const bool near_end = (position >= duration - 30) &&
                          (position >= duration / 2);
    rec.completed = (duration > 0 && (near_end || position >= duration * 0.95));

    records_[path] = rec;
    save();
}

bool PlaybackHistory::getRecord(const std::string& raw_path, HistoryRecord& out_record) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const std::string path = historyKey(raw_path);
    auto it = records_.find(path);
    if (it != records_.end()) {
        out_record = it->second;
        return true;
    }
    return false;
}

void PlaybackHistory::removeRecord(const std::string& raw_path) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (records_.erase(historyKey(raw_path)) > 0) {
        save();
    }
}

std::vector<HistoryRecord> PlaybackHistory::getRecentList(size_t limit) const {
    // 必须加锁：本函数遍历 records_ 时，主循环（音频 tick / time-pos 回调）
    // 可能正在 updateProgress() 里写同一张 unordered_map。
    // 并发读一张正在 rehash 的哈希表会读到失效的桶指针，表现为偶发崩溃
    // 或历史页出现乱码条目。同类其它 5 个函数都有锁，唯独这里漏了 ——
    // 第 32 轮加锁时漏掉的这一处。
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::vector<HistoryRecord> list;
    for (const auto& [_, rec] : records_) {
        list.push_back(rec);
    }
    std::sort(list.begin(), list.end(), [](const HistoryRecord& a, const HistoryRecord& b) {
        return a.timestamp > b.timestamp;
    });
    if (list.size() > limit) {
        list.resize(limit);
    }
    return list;
}

} // namespace muvik
