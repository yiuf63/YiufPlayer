#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include "model/media_library.hpp"
#include "utils/app_paths.hpp"
#include "utils/atomic_file.hpp"
#include "utils/scanner.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <algorithm>

namespace fs = std::filesystem;

namespace muvik {

namespace {

// 判断 child 是否位于 parent 目录之下（按路径组件，而非字符串前缀）。
// 旧实现 `item.path.rfind(path, 0) == 0` 在删除 `/a/b` 时会误删
// `/a/bc/...`（第 104 轮审阅指出）。
bool isPathInside(const std::string& child, const std::string& parent) {
    if (child.empty() || parent.empty()) return false;
    std::error_code ec;
    fs::path c = fs::weakly_canonical(fs::path(child), ec);
    if (ec || c.empty()) return false;
    ec.clear();
    fs::path p = fs::weakly_canonical(fs::path(parent), ec);
    if (ec || p.empty()) return false;
    ec.clear();
    fs::path rel = fs::relative(c, p, ec);
    if (ec || rel.empty()) return false;
    for (const auto& part : rel) {
        if (part == ".." || part == ".") return false;
    }
    return c != p;
}

} // namespace



namespace {

// 以 '|' 分隔字段写一行，规避路径中出现空格/中文的问题
// 竖线是字段分隔符，而**文件名里完全可能有竖线**
//（实测：`🎬 emoji & <tag> | pipe.mp4`）。
// 不转义的话：
//   1. 写入后列数变多
//   2. 读回时字段整体错位 —— name 变成下一列的值、size 变成 0
//   3. 再写回就把缓存彻底写坏
//
// 实测后果：第一次扫描 3 个视频正常；第二次启动读缓存后只剩 2 个，
// 含竖线那个被解析成 `path|u|0|v|139896|139896`（name 变成 "u"）。
//
// 转义规则：`\` → `\\`，`|` → `\|`。反斜杠必须先处理，
// 否则 `\|` 会被重复转义。
std::string escapePipeField(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (char c : in) {
        if (c == '\\') out += "\\\\";
        else if (c == '|') out += "\\|";
        else out += c;
    }
    return out;
}

std::string unescapePipeField(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '\\' && i + 1 < in.size()) {
            out += in[++i];      // 吃掉转义符，原样保留后一个字符
        } else {
            out += in[i];
        }
    }
    return out;
}

void writePipeLine(std::ostream& os, const std::vector<std::string>& fields) {
    for (size_t i = 0; i < fields.size(); ++i) {
        if (i) os << '|';
        os << escapePipeField(fields[i]);
    }
    os << '\n';
}

std::vector<std::string> splitPipe(const std::string& line) {
    // 按**未转义**的竖线切分
    std::vector<std::string> out;
    std::string cur;
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '\\' && i + 1 < line.size()) {
            cur += line[i];
            cur += line[i + 1];
            ++i;
        } else if (line[i] == '|') {
            out.push_back(unescapePipeField(cur));
            cur.clear();
        } else {
            cur += line[i];
        }
    }
    out.push_back(unescapePipeField(cur));
    return out;
}

int64_t nowSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

} // namespace

MediaLibrary& MediaLibrary::getInstance() {
    static MediaLibrary instance;
    return instance;
}

MediaLibrary::MediaLibrary() {
    load();
}

std::string MediaLibrary::librariesFilePath() const {
    return AppPaths::configFile("libraries.dat");
}

std::string MediaLibrary::cacheFilePath() const {
    return AppPaths::configFile("library_cache.dat");
}

// ---------------- 文件夹管理 ----------------

bool MediaLibrary::addFolder(const std::string& path, const std::string& display_name) {
    if (path.empty()) return false;

    std::error_code ec;
    fs::path p(path);
    // 规范化：去除尾部斜杠、解析相对路径，但不解析符号链接（避免破坏用户意图）
    fs::path normalized = fs::absolute(p, ec);
    if (ec) normalized = p;
    std::string key = normalized.lexically_normal().string();
    // 去掉末尾多余的 '/'
    while (key.size() > 1 && key.back() == '/') key.pop_back();

    if (!fs::exists(key, ec) || !fs::is_directory(key, ec)) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& f : folders_) {
        if (f.path == key) return false; // 已存在
    }

    MediaLibraryFolder folder;
    folder.path = key;
    folder.display_name = display_name.empty()
        ? normalized.lexically_normal().filename().string()
        : display_name;
    if (folder.display_name.empty()) folder.display_name = key;
    folder.recursive = true;
    folder.added_at = nowSeconds();
    folders_.push_back(folder);
    return true;
}

bool MediaLibrary::removeFolder(const std::string& path) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = std::remove_if(folders_.begin(), folders_.end(),
        [&](const MediaLibraryFolder& f) { return f.path == path; });
    if (it == folders_.end()) return false;
    folders_.erase(it, folders_.end());

    // 同时清掉来自该文件夹的缓存条目
    std::vector<MediaItem> kept;
    kept.reserve(items_.size());
    for (auto& item : items_) {
        if (!isPathInside(item.path, path)) {
            kept.push_back(std::move(item));
        } else {
            signatures_.erase(item.path);
        }
    }
    items_ = std::move(kept);
    return true;
}

bool MediaLibrary::setFolderScraperBinding(const std::string& path,
                                           const std::string& raw) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& f : folders_) {
        if (f.path == path) {
            f.scraper_binding_raw = raw;
            return true;
        }
    }
    return false;
}

std::vector<MediaLibraryFolder> MediaLibrary::getFolders() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return folders_;
}

bool MediaLibrary::hasFolder(const std::string& path) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& f : folders_) {
        if (f.path == path) return true;
    }
    return false;
}

// ---------------- 媒体条目 ----------------

std::vector<MediaItem> MediaLibrary::getItems() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return items_;
}

std::vector<MediaItem> MediaLibrary::getVideos() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<MediaItem> out;
    for (const auto& item : items_) {
        if (item.is_video()) out.push_back(item);
    }
    return out;
}

std::vector<MediaItem> MediaLibrary::getAudios() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<MediaItem> out;
    for (const auto& item : items_) {
        if (item.is_audio()) out.push_back(item);
    }
    return out;
}

std::vector<MediaItem> MediaLibrary::getRecent(size_t limit) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<MediaItem> out = items_;
    // 按「首次入库时间」倒序，而不是文件修改时间。
    //
    // 实测问题（fixture: recent-additions-independent-of-name-sort）：
    // 拷贝一部 2019 年的老片进来时 mtime 会被保留，于是它在
    // 「最近添加」里排到最后 —— 用户刚拷的片找不到了。
    // 旧缓存没有 first_indexed 时已在 load() 里回退成 modified 兜底。
    std::stable_sort(out.begin(), out.end(),
        [](const MediaItem& a, const MediaItem& b) {
            return a.first_indexed > b.first_indexed;
        });
    if (out.size() > limit) out.resize(limit);
    return out;
}

std::vector<MediaLibrary::Group> MediaLibrary::getGroups() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Group> groups;
    groups.reserve(folders_.size());
    for (const auto& f : folders_) {
        Group g;
        g.folder = f;
        groups.push_back(std::move(g));
    }

    // 归属判定用「最长前缀」：库允许添加嵌套文件夹（~/Videos 与
    // ~/Videos/新番），此时条目属于更近的那一层，否则同一条会在两张
    // 目录卡里各出现一次，两边的计数都是错的。
    for (const auto& item : items_) {
        size_t best = groups.size(), best_len = 0;
        for (size_t i = 0; i < groups.size(); ++i) {
            const std::string& p = groups[i].folder.path;
            if (item.path.size() <= p.size()) continue;
            if (item.path.compare(0, p.size(), p) != 0) continue;
            // 必须是路径边界，否则 /a/b 会把 /a/bc 也算进来
            const char sep = item.path[p.size()];
            const bool boundary = sep == '/' || sep == '\\' || p.back() == '/' || p.back() == '\\';
            if (!boundary) continue;
            if (p.size() >= best_len) {
                best = i;
                best_len = p.size();
            }
        }
        if (best == groups.size()) continue;  // 找不到归属：丢弃，不猜
        Group& g = groups[best];
        if (item.is_video()) g.videos.push_back(item);
        else if (item.is_audio()) g.audios.push_back(item);
    }
    return groups;
}

// ---------------- 扫描 ----------------

void MediaLibrary::clearCache() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        items_.clear();
        signatures_.clear();
    }
    // **必须落盘。**
    //
    // 实测缺陷（第 248 轮）：`clearCache()` 只清内存，没写回
    // `library_cache.dat`。用户点「清空扫描缓存」后如果不触发一次扫描
    // 就退出，下次启动 `load()` 会把旧缓存原样读回来 —— 删除失效。
    // 实测：清空后重启，视频条目又回来了（1 → 0 → 1）。
    //
    // 注意必须先释放锁再调 save()：save() 内部自己加锁，
    // 持锁调用会自死锁（见 AGENTS.md 陷阱 21）。
    save();
}

void MediaLibrary::scanFolder(const MediaLibraryFolder& folder,
                              std::vector<MediaItem>& out,
                              const ProgressCallback& on_progress,
                              int done, int total) {
    std::error_code ec;
    if (!fs::exists(folder.path, ec) || ec || !fs::is_directory(folder.path, ec) || ec) {
        if (on_progress) {
            try { on_progress(done + 1, total, folder.path); } catch (...) {}
        }
        return;
    }

    std::vector<MediaItem> found;
    std::function<void(const fs::path&, int)> collect =
        [&](const fs::path& dir, int depth) {
        if (depth > 12) return; // 防御性深度上限，避免异常目录树
        std::error_code it_ec;
        fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, it_ec);
        if (it_ec) return;
        fs::directory_iterator end;
        while (!it_ec && it != end) {
            if (cancel_flag_ && cancel_flag_->load()) return;
            try {
                const auto& entry = *it;
                const std::string name = entry.path().filename().string();
                if (!name.empty() && name[0] == '.') {
                    it.increment(it_ec);
                    continue; // 跳过隐藏文件
                }

                // **默认不跟随符号链接**：软链可能指向媒体库之外的目录，
                // 或形成环让扫描永远走不完。symlink_status 判断的是条目本身。
                std::error_code sym_ec;
                if (entry.is_symlink(sym_ec)) {
                    it.increment(it_ec);
                    continue;
                }

                std::error_code entry_ec;
                if (entry.is_directory(entry_ec)) {
                    if (folder.recursive) collect(entry.path(), depth + 1);
                    it.increment(it_ec);
                    continue;
                }
                if (!entry.is_regular_file(entry_ec)) {
                    it.increment(it_ec);
                    continue;
                }

                const std::string ext = entry.path().extension().string();
                const bool is_video = MediaScanner::isSupportedVideoFormat(ext);
                const bool is_audio = MediaScanner::isSupportedAudioFormat(ext);
                if (is_video || is_audio) {
                    MediaItem item;
                    item.name = name;
                    item.path = entry.path().string();
                    item.type = is_video ? MediaType::Video : MediaType::Audio;
                    item.extension = ext;
                    std::error_code size_ec;
                    item.size = static_cast<int64_t>(entry.file_size(size_ec));
                    if (size_ec) item.size = 0;
                    if (is_video) {
                        item.matched_subtitles = MediaScanner::findMatchingSubtitles(item.path);
                    }
                    found.push_back(std::move(item));
                }
            } catch (...) {
                // 防御任何单项读取异常
            }
            it.increment(it_ec);
        }
    };

    try {
        collect(fs::path(folder.path), 0);
    } catch (...) {}

    {
        // 增量判定：只把新增或发生变化的条目并入结果
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& item : found) {
            int64_t mtime = 0;
            std::error_code tec;
            auto ft = fs::last_write_time(item.path, tec);
            if (!tec) {
                try {
                    auto sctp = std::chrono::time_point_cast<std::chrono::seconds>(
                        ft - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
                    mtime = sctp.time_since_epoch().count();
                } catch (...) {
                    mtime = 0;
                }
            }
            signatures_[item.path] = {item.size, mtime};
            // 修改时间同时记进条目本身：「最近添加」要用它排序。
            // signatures_ 是增量扫描用的内部表，不对外暴露。
            item.modified = mtime;
            out.push_back(std::move(item));
        }
    }

    if (on_progress) {
        try {
            on_progress(done + 1, total, folder.path);
        } catch (...) {}
    }
}

void MediaLibrary::rebuild(const ProgressCallback& on_progress) {
    bool expected = false;
    if (!scanning_.compare_exchange_strong(expected, true)) {
        return; // 已有扫描在进行
    }

    if (cancel_flag_) cancel_flag_->store(false);

    struct ScanGuard {
        std::atomic<bool>& flag;
        ~ScanGuard() { flag.store(false); }
    } guard{scanning_};

    std::vector<MediaLibraryFolder> folders_snapshot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        folders_snapshot = folders_;
    }

    std::vector<MediaItem> collected;
    const int total = static_cast<int>(folders_snapshot.size());
    int done = 0;
    bool cancelled = false;
    try {
        for (const auto& folder : folders_snapshot) {
            if (cancel_flag_ && cancel_flag_->load()) {
                cancelled = true;
                break;
            }
            scanFolder(folder, collected, on_progress, done, total);
            ++done;
        }
        if (cancel_flag_ && cancel_flag_->load()) cancelled = true;

        // 按名称排序，媒体库展示更稳定
        std::sort(collected.begin(), collected.end(),
            [](const MediaItem& a, const MediaItem& b) { return a.name < b.name; });

        if (!cancelled) {
            std::lock_guard<std::mutex> lock(mutex_);

            // 保留「首次入库时间」：重建是整体替换 items_，如果不搬过来，
            // 每次重扫都会把 first_indexed 冲刷成 0 → 再补成 now()，
            // 「最近添加」就会退化成「最近扫描」。
            //
            // 按 path 建立旧索引；只对**本次确实扫描到的**路径搬运，
            // 已删除的文件自然被丢弃（它不在 collected 里）。
            std::unordered_map<std::string, int64_t> prev_added;
            prev_added.reserve(items_.size());
            for (const auto& it : items_) {
                if (it.first_indexed > 0) prev_added.emplace(it.path, it.first_indexed);
            }

            const int64_t now = static_cast<int64_t>(std::time(nullptr));
            for (auto& it : collected) {
                if (it.first_indexed > 0) continue;         // 扫描器已带回
                auto found = prev_added.find(it.path);
                it.first_indexed = (found != prev_added.end()) ? found->second : now;
            }

            items_ = std::move(collected);
        }
        if (cancelled && on_progress) {
            try { on_progress(done, total, ""); } catch (...) {}
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "[media] scan rebuild exception: %s\n", e.what());
    } catch (...) {
        std::fprintf(stderr, "[media] scan rebuild unknown exception\n");
    }

    save();
}

// ---------------- 持久化 ----------------

void MediaLibrary::load() {
    // 旧格式缓存（v2 及更早没有 first_indexed 列）读进来时只是内存兜底，
    // 不落盘的话下次启动还要再兜一次。读到旧格式就置位，末尾回写一次。
    bool needs_upgrade = false;

    // 1) 文件夹配置
    {
        std::ifstream infile(librariesFilePath());
        if (infile.is_open()) {
            std::string line;
            std::lock_guard<std::mutex> lock(mutex_);
            while (std::getline(infile, line)) {
                if (line.empty() || line[0] == '#') continue;
                auto f = splitPipe(line);
                if (f.size() < 4) continue;
                MediaLibraryFolder folder;
                folder.path = f[0];
                folder.display_name = f[1];
                folder.recursive = (f[2] != "0");
                try { folder.added_at = std::stoll(f[3]); } catch (...) { folder.added_at = 0; }
                // 第 5 列（可选）：目录级刮削策略。旧文件没有这一列，
                // 保持空串 = Inherit，行为与升级前完全一致。
                if (f.size() >= 5) folder.scraper_binding_raw = f[4];
                folders_.push_back(folder);
            }
        }
    }

#if defined(ANDROID)
    // Android 首次启动没有任何媒体文件夹，界面上「视频库」会是空的。
    // 用户不知道该去哪里「添加文件夹」（Android 没有桌面那种文件管理器习惯），
    // 所以自动把系统标准媒体目录加进来。
    //
    // 注意：这些路径在 Android 10+ 上受分区存储限制，
    // 能否真正读到取决于是否授予了 READ_MEDIA_* 权限
    // （见 MuvikActivity.requestMediaPermissions）。
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (folders_.empty()) {
            struct { const char* path; const char* name; } defaults[] = {
                {"/storage/emulated/0/Movies",    "视频"},
                {"/storage/emulated/0/Music",     "音乐"},
                {"/storage/emulated/0/DCIM",      "相机"},
                {"/storage/emulated/0/Download",  "下载"},
            };
            std::error_code ec;
            for (auto& d : defaults) {
                if (fs::is_directory(d.path, ec)) {
                    MediaLibraryFolder folder;
                    folder.path = d.path;
                    folder.display_name = d.name;
                    folder.recursive = true;
                    folder.added_at = (long long)std::time(nullptr);
                    folders_.push_back(folder);
                    // 注意：本文件被单元测试直接编译，不链接 borealis。
                    // 因此这里不能用 brls::Logger，只能走 stderr。
                    std::fprintf(stderr, "[media] Android 自动添加媒体目录: %s\n", d.path);
                }
            }
        }
    }
#endif

    // 2) 媒体缓存
    {
        std::ifstream infile(cacheFilePath());
        if (infile.is_open()) {
            std::string line;
            std::lock_guard<std::mutex> lock(mutex_);
            while (std::getline(infile, line)) {
                if (line.empty() || line[0] == '#') continue;
                auto f = splitPipe(line);
                // path|name|type|size|ext[|mtime]
                if (f.size() < 5) continue;
                MediaItem item;
                item.path = f[0];
                item.name = f[1];
                item.type = (f[2] == "v") ? MediaType::Video
                          : (f[2] == "a") ? MediaType::Audio
                                          : MediaType::Unknown;
                try { item.size = std::stoll(f[3]); } catch (...) { item.size = 0; }
                item.extension = f[4];
                // 旧缓存没有第 6 列：留 0，等下一次扫描补上。
                if (f.size() >= 6) {
                    try { item.modified = std::stoll(f[5]); } catch (...) { item.modified = 0; }
                }
                // v3 才有第 7 列 first_indexed。老缓存读到 0 时，
                // 回退到 modified —— 这比用「现在」更接近真相，
                // 也让升级后「最近添加」不至于整体乱序。
                if (f.size() >= 7) {
                    try { item.first_indexed = std::stoll(f[6]); } catch (...) { item.first_indexed = 0; }
                }
                if (item.first_indexed <= 0) {
                    item.first_indexed = item.modified;   // 旧缓存兜底
                    needs_upgrade = true;
                }
                // v4 才有外挂字幕列：第 8 列是数量，其后每列一条字幕路径。
                // 旧缓存（v3 及更早）没有这些列：读回时 matched_subtitles
                // 恒为空 —— 表现是「首次扫描列表有『含字幕』，重启后徽标
                // 消失」（实测真实 mkv+ass 复现）。这里对旧缓存从磁盘重算
                // 一次并回写，升级后无需重扫即可恢复。
                if (f.size() >= 8) {
                    int sub_count = 0;
                    try { sub_count = std::stoi(f[7]); } catch (...) { sub_count = 0; }
                    if (sub_count < 0) sub_count = 0;
                    const int available = static_cast<int>(f.size()) - 8;
                    for (int k = 0; k < sub_count && k < available; ++k) {
                        item.matched_subtitles.push_back(f[8 + k]);
                    }
                    if (available < sub_count) needs_upgrade = true;
                } else {
                    if (item.is_video()) {
                        item.matched_subtitles =
                            MediaScanner::findMatchingSubtitles(item.path);
                    }
                    needs_upgrade = true;
                }
                items_.push_back(std::move(item));
            }
        }
    }

    // 旧缓存只做了内存兜底，回写一次完成迁移。
    //
    // 为什么必须在 load() 里做：save() 原本只在 rebuild（扫描）和
    // 「添加目录」时被调用，纯启动永远不会回写 —— 实测一份 v2 缓存
    // 放进去、启动一次，文件仍是 v2 且第 7 列为空，等于永远不升级。
    //
    // 放在锁外：save() 内部自己加锁，这里再持锁会自死锁（同 AGENTS.md 陷阱 21）。
    if (needs_upgrade) save();
}

void MediaLibrary::save() const {
    AppPaths::ensureDir(AppPaths::configDir());

    // **先在锁内拍快照，再在锁外写盘**（第 104 轮审阅指出）。
    // 旧实现在持有 mutex_ 时写 libraries.dat 与 library_cache.dat：
    // 媒体条目多时写盘耗时明显，会阻塞后台扫描与 UI 的读取（getItems
    // 也要同一把锁）。配置是值拷贝，快照成本远小于磁盘 I/O。
    std::vector<MediaLibraryFolder> folders_snapshot;
    std::vector<MediaItem> items_snapshot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        folders_snapshot = folders_;
        items_snapshot = items_;
    }

    // 1) 文件夹配置（原子写入）
    {
        std::ostringstream out;
        out << "# Yiuf Player media libraries v1\n";
        out << "# path|display_name|recursive|added_at|scraper_binding\n";
        for (const auto& f : folders_snapshot) {
            writePipeLine(out, {f.path, f.display_name,
                                f.recursive ? "1" : "0",
                                std::to_string(f.added_at),
                                f.scraper_binding_raw});
        }
        atomicWriteFile(librariesFilePath(), out.str());
    }

    // 2) 媒体缓存（原子写入）
    {
        std::ostringstream cache;
        cache << "# Yiuf Player library cache v4\n";
        cache << "# path|name|type|size|ext|mtime|first_indexed|sub_count|sub_path...\n";
        for (const auto& item : items_snapshot) {
            const char* t = item.is_video() ? "v" : (item.is_audio() ? "a" : "u");
            std::vector<std::string> fields = {
                item.path, item.name, t,
                std::to_string(item.size), item.extension,
                std::to_string(item.modified),
                std::to_string(item.first_indexed),
                std::to_string(item.matched_subtitles.size())};
            for (const auto& sub : item.matched_subtitles) fields.push_back(sub);
            writePipeLine(cache, fields);
        }
        atomicWriteFile(cacheFilePath(), cache.str());
    }
}

} // namespace muvik
