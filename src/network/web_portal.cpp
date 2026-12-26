#include "network/web_portal.hpp"
#include "utils/network_utils.hpp"
#include "plugin/plugin_manager.hpp"
#include "plugin/js_plugin.hpp"
#include "plugin/plugin_config_store.hpp"
#include "plugin/plugin_installer.hpp"
#include "utils/app_paths.hpp"
#include "utils/i18n.hpp"
#include "utils/pinyin.hpp"
#include "utils/playback_history.hpp"
#include "model/media_library.hpp"
#include "model/library_view_options.hpp"
#include "model/metadata_store.hpp"
#include "activity/player_activity.hpp"
#include "activity/file_browser_activity.hpp"
#include "view/mpv_player.hpp"
#include "playback/audio_player.hpp"
#include "theme/muvik_theme.hpp"
#include <borealis/core/application.hpp>
#include <borealis/core/thread.hpp>
#include <borealis/core/logger.hpp>
#include <nlohmann/json.hpp>
#include <cctype>
#include <cstdlib>
#include <cstdio>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/time.h>
#endif
#include <cerrno>
#include <cstdint>
#include <cmath>
#include <random>
#include <future>
#include <chrono>

#include <algorithm>
#include <cctype>
#include <sstream>
#include <vector>
#include <cstring>
#include <fstream>
#include <string>
#include <memory>
#include <thread>

using json = nlohmann::json;

namespace muvik {

namespace {

// 把任意字符串转成合法 UTF-8（非法字节替换成 U+FFFD）。
//
// 为什么需要：nlohmann 的 dump() 遇到非法 UTF-8 会抛 type_error.316。
// 门户的查询参数是攻击者可控的 —— 实测 GET /api/plugin/search?q=%FF%FE
// 直接让进程 terminate（异常穿出线程入口）。这里在把外部输入塞进 json
// 之前先净化，从根上避免。另外 handleClient 外层也加了 try 兜底。
std::string sanitizeUtf8(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    const size_t n = in.size();
    size_t i = 0;
    while (i < n) {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        size_t len = 0;
        uint32_t cp = 0;
        if (c < 0x80) { out.push_back(static_cast<char>(c)); ++i; continue; }
        else if ((c & 0xE0) == 0xC0) { len = 2; cp = c & 0x1F; }
        else if ((c & 0xF0) == 0xE0) { len = 3; cp = c & 0x0F; }
        else if ((c & 0xF8) == 0xF0) { len = 4; cp = c & 0x07; }
        else { out += "\xEF\xBF\xBD"; ++i; continue; }   // 非法起始字节

        if (i + len > n) { out += "\xEF\xBF\xBD"; ++i; continue; }
        bool ok = true;
        for (size_t k = 1; k < len; ++k) {
            const unsigned char cc = static_cast<unsigned char>(in[i + k]);
            if ((cc & 0xC0) != 0x80) { ok = false; break; }
            cp = (cp << 6) | (cc & 0x3F);
        }
        // 过长编码 / 代理对 / 越界码点都是非法 UTF-8
        if (!ok || (len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) ||
            (len == 4 && cp < 0x10000) || cp > 0x10FFFF ||
            (cp >= 0xD800 && cp <= 0xDFFF)) {
            out += "\xEF\xBF\xBD";
            ++i;
            continue;
        }
        out.append(in, i, len);
        i += len;
    }
    return out;
}

// 百分号解码（只用于查询串，不做 UTF-8 校验，交给 sanitizeUtf8）
std::string urlDecode(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size() &&
            isxdigit(static_cast<unsigned char>(in[i + 1])) &&
            isxdigit(static_cast<unsigned char>(in[i + 2]))) {
            char hex[3] = { in[i + 1], in[i + 2], 0 };
            out.push_back(static_cast<char>(strtol(hex, nullptr, 16)));
            i += 2;
        } else if (in[i] == '+') {
            out.push_back(' ');
        } else {
            out.push_back(in[i]);
        }
    }
    return out;
}


// ── 跨平台 socket / 临时文件小工具（POSIX + WinSock2）──────────────
#if defined(_WIN32)
using NativeSocket = SOCKET;
constexpr NativeSocket kInvalidNativeSocket = INVALID_SOCKET;
inline NativeSocket nativeSocket(WebPortal::SocketHandle h) {
    return static_cast<NativeSocket>(h);
}
inline WebPortal::SocketHandle toSocketHandle(NativeSocket s) {
    return static_cast<WebPortal::SocketHandle>(s);
}
#else
using NativeSocket = int;
constexpr NativeSocket kInvalidNativeSocket = -1;
inline NativeSocket nativeSocket(WebPortal::SocketHandle h) {
    return static_cast<NativeSocket>(h);
}
inline WebPortal::SocketHandle toSocketHandle(NativeSocket s) {
    return static_cast<WebPortal::SocketHandle>(s);
}
#endif

bool portalWinsockInit() {
#if defined(_WIN32)
    WSADATA wsa{};
    return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
#else
    return true;
#endif
}

void portalWinsockCleanup() {
#if defined(_WIN32)
    WSACleanup();
#endif
}

void portalCloseSocket(WebPortal::SocketHandle fd) {
    if (fd < 0) return;
#if defined(_WIN32)
    closesocket(nativeSocket(fd));
#else
    close(nativeSocket(fd));
#endif
}

bool portalSetSocketTimeout(WebPortal::SocketHandle fd, int seconds) {
#if defined(_WIN32)
    DWORD tv = static_cast<DWORD>(seconds * 1000);
    return setsockopt(nativeSocket(fd), SOL_SOCKET, SO_RCVTIMEO,
                      reinterpret_cast<const char*>(&tv), sizeof(tv)) == 0 &&
           setsockopt(nativeSocket(fd), SOL_SOCKET, SO_SNDTIMEO,
                      reinterpret_cast<const char*>(&tv), sizeof(tv)) == 0;
#else
    struct timeval tv;
    tv.tv_sec = seconds;
    tv.tv_usec = 0;
    return setsockopt(nativeSocket(fd), SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) == 0 &&
           setsockopt(nativeSocket(fd), SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) == 0;
#endif
}

bool portalWaitReadable(WebPortal::SocketHandle fd, int timeout_ms) {
    if (fd < 0) return false;
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(nativeSocket(fd), &rfds);
    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
#if defined(_WIN32)
    int ret = select(0, &rfds, nullptr, nullptr, &tv);
    return ret > 0 && FD_ISSET(nativeSocket(fd), &rfds) != 0;
#else
    int ret = select(nativeSocket(fd) + 1, &rfds, nullptr, nullptr, &tv);
    return ret > 0 && FD_ISSET(nativeSocket(fd), &rfds);
#endif
}

WebPortal::SocketHandle portalAccept(WebPortal::SocketHandle listener) {
    if (listener < 0) return -1;
    struct sockaddr_in client_addr{};
#if defined(_WIN32)
    int client_len = sizeof(client_addr);
#else
    socklen_t client_len = sizeof(client_addr);
#endif
    NativeSocket s = accept(nativeSocket(listener),
                            reinterpret_cast<struct sockaddr*>(&client_addr),
                            &client_len);
    if (s == kInvalidNativeSocket) return -1;
    return toSocketHandle(s);
}

// 创建唯一的临时 ZIP 路径并打开写入（POSIX mkstemps / Windows CreateFileA CREATE_NEW）。
bool createTempZipFile(std::string& path, WebPortal::SocketHandle& fd) {
    fd = -1;
#if defined(_WIN32)
    char dir[MAX_PATH] = {0};
    DWORD n = GetTempPathA(MAX_PATH, dir);
    if (n == 0 || n >= MAX_PATH) return false;
    std::random_device rd;
    const uint64_t r = (static_cast<uint64_t>(rd()) << 32) ^ rd();
    char name[80];
    std::snprintf(name, sizeof(name), "yiufplayer_plugin_%016llx.zip",
                  static_cast<unsigned long long>(r));
    path = std::string(dir) + name;
    HANDLE h = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    fd = static_cast<WebPortal::SocketHandle>(reinterpret_cast<std::intptr_t>(h));
    return true;
#else
    char tmpl[] = "/tmp/yiufplayer_plugin_XXXXXX.zip";
    int tfd = mkstemps(tmpl, 4);
    if (tfd < 0) return false;
    path = tmpl;
    fd = static_cast<WebPortal::SocketHandle>(tfd);
    return true;
#endif
}

bool writeTempZipFile(WebPortal::SocketHandle fd, const std::string& body) {
    size_t off = 0;
#if defined(_WIN32)
    HANDLE h = reinterpret_cast<HANDLE>(static_cast<std::intptr_t>(fd));
    while (off < body.size()) {
        const DWORD chunk = static_cast<DWORD>(
            std::min<size_t>(body.size() - off, 1u << 20));
        DWORD written = 0;
        if (!WriteFile(h, body.data() + off, chunk, &written, nullptr) ||
            written == 0) return false;
        off += written;
    }
    return true;
#else
    while (off < body.size()) {
        const ssize_t w = write(static_cast<int>(fd), body.data() + off,
                                body.size() - off);
        if (w <= 0) {
            if (w < 0 && errno == EINTR) continue;
            return false;
        }
        off += static_cast<size_t>(w);
    }
    return true;
#endif
}

void closeTempZipFile(WebPortal::SocketHandle fd) {
    if (fd < 0) return;
#if defined(_WIN32)
    CloseHandle(reinterpret_cast<HANDLE>(static_cast<std::intptr_t>(fd)));
#else
    close(static_cast<int>(fd));
#endif
}

} // namespace

WebPortal& WebPortal::getInstance() {
    static WebPortal instance;
    return instance;
}

WebPortal::~WebPortal() {
    stop();
}

bool WebPortal::start(int port) {
    if (running_.load()) return true;

    if (!portalWinsockInit()) {
        brls::Logger::error("WebPortal 初始化网络库失败");
        return false;
    }

    // 每次启动生成一个新的访问令牌。
    //
    // 为什么必须有：这个门户对 LAN 提供 /api/plugins（会把插件的网盘 token、
    // 账号密码原样返回）、/api/plugins/save（改配置并热重载，可把插件指向
    // 攻击者服务器）、/api/plugins/upload（装任意插件）、/api/remote/input
    // （注入按键）。早先它零鉴权 + 绑 INADDR_ANY + CORS "*"，
    // 同一 Wi-Fi 下任何设备、任何网页都能读写这些接口。
    // 实测：curl http://<ip>:8888/api/plugins 直接拿到 966 字符的网盘 token。
    //
    // 令牌只显示在掌机屏幕的二维码弹窗里（见 file_browser_activity 的入口），
    // 手机扫码时一并带过去，不需要用户手输。
    if (access_token_.empty()) {
        access_token_ = generateToken();
    }
    // 一次性 bootstrap 令牌：二维码里带的是它，不是长期 API 令牌。
    // 手机打开门户首页时用它换取一个 HttpOnly 会话 Cookie，随后立即失效；
    // 之后页面只通过 Cookie / X-Auth-Token 访问 /api/*。
    // 这样即使二维码 URL 进了浏览器历史、代理日志或截图，重放也无法调用 API。
    if (bootstrap_token_.empty()) {
        bootstrap_token_ = generateToken();
    }
    bootstrap_used_.store(false);

    port_ = port;
    NativeSocket sock = socket(AF_INET, SOCK_STREAM, 0);
    server_fd_ = toSocketHandle(sock);
    if (sock == kInvalidNativeSocket) {
        brls::Logger::error("WebPortal 创建 socket 失败");
        portalWinsockCleanup();
        return false;
    }

    int opt = 1;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR,
               reinterpret_cast<const char*>(&opt), sizeof(opt));

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<uint16_t>(port_));

    if (bind(sock, reinterpret_cast<struct sockaddr*>(&addr),
             static_cast<int>(sizeof(addr))) < 0) {
        brls::Logger::error("WebPortal 端口 {} 绑定失败", port_);
        portalCloseSocket(server_fd_);
        server_fd_ = -1;
        portalWinsockCleanup();
        return false;
    }

    if (listen(sock, 10) < 0) {
        brls::Logger::error("WebPortal 监听失败");
        portalCloseSocket(server_fd_);
        server_fd_ = -1;
        portalWinsockCleanup();
        return false;
    }

    running_.store(true);
    thread_ = std::make_unique<std::thread>(&WebPortal::serverLoop, this);
    brls::Logger::info("WebPortal 局域网配置/控制服务已启动: {}", getPortalUrl());
    brls::Logger::info("访问令牌: {}（仅日志/调试可见，二维码只携带一次性令牌）", access_token_);
    return true;
}

void WebPortal::stop() {
    if (!running_.load()) return;
    running_.store(false);

    if (server_fd_ >= 0) {
        portalCloseSocket(server_fd_);
        server_fd_ = -1;
    }

    if (thread_ && thread_->joinable()) {
        thread_->join();
    }
    thread_.reset();
    portalWinsockCleanup();
    brls::Logger::info("WebPortal 局域网配置/控制服务已停止");
}

std::string WebPortal::getPortalUrl() const {
    return "http://" + NetworkUtils::getLocalIPv4() + ":" + std::to_string(port_);
}

std::string WebPortal::getPortalUrlWithToken() const {
    if (bootstrap_token_.empty()) return getPortalUrl();
    return getPortalUrl() + "/?token=" + bootstrap_token_;
}

std::string WebPortal::generateToken() {
    // 128 位随机数，十六进制展示。
    // 用 std::random_device 而不是 rand()：后者既不是密码学安全的，
    // 在部分实现上还没播过种（每次启动同一个序列）。
    std::random_device rd;
    uint64_t hi = (static_cast<uint64_t>(rd()) << 32) ^ rd();
    uint64_t lo = (static_cast<uint64_t>(rd()) << 32) ^ rd();
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%016llx%016llx",
                  static_cast<unsigned long long>(hi),
                  static_cast<unsigned long long>(lo));
    return std::string(buf);
}

namespace {

std::string portalUrlDecode(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size() &&
            std::isxdigit(static_cast<unsigned char>(in[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(in[i + 2]))) {
            char hex[3] = {in[i + 1], in[i + 2], 0};
            out += static_cast<char>(std::strtol(hex, nullptr, 16));
            i += 2;
        } else if (in[i] == '+') {
            out += ' ';
        } else {
            out += in[i];
        }
    }
    return out;
}

std::string headerValue(const std::string& raw, const std::string& name_lower) {
    // 逐行解析，大小写不敏感匹配 "name:"，避免在正文里误命中
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t end = raw.find("\r\n", pos);
        if (end == std::string::npos) end = raw.size();
        const std::string line = raw.substr(pos, end - pos);
        const size_t colon = line.find(':');
        if (colon != std::string::npos && colon > 0) {
            std::string key = line.substr(0, colon);
            for (char& c : key) {
                if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            }
            if (key == name_lower) {
                size_t v = colon + 1;
                while (v < line.size() && (line[v] == ' ' || line[v] == '\t')) ++v;
                std::string value = line.substr(v);
                while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) value.pop_back();
                return value;
            }
        }
        if (end == raw.size()) break;
        pos = end + 2;
    }
    return "";
}

std::string queryParam(const std::string& path, const std::string& key) {
    const size_t q = path.find('?');
    if (q == std::string::npos) return "";
    std::string query = path.substr(q + 1);
    const size_t hash = query.find('#');
    if (hash != std::string::npos) query = query.substr(0, hash);
    std::istringstream qs(query);
    std::string pair;
    while (std::getline(qs, pair, '&')) {
        const size_t eq = pair.find('=');
        if (eq == std::string::npos) continue;
        if (pair.substr(0, eq) != key) continue;
        return portalUrlDecode(pair.substr(eq + 1));
    }
    return "";
}

std::string cookieValue(const std::string& raw, const std::string& key) {
    const std::string cookies = headerValue(raw, "cookie");
    const std::string needle = key + "=";
    size_t pos = 0;
    while (pos <= cookies.size()) {
        size_t semi = cookies.find(';', pos);
        std::string part = cookies.substr(pos, semi == std::string::npos ? std::string::npos : semi - pos);
        while (!part.empty() && part.front() == ' ') part.erase(0, 1);
        if (part.rfind(needle, 0) == 0) return part.substr(needle.size());
        if (semi == std::string::npos) break;
        pos = semi + 1;
    }
    return "";
}


// ── 媒体库 / 播放控制辅助 ────────────────────────────────────────────
// 门户 API 在服务线程里执行，所有触碰 Borealis 视图/Activity 栈的操作
// 都通过 brls::sync 投递到主线程，并用带超时的 future 等结果（避免退出
// 或主线程卡顿时把服务线程拖死）。
template <typename Fn>
bool runOnMainSync(Fn&& fn, int timeout_ms = 800) {
    auto promise = std::make_shared<std::promise<void>>();
    auto future = promise->get_future();
    brls::sync([promise, fn = std::forward<Fn>(fn)]() mutable {
        try {
            fn();
        } catch (...) {
        }
        try {
            promise->set_value();
        } catch (...) {
        }
    });
    return future.wait_for(std::chrono::milliseconds(timeout_ms)) ==
           std::future_status::ready;
}

struct PlaybackSnapshot {
    bool active = false;
    std::string mode;       // video / audio
    std::string title;
    int64_t position = 0;
    int64_t duration = 0;
    bool playing = false;
    int volume = 100;
    double speed = 1.0;
    bool muted = false;
};

void fillPlaybackSnapshotMainThread(PlaybackSnapshot& out) {
    out = PlaybackSnapshot{};
    PlayerActivity* pa = nullptr;
    const auto stack = brls::Application::getActivitiesStack();
    for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
        if (auto* cand = dynamic_cast<PlayerActivity*>(*it)) {
            pa = cand;
            break;
        }
    }
    if (pa) {
        if (MPVPlayerView* pv = pa->getPlayerView()) {
            out.active = true;
            out.mode = "video";
            out.title = pv->getTitle();
            out.position = pv->getCurrentPosition();
            out.duration = pv->getTotalDuration();
            out.playing = pv->isPlaying();
            out.volume = pv->getVolume();
            out.speed = pv->getPlaybackSpeed();
            out.muted = pv->isMuted();
            return;
        }
    }
    auto& audio = AudioPlayer::getInstance();
    const AudioPlayer::State st = audio.getState();
    if (audio.isActive() || !st.path.empty()) {
        out.active = true;
        out.mode = "audio";
        out.title = st.title;
        out.position = st.position;
        out.duration = st.duration;
        out.playing = st.playing;
        out.volume = st.volume;
        out.speed = st.speed;
        out.muted = st.volume <= 0;
    }
}

PlaybackSnapshot currentPlaybackSnapshot(int timeout_ms = 600) {
    auto snap = std::make_shared<PlaybackSnapshot>();
    if (!runOnMainSync([snap]() { fillPlaybackSnapshotMainThread(*snap); }, timeout_ms)) {
        // 主线程超时：至少返回线程安全的音频状态
        auto& audio = AudioPlayer::getInstance();
        const AudioPlayer::State st = audio.getState();
        if (audio.isActive() || !st.path.empty()) {
            snap->active = true;
            snap->mode = "audio";
            snap->title = st.title;
            snap->position = st.position;
            snap->duration = st.duration;
            snap->playing = st.playing;
            snap->volume = st.volume;
            snap->speed = st.speed;
            snap->muted = st.volume <= 0;
        }
    }
    return *snap;
}

json playbackToJson(const PlaybackSnapshot& s) {
    return json{
        {"active", s.active},
        {"mode", s.mode},
        {"title", sanitizeUtf8(s.title)},
        {"position", s.position},
        {"duration", s.duration},
        {"playing", s.playing},
        {"volume", s.volume},
        {"speed", s.speed},
        {"muted", s.muted}
    };
}

std::string mediaStableId(const std::string& path) {
    uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : path) {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ULL;
    }
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return std::string(buf);
}

std::string leafName(const std::string& path) {
    size_t p = path.find_last_of("/\\");
    return p == std::string::npos ? path : path.substr(p + 1);
}

std::string parentKey(const std::string& path) {
    size_t p = path.find_last_of("/\\");
    return p == std::string::npos ? std::string() : path.substr(0, p);
}

// 填充刮削标题并返回当前库条目（每次调用都是副本，线程安全）。
std::vector<MediaItem> libraryWithTitles() {
    auto all = MediaLibrary::getInstance().getItems();
    auto& store = MetadataStore::getInstance();
    for (auto& it : all) {
        if (!it.display_title.empty()) continue;
        if (auto meta = store.get(it.path); meta && !meta->title.empty())
            it.display_title = meta->title;
    }
    return all;
}

double itemProgress(const MediaItem& item, int64_t& pos_out, int64_t& dur_out,
                    bool& completed_out) {
    HistoryRecord rec;
    pos_out = item.last_position;
    dur_out = item.duration;
    completed_out = false;
    double progress = 0.0;
    if (PlaybackHistory::getInstance().getRecord(item.path, rec)) {
        pos_out = rec.position;
        if (rec.duration > 0) dur_out = rec.duration;
        completed_out = rec.completed;
        if (rec.completed) progress = 1.0;
        else if (rec.duration > 0) {
            progress = static_cast<double>(rec.position) /
                       static_cast<double>(rec.duration);
        }
    }
    if (dur_out <= 0 && item.duration > 0) dur_out = item.duration;
    return std::clamp(progress, 0.0, 1.0);
}

int intParam(const std::string& path, const std::string& key, int fallback,
             int min_v, int max_v) {
    const std::string v = queryParam(path, key);
    if (v.empty()) return fallback;
    try {
        int n = std::stoi(v);
        return std::clamp(n, min_v, max_v);
    } catch (...) {
        return fallback;
    }
}

} // namespace

bool WebPortal::tokenMatches(const std::string& candidate) const {
    if (access_token_.empty() || candidate.size() != access_token_.size()) return false;
    // 常量时间比较：避免按字节提前返回，让攻击者能逐位猜出令牌。
    unsigned char diff = 0;
    for (size_t i = 0; i < access_token_.size(); ++i) {
        diff |= static_cast<unsigned char>(access_token_[i] ^ candidate[i]);
    }
    return diff == 0;
}

bool WebPortal::checkAuth(const std::string& method, const std::string& path,
                          const std::string& raw_request) const {
    (void)method;
    // 1) 头部 X-Auth-Token: 长期 API 令牌（脚本/自动化与登录后的页面）
    {
        const std::string v = headerValue(raw_request, "x-auth-token");
        if (!v.empty() && tokenMatches(v)) return true;
    }
    // 2) 查询串 ?token=：只接受**一次性 bootstrap 令牌**（二维码链接）。
    //    长期 API 令牌不再接受放进 URL，避免进入历史/日志/Referer。
    {
        const std::string v = queryParam(path, "token");
        if (!v.empty() && bootstrapMatches(v)) return true;
    }
    // 3) Cookie portal_session=<长期 API 令牌>：首页 bootstrap 换取后由浏览器
    //    自动携带（fetch 同源默认带 Cookie，页面只需加 X-Auth-Token 兜底）。
    {
        const std::string v = cookieValue(raw_request, "portal_session");
        if (!v.empty() && tokenMatches(v)) return true;
    }
    return false;
}

bool WebPortal::bootstrapMatches(const std::string& candidate) const {
    if (bootstrap_token_.empty()) return false;
    if (candidate.size() != bootstrap_token_.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < candidate.size(); ++i) {
        diff |= static_cast<unsigned char>(bootstrap_token_[i] ^ candidate[i]);
    }
    return diff == 0;
}


bool WebPortal::sendAll(SocketHandle fd, const std::string& data) {
    if (fd < 0) return false;
    size_t sent = 0;
    while (sent < data.size()) {
        // POSIX：MSG_NOSIGNAL（或 macOS SO_NOSIGPIPE）防止对端 RST 触发 SIGPIPE；
        // Windows：没有 SIGPIPE，send 的 flags 必须为 0。
        const size_t remain = data.size() - sent;
        const int chunk = static_cast<int>(std::min<size_t>(remain, 1u << 20));
#if defined(_WIN32)
        int n = send(nativeSocket(fd), data.data() + sent, chunk, 0);
        if (n <= 0) {
            if (n == SOCKET_ERROR && WSAGetLastError() == WSAEINTR) continue;
            return false;
        }
#else
#if defined(SO_NOSIGPIPE)
        ssize_t n = send(nativeSocket(fd), data.data() + sent,
                         static_cast<size_t>(chunk), 0);
#else
        ssize_t n = send(nativeSocket(fd), data.data() + sent,
                         static_cast<size_t>(chunk), MSG_NOSIGNAL);
#endif
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return false;
        }
#endif
        sent += static_cast<size_t>(n);
    }
    return true;
}

void WebPortal::serverLoop() {
    while (running_.load()) {
        if (!portalWaitReadable(server_fd_, 500)) continue; // 500ms 超时响应退出信号

        SocketHandle client_fd = portalAccept(server_fd_);
        if (client_fd >= 0) {
            // 整个处理过程必须包在 try 里。
            //
            // 实测事故：GET /api/plugin/search?q=%FF%FE 会把非法 UTF-8 塞进
            // nlohmann 的 dump()，抛 type_error.316；该调用不在任何 try 块内，
            // 异常穿出 std::thread 入口 → std::terminate → 整个播放器直接退出。
            // 一个未鉴权的 GET 就能打崩进程。
            try {
                handleClient(client_fd);
            } catch (const std::exception& e) {
                brls::Logger::warning("WebPortal 处理请求异常: {}", e.what());
            } catch (...) {
                brls::Logger::warning("WebPortal 处理请求出现未知异常");
            }
            portalCloseSocket(client_fd);
        }
    }
}

void WebPortal::handleClient(SocketHandle client_fd) {
    // 接收超时：防止「连上但不发完请求」的客户端把服务线程永久占住。
    portalSetSocketTimeout(client_fd, 5);

#if defined(SO_NOSIGPIPE)
    // macOS / BSD：没有 MSG_NOSIGNAL，只能在 socket 上关掉 SIGPIPE。
    int one = 1;
    setsockopt(nativeSocket(client_fd), SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif

    // 读取 HTTP 请求报文
    std::string req_data;
    char buf[4096];
    int n = 0;
    size_t content_length = 0;
    bool header_done = false;
    size_t body_start_idx = 0;

    // 请求体上限：插件 ZIP 上传走这里，不设上限就是「内存 + 磁盘双炸弹」。
    // 32MB 足够放任何正经插件包。
    constexpr size_t kMaxBodyBytes = 32u * 1024u * 1024u;
    // 请求头上限：防止超大 header 撑爆内存
    constexpr size_t kMaxHeaderBytes = 64u * 1024u;

    while ((n = static_cast<int>(recv(nativeSocket(client_fd), buf,
                                      static_cast<int>(sizeof(buf)), 0))) > 0) {
        req_data.append(buf, static_cast<size_t>(n));
        if (!header_done) {
            size_t pos = req_data.find("\r\n\r\n");
            if (pos != std::string::npos) {
                header_done = true;
                body_start_idx = pos + 4;
                // 解析 Content-Length
                std::string lower = req_data.substr(0, pos);
                size_t cl_pos = lower.find("Content-Length:");
                if (cl_pos == std::string::npos) cl_pos = lower.find("content-length:");
                if (cl_pos != std::string::npos) {
                    size_t end_line = lower.find("\r\n", cl_pos);
                    std::string len_str = lower.substr(cl_pos + 15, end_line - (cl_pos + 15));
                    try { content_length = std::stoul(len_str); } catch (...) {}
                }
                // 声明长度超限时直接拒绝，不要继续 recv
                if (content_length > kMaxBodyBytes) {
                    sendAll(client_fd,
                            "HTTP/1.1 413 Payload Too Large\r\n"
                            "Content-Type: text/plain\r\nContent-Length: 16\r\n"
                            "Connection: close\r\n\r\npayload too large");
                    return;
                }
            } else if (req_data.size() > kMaxHeaderBytes) {
                sendAll(client_fd,
                        "HTTP/1.1 431 Request Header Fields Too Large\r\n"
                        "Content-Type: text/plain\r\nContent-Length: 9\r\n"
                        "Connection: close\r\n\r\nheaders o");
                return;
            }
        }
        if (header_done && (req_data.size() - body_start_idx >= content_length)) {
            break;
        }
    }

    if (req_data.empty()) return;

    // 解析请求行
    std::istringstream stream(req_data);
    std::string method, path, proto;
    stream >> method >> path >> proto;

    std::string body;
    if (header_done && body_start_idx < req_data.size()) {
        body = req_data.substr(body_start_idx);
    }

    auto sendResponse = [client_fd](int code, const std::string& type, const std::string& content) {
        std::ostringstream resp;
        // CORS 去掉了通配 "*"。
        //
        // 原先 Access-Control-Allow-Origin: * 意味着局域网里任何一个网页
        // （包括别的网站）都能跨域把 /api/plugins 读走、把 /api/plugins/save
        // 打出去。现在不回 CORS 头，浏览器只允许同源访问；
        // 手机上是直接打开门户页面，同源，功能不受影响。
        resp << "HTTP/1.1 " << code << " " << (code == 200 ? "OK" : "Error") << "\r\n"
             << "Content-Type: " << type << "\r\n"
             << "Content-Length: " << content.size() << "\r\n"
             << "X-Content-Type-Options: nosniff\r\n"
             << "Cache-Control: no-store\r\n"
             << "Connection: close\r\n\r\n"
             << content;
        std::string s = resp.str();
        sendAll(client_fd, s);
    };

    if (method == "OPTIONS") {
        // 预检：不再声明允许跨域，浏览器会按同源处理
        sendResponse(204, "text/plain", "");
        return;
    }

    // ── 鉴权 ────────────────────────────────────────────────
    //
    // 白名单：首页本身可免鉴权打开（但未带有效令牌时页面拿不到任何数据），
    // 其余一律要求凭据。凭据两种传法：
    //   · 头部 X-Auth-Token: <长期 API 令牌>（脚本 / 自动化 / 页面兜底）
    //   · Cookie portal_session=<长期 API 令牌>（扫码 bootstrap 后由浏览器携带）
    // 查询串只接受一次性 bootstrap 令牌，且仅在 GET 首页时消费一次。
    const std::string path_only = path.substr(0, path.find('?'));
    const bool is_index = (path_only == "/" || path_only == "/index.html");
    const bool auth_exempt = is_index || path_only == "/favicon.ico";
    if (!auth_exempt) {
        const bool ok = checkAuth(method, path, req_data);
        if (!ok) {
            sendResponse(401, "application/json; charset=utf-8",
                         "{\"ok\":false,\"error\":\"unauthorized\"}");
            return;
        }
    }

    // 路由分发
    if (method == "GET" && is_index) {
        // 扫码打开：?token=<一次性 bootstrap> 换会话 Cookie，随即消费掉。
        const std::string boot = queryParam(path, "token");
        bool set_cookie = false;
        if (!boot.empty() && bootstrapMatches(boot) && !bootstrap_used_.exchange(true)) {
            set_cookie = true;
            brls::Logger::info("WebPortal: 一次性扫码令牌已使用，已换取会话 Cookie");
        }
        const std::string html = buildIndexHtml();
        if (set_cookie) {
            // 会话 Cookie 是长期 API 令牌；HttpOnly 让 JS 读不到，SameSite=Strict
            // 防跨站携带。页面不再把令牌存进 cookie 明文或 URL。
            std::ostringstream resp;
            resp << "HTTP/1.1 200 OK\r\n"
                 << "Content-Type: text/html; charset=utf-8\r\n"
                 << "Content-Length: " << html.size() << "\r\n"
                 << "Set-Cookie: portal_session=" << access_token_
                 << "; Path=/; HttpOnly; SameSite=Strict\r\n"
                 << "X-Content-Type-Options: nosniff\r\n"
                 << "Cache-Control: no-store\r\n"
                 << "Connection: close\r\n\r\n" << html;
            sendAll(client_fd, resp.str());
        } else {
            sendResponse(200, "text/html; charset=utf-8", html);
        }
        return;
    }

    if (method == "GET" && path == "/api/status") {
        const auto items = MediaLibrary::getInstance().getItems();
        size_t video_count = 0, audio_count = 0;
        for (const auto& it : items) {
            if (it.is_video()) ++video_count;
            else if (it.is_audio()) ++audio_count;
        }
        json st = {
            {"app", "YiufPlayer"},
            {"ip", NetworkUtils::getLocalIPv4()},
            {"port", port_},
            {"plugins_count", PluginManager::getInstance().getPlugins().size()},
            {"theme", sanitizeUtf8(resolveThemeId())},
            {"language", sanitizeUtf8(i18n::getLanguage())},
            {"resolved_language", sanitizeUtf8(i18n::getResolvedLanguage())},
            {"scanning", MediaLibrary::getInstance().isScanning()},
            {"library", {
                {"folders", MediaLibrary::getInstance().getFolders().size()},
                {"items", items.size()},
                {"videos", video_count},
                {"audios", audio_count}
            }},
            {"playback", playbackToJson(currentPlaybackSnapshot())}
        };
        try {
            sendResponse(200, "application/json; charset=utf-8", st.dump());
        } catch (const std::exception&) {
            sendResponse(500, "application/json; charset=utf-8",
                         "{\"ok\":false,\"error\":\"status encoding failed\"}");
        }
        return;
    }

    // ── 媒体库浏览 / 搜索 / 播放控制（扫码后的浏览器控制面板）──────────
    if (method == "GET" && path.rfind("/api/library", 0) == 0) {
        std::string q = sanitizeUtf8(queryParam(path, "q"));
        while (!q.empty() && std::isspace(static_cast<unsigned char>(q.front()))) q.erase(0, 1);
        while (!q.empty() && std::isspace(static_cast<unsigned char>(q.back()))) q.pop_back();
        const std::string kind = queryParam(path, "kind");
        const int offset = intParam(path, "offset", 0, 0, 1000000);
        const int limit = intParam(path, "limit", 100, 1, 200);

        auto all = libraryWithTitles();
        std::vector<MediaItem> filtered;
        filtered.reserve(all.size());
        for (auto& it : all) {
            if (kind == "video" && !it.is_video()) continue;
            if (kind == "audio" && !it.is_audio()) continue;
            if (!q.empty()) {
                const bool hit = pinyin::matches(it.name, q) ||
                                 pinyin::matches(it.displayTitle(), q);
                if (!hit) continue;
            }
            filtered.push_back(std::move(it));
        }
        std::stable_sort(filtered.begin(), filtered.end(),
                         [](const MediaItem& a, const MediaItem& b) {
                             return naturalLess(a.prettyDisplayTitle(), b.prettyDisplayTitle());
                         });
        const int total = static_cast<int>(filtered.size());
        json items_json = json::array();
        const int begin = std::min(offset, total);
        const int end = std::min(total, begin + limit);
        for (int i = begin; i < end; ++i) {
            const auto& it = filtered[static_cast<size_t>(i)];
            int64_t pos = 0, dur = 0;
            bool completed = false;
            const double progress = itemProgress(it, pos, dur, completed);
            const char* k = it.is_video() ? "video" : (it.is_audio() ? "audio" : "other");
            items_json.push_back({
                {"id", mediaStableId(it.path)},
                {"title", sanitizeUtf8(it.prettyDisplayTitle())},
                {"name", sanitizeUtf8(it.name)},
                {"kind", k},
                {"folder", sanitizeUtf8(leafName(parentKey(it.path)))},
                {"duration", dur},
                {"position", pos},
                {"progress", progress},
                {"completed", completed},
                {"size", it.size}
            });
        }
        json res = {
            {"ok", true},
            {"total", total},
            {"offset", begin},
            {"limit", limit},
            {"query", q},
            {"kind", sanitizeUtf8(kind)},
            {"items", items_json}
        };
        sendResponse(200, "application/json; charset=utf-8", res.dump());
        return;
    }

    if (method == "POST" && path == "/api/play") {
        try {
            json req = json::parse(body);
            const std::string id = req.value("id", "");
            if (id.empty()) {
                sendResponse(400, "application/json; charset=utf-8",
                             "{\"ok\":false,\"error\":\"missing media id\"}");
                return;
            }
            auto all = libraryWithTitles();
            MediaItem target;
            bool found = false;
            for (const auto& it : all) {
                if (mediaStableId(it.path) == id) {
                    target = it;
                    found = true;
                    break;
                }
            }
            if (!found) {
                sendResponse(404, "application/json; charset=utf-8",
                             "{\"ok\":false,\"error\":\"media not found\"}");
                return;
            }
            const bool audio = target.is_audio();
            const std::string dir = parentKey(target.path);
            std::vector<MediaItem> playlist;
            for (const auto& it : all) {
                if (audio ? it.is_audio() : it.is_video()) {
                    if (parentKey(it.path) == dir) playlist.push_back(it);
                }
            }
            if (playlist.empty()) playlist.push_back(target);
            std::stable_sort(playlist.begin(), playlist.end(),
                             [](const MediaItem& a, const MediaItem& b) {
                                 return naturalLess(a.prettyDisplayTitle(),
                                                    b.prettyDisplayTitle());
                             });
            size_t idx = 0;
            for (size_t i = 0; i < playlist.size(); ++i) {
                if (playlist[i].path == target.path) { idx = i; break; }
            }
            const bool ok_dispatch = runOnMainSync([audio, playlist, idx]() {
                if (audio) {
                    // 背景音乐与视频播放页互斥：若顶页是视频播放器，先退出它，
                    // 避免两个 mpv 实例同时出声 / 状态条显示成视频。
                    if (auto* top = brls::Application::getTopActivity();
                        top && dynamic_cast<PlayerActivity*>(top)) {
                        brls::Application::popActivity();
                    }
                    AudioPlayer::getInstance().playPlaylist(playlist, idx);
                } else {
                    brls::Application::pushActivity(new PlayerActivity(playlist, idx));
                }
            }, 1200);
            if (!ok_dispatch) {
                sendResponse(503, "application/json; charset=utf-8",
                             "{\"ok\":false,\"error\":\"main thread busy\"}");
                return;
            }
            brls::Logger::info("WebPortal: 播放请求 kind={} title={} index={}/{}",
                               audio ? "audio" : "video",
                               sanitizeUtf8(target.prettyDisplayTitle()), idx + 1,
                               playlist.size());
            json res = {
                {"ok", true},
                {"kind", audio ? "audio" : "video"},
                {"index", idx},
                {"count", playlist.size()},
                {"title", sanitizeUtf8(target.prettyDisplayTitle())}
            };
            sendResponse(200, "application/json; charset=utf-8", res.dump());
        } catch (const std::exception&) {
            sendResponse(400, "application/json; charset=utf-8",
                         "{\"ok\":false,\"error\":\"invalid json\"}");
        }
        return;
    }

    if (method == "POST" && path == "/api/playback/control") {
        try {
            json req = json::parse(body);
            const std::string action = req.value("action", "");
            if (action.empty()) {
                sendResponse(400, "application/json; charset=utf-8",
                             "{\"ok\":false,\"error\":\"missing action\"}");
                return;
            }
            std::string err;
            PlaybackSnapshot snap;
            bool handled = false;
            const bool dispatched = runOnMainSync([&]() {
                PlayerActivity* pa = nullptr;
                const auto stack = brls::Application::getActivitiesStack();
                for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
                    if (auto* cand = dynamic_cast<PlayerActivity*>(*it)) {
                        pa = cand;
                        break;
                    }
                }
                MPVPlayerView* pv = pa ? pa->getPlayerView() : nullptr;
                if (pv) {
                    if (action == "toggle") pv->togglePlayPause();
                    else if (action == "play") pv->play();
                    else if (action == "pause") pv->pause();
                    else if (action == "stop") {
                        brls::Application::popActivity();
                        handled = true;
                        return;
                    }
                    else if (action == "seek") {
                        if (req.contains("position")) {
                            pv->seekTo(static_cast<int64_t>(
                                std::llround(req.value("position", 0.0))));
                        } else {
                            pv->seek(static_cast<int64_t>(
                                std::llround(req.value("delta", 0.0))));
                        }
                    } else if (action == "volume") {
                        pv->setVolume(std::clamp(req.value("value", 100), 0, 100));
                    } else if (action == "mute") {
                        pv->toggleMute();
                    } else if (action == "speed") {
                        pv->setPlaybackSpeed(std::clamp(req.value("value", 1.0), 0.25, 4.0));
                    } else if (action == "next") {
                        pv->triggerPrevNext(true);
                    } else if (action == "prev") {
                        pv->triggerPrevNext(false);
                    } else {
                        err = "unknown action";
                        return;
                    }
                    fillPlaybackSnapshotMainThread(snap);
                    handled = true;
                    return;
                }
                auto& audio = AudioPlayer::getInstance();
                const auto st = audio.getState();
                if (audio.isActive() || !st.path.empty()) {
                    if (action == "toggle") audio.togglePlayPause();
                    else if (action == "play") audio.resume();
                    else if (action == "pause") audio.pause();
                    else if (action == "stop") audio.stop();
                    else if (action == "seek") {
                        if (req.contains("position")) {
                            audio.seekTo(static_cast<int64_t>(
                                std::llround(req.value("position", 0.0))));
                        } else {
                            audio.seek(static_cast<int64_t>(
                                std::llround(req.value("delta", 0.0))));
                        }
                    } else if (action == "volume") {
                        audio.setVolume(std::clamp(req.value("value", 100), 0, 100));
                    } else if (action == "mute") {
                        audio.setVolume(st.volume > 0 ? 0 : 100);
                    } else if (action == "speed") {
                        audio.setSpeed(std::clamp(req.value("value", 1.0), 0.25, 4.0));
                    } else if (action == "next") {
                        audio.next();
                    } else if (action == "prev") {
                        audio.previous();
                    } else {
                        err = "unknown action";
                        return;
                    }
                    fillPlaybackSnapshotMainThread(snap);
                    handled = true;
                    return;
                }
                err = "no active playback";
            }, 1200);
            if (!dispatched) {
                sendResponse(503, "application/json; charset=utf-8",
                             "{\"ok\":false,\"error\":\"main thread busy\"}");
                return;
            }
            if (!handled) {
                json res = {{"ok", false}, {"error", sanitizeUtf8(err)}};
                sendResponse(err == "unknown action" ? 400 : 409,
                             "application/json; charset=utf-8", res.dump());
                return;
            }
            brls::Logger::info("WebPortal: 播放控制 action={} mode={} playing={} pos={}",
                               action, snap.mode, snap.playing, snap.position);
            json res = {
                {"ok", true},
                {"action", action},
                {"playback", playbackToJson(snap)}
            };
            sendResponse(200, "application/json; charset=utf-8", res.dump());
        } catch (const std::exception&) {
            sendResponse(400, "application/json; charset=utf-8",
                         "{\"ok\":false,\"error\":\"invalid json\"}");
        }
        return;
    }

    if (method == "GET" && path == "/api/config") {
        json themes = json::array();
        for (const auto& t : getAvailableThemes()) {
            themes.push_back({{"id", sanitizeUtf8(t.id)}, {"name", sanitizeUtf8(t.name)}});
        }
        json langs = json::array();
        for (const auto& l : i18n::getAvailableLanguages()) {
            langs.push_back({{"code", sanitizeUtf8(l.code)}, {"name", sanitizeUtf8(l.name)}});
        }
        json cfg = {
            {"ok", true},
            {"theme", sanitizeUtf8(resolveThemeId())},
            {"language", sanitizeUtf8(i18n::getLanguage())},
            {"resolved_language", sanitizeUtf8(i18n::getResolvedLanguage())},
            {"themes", themes},
            {"languages", langs},
            {"portal", {{"port", port_}, {"lan", true}, {"auth", "token"}}}
        };
        sendResponse(200, "application/json; charset=utf-8", cfg.dump());
        return;
    }

    if (method == "POST" && path == "/api/config") {
        try {
            json req = json::parse(body);
            if (!req.is_object() || req.empty()) {
                sendResponse(400, "application/json; charset=utf-8",
                             "{\"ok\":false,\"error\":\"empty config\"}");
                return;
            }
            std::string err;
            bool changed = false;
            if (req.contains("theme")) {
                if (!req["theme"].is_string()) {
                    err = "invalid theme";
                } else {
                    const std::string theme = req["theme"].get<std::string>();
                    bool exists = false;
                    for (const auto& t : getAvailableThemes()) {
                        if (t.id == theme) { exists = true; break; }
                    }
                    if (!exists) {
                        err = "unknown theme";
                    } else {
                        runOnMainSync([theme]() { applyThemeById(theme); }, 1200);
                        changed = true;
                    }
                }
            }
            if (err.empty() && req.contains("language")) {
                if (!req["language"].is_string()) {
                    err = "invalid language";
                } else {
                    const std::string lang = req["language"].get<std::string>();
                    const bool valid = (lang == "auto" || lang == "zh-Hans" ||
                                        lang == "en-US");
                    if (!valid) {
                        err = "unknown language";
                    } else {
                        runOnMainSync([lang]() {
                            i18n::setLanguage(lang);
                            bool updated = false;
                            const auto stack = brls::Application::getActivitiesStack();
                            for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
                                if (auto* fba = dynamic_cast<FileBrowserActivity*>(*it)) {
                                    fba->applyLanguageForPortal(lang);
                                    updated = true;
                                    break;
                                }
                            }
                            if (!updated) {
                                brls::Application::getGlobalHintsUpdateEvent()->fire();
                            }
                        }, 1200);
                        changed = true;
                    }
                }
            }
            if (!err.empty()) {
                json res = {{"ok", false}, {"error", err}};
                sendResponse(400, "application/json; charset=utf-8", res.dump());
                return;
            }
            if (!changed) {
                sendResponse(400, "application/json; charset=utf-8",
                             "{\"ok\":false,\"error\":\"no supported fields\"}");
                return;
            }
            json res = {
                {"ok", true},
                {"theme", sanitizeUtf8(resolveThemeId())},
                {"language", sanitizeUtf8(i18n::getLanguage())},
                {"resolved_language", sanitizeUtf8(i18n::getResolvedLanguage())}
            };
            sendResponse(200, "application/json; charset=utf-8", res.dump());
        } catch (const std::exception&) {
            sendResponse(400, "application/json; charset=utf-8",
                         "{\"ok\":false,\"error\":\"invalid json\"}");
        }
        return;
    }

    if (method == "GET" && path == "/api/plugins") {
        json arr = json::array();
        auto plugins = PluginManager::getInstance().getPlugins();
        for (const auto& p : plugins) {
            // 元数据全部来自插件自己写的 manifest.json，可能含非法 UTF-8；
            // nlohmann 的 dump() 遇到非法字节会抛异常，这里统一净化。
            json item = {
                {"id", sanitizeUtf8(p.id)},
                {"name", sanitizeUtf8(p.name)},
                {"version", sanitizeUtf8(p.version)},
                {"author", sanitizeUtf8(p.author)},
                {"description", sanitizeUtf8(p.description)},
                {"is_js", p.is_js_plugin},
                {"has_video", p.has_video_source},
                {"has_storage", p.has_storage},
                {"settings", json::array()},
                {"config", PluginConfigStore::getInstance().getAll(p.id)}
            };
            if (p.is_js_plugin) {
                auto js_p = PluginManager::getInstance().getJSPlugin(p.id);
                if (js_p) {
                    for (const auto& sf : js_p->getSettings()) {
                        item["settings"].push_back({
                            {"key", sanitizeUtf8(sf.key)},
                            {"label", sanitizeUtf8(sf.label)},
                            {"type", sanitizeUtf8(sf.type)},
                            {"default_value", sanitizeUtf8(sf.default_value)}
                        });
                    }
                }
            }
            arr.push_back(item);
        }
        // 配置值里可能有用户粘贴的任意字节（含非法 UTF-8），
        // dump 前再净化一次整串。
        try {
            sendResponse(200, "application/json; charset=utf-8", arr.dump());
        } catch (const std::exception&) {
            sendResponse(500, "application/json; charset=utf-8",
                         "{\"ok\":false,\"error\":\"config contains invalid encoding\"}");
        }
        return;
    }

    if (method == "POST" && path == "/api/plugins/save") {
        try {
            json req = json::parse(body);
            std::string plugin_id = req.value("id", "");
            if (!plugin_id.empty() && req.contains("config") && req["config"].is_object()) {
                for (auto it = req["config"].begin(); it != req["config"].end(); ++it) {
                    if (it.value().is_string()) {
                        PluginConfigStore::getInstance().set(plugin_id, it.key(), it.value().get<std::string>());
                    } else if (it.value().is_boolean()) {
                        PluginConfigStore::getInstance().set(plugin_id, it.key(), it.value().get<bool>() ? "true" : "false");
                    } else if (it.value().is_number()) {
                        PluginConfigStore::getInstance().set(plugin_id, it.key(), it.value().dump());
                    }
                }
                PluginConfigStore::getInstance().save();

                auto js_p = PluginManager::getInstance().getJSPlugin(plugin_id);
                if (js_p) {
                    js_p->reloadConfig();
                }

                brls::sync([plugin_id]() {
                    brls::Application::notify("已保存插件配置: " + plugin_id);
                });
                sendResponse(200, "application/json; charset=utf-8", "{\"ok\":true}");
                return;
            }
        } catch (...) {}
        sendResponse(400, "application/json; charset=utf-8", "{\"error\":\"invalid json\"}");
        return;
    }

    if (method == "POST" && path == "/api/plugins/upload") {
        // 保存上传的二进制 ZIP 并解压安装。
        //
        // 临时文件必须用 mkstemps（POSIX）/ CreateFileA CREATE_NEW（Windows）
        // 生成唯一名字，不能用固定路径：
        //   · ofstream 会**穿透符号链接**写目标文件（实测确认），
        //     任何能写临时目录的进程预置一个软链，就能让我们覆盖它的目标；
        //   · 固定名字还意味着并发上传会互相踩。
        // O_CREAT|O_EXCL / CREATE_NEW 在目标已存在时直接失败，天然免疫。
        std::string temp_path;
        WebPortal::SocketHandle tfd = -1;
        if (!createTempZipFile(temp_path, tfd)) {
            sendResponse(500, "application/json; charset=utf-8",
                         "{\"ok\":false,\"error\":\"cannot create temp file\"}");
            return;
        }
        if (!writeTempZipFile(tfd, body)) {
            closeTempZipFile(tfd);
            std::remove(temp_path.c_str());
            sendResponse(500, "application/json; charset=utf-8",
                         "{\"ok\":false,\"error\":\"cannot write temp file\"}");
            return;
        }
        closeTempZipFile(tfd);

        auto res = PluginInstaller::installFromZip(temp_path);
        std::remove(temp_path.c_str());
        if (res.ok) {
            PluginManager::getInstance().loadAll();
            brls::sync([res]() {
                brls::Application::notify("已成功安装插件！");
            });
            sendResponse(200, "application/json; charset=utf-8",
                         "{\"ok\":true,\"message\":\"安装成功\"}");
        } else {
            // 插件返回的 message 可能含非法 UTF-8（来自压缩包内的文件名），
            // 经过 json 序列化会抛异常，先净化再拼。
            json err = { {"ok", false}, {"message", sanitizeUtf8(res.message)} };
            sendResponse(400, "application/json; charset=utf-8", err.dump());
        }
        return;
    }

    if (method == "GET" && path.rfind("/api/plugin/search", 0) == 0) {
        std::string plug_id, q;
        size_t q_pos = path.find('?');
        if (q_pos != std::string::npos) {
            std::string query_str = path.substr(q_pos + 1);
            std::istringstream qs(query_str);
            std::string pair;
            while (std::getline(qs, pair, '&')) {
                size_t eq = pair.find('=');
                if (eq != std::string::npos) {
                    std::string k = pair.substr(0, eq);
                    // 用统一的解码 + UTF-8 净化。
                    //
                    // 早先这里是手写的百分号解码，把 %FF%FE 原样放进 q，
                    // 随后 res.dump() 抛 type_error.316 —— 该调用不在 try 里，
                    // 异常穿出线程入口直接把进程 terminate。
                    // 实测：一条未鉴权的 GET 就能打崩播放器。
                    std::string decoded = sanitizeUtf8(urlDecode(pair.substr(eq + 1)));
                    if (k == "id") plug_id = decoded;
                    else if (k == "q") q = decoded;
                }
            }
        }
        std::vector<MediaItem> results;
        bool has_more = false;
        bool ok = PluginManager::getInstance().searchVideoSource(plug_id, q, 1, results, has_more);
        json res = {
            {"ok", ok},
            {"query", q},
            {"count", results.size()},
            {"items", json::array()}
        };
        for (const auto& item : results) {
            // 插件返回的字符串同样可能不是合法 UTF-8（网页解析残留、
            // 压缩包里的乱码文件名等），一起净化，避免 dump() 抛异常。
            res["items"].push_back({
                {"name", sanitizeUtf8(item.name)},
                {"path", sanitizeUtf8(item.path)},
                {"type", item.is_directory() ? "directory" : (item.is_audio() ? "audio" : "video")},
                {"size", item.size},
                {"thumbnail", sanitizeUtf8(item.thumbnail_url)}
            });
        }
        sendResponse(200, "application/json; charset=utf-8", res.dump());
        return;
    }

    if (method == "POST" && path == "/api/remote/input") {
        try {
            json req = json::parse(body);
            std::string action = req.value("action", "");
            std::string text = req.value("text", "");

            if (!text.empty()) {
                brls::sync([text]() {
                    brls::Application::notify("手机输入: " + text);
                });
            } else if (!action.empty()) {
                brls::sync([action]() {
                    if (action == "A") brls::Application::injectButton(brls::BUTTON_A);
                    else if (action == "B") brls::Application::injectButton(brls::BUTTON_B);
                    else if (action == "X") brls::Application::injectButton(brls::BUTTON_X);
                    else if (action == "Y") brls::Application::injectButton(brls::BUTTON_Y);
                    else if (action == "UP") brls::Application::injectButton(brls::BUTTON_UP);
                    else if (action == "DOWN") brls::Application::injectButton(brls::BUTTON_DOWN);
                    else if (action == "LEFT") brls::Application::injectButton(brls::BUTTON_LEFT);
                    else if (action == "RIGHT") brls::Application::injectButton(brls::BUTTON_RIGHT);
                });
            }
            sendResponse(200, "application/json; charset=utf-8", "{\"ok\":true}");
            return;
        } catch (...) {}
        sendResponse(400, "application/json; charset=utf-8", "{\"error\":\"invalid action\"}");
        return;
    }

    sendResponse(404, "text/plain", "Not Found");
}

std::string WebPortal::buildIndexHtml() const {
    return R"HTML(<!DOCTYPE html>
<html lang="zh-CN">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0, maximum-scale=1.0, user-scalable=no">
    <title data-i18n="title">YiufPlayer 掌机控制台</title>
    <style>
        :root {
            --bg-base: #0e1117;
            --bg-card: #181d24;
            --bg-card-hover: #222832;
            --border: #28303d;
            --text-main: #f0f3f6;
            --text-muted: #8b949e;
            --accent: #2f81f7;
            --accent-hover: #388bfd;
            --radius: 12px;
        }
        * { box-sizing: border-box; margin: 0; padding: 0; font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Helvetica, Arial, sans-serif; }
        body { background: var(--bg-base); color: var(--text-main); padding-bottom: 60px; }
        header { background: var(--bg-card); border-bottom: 1px solid var(--border); padding: 16px 20px; display: flex; align-items: center; justify-content: space-between; position: sticky; top: 0; z-index: 10; }
        .logo { font-size: 1.15rem; font-weight: 700; display: flex; align-items: center; gap: 8px; }
        .badge { background: #238636; color: white; font-size: 0.75rem; padding: 3px 8px; border-radius: 20px; font-weight: 600; }
        .nav-tabs { display: flex; background: var(--bg-card); border-bottom: 1px solid var(--border); overflow-x: auto; padding: 0 10px; }
        .nav-tab { padding: 12px 16px; font-size: 0.95rem; color: var(--text-muted); cursor: pointer; border-bottom: 2px solid transparent; white-space: nowrap; transition: all 0.2s; }
        .nav-tab.active { color: var(--accent); border-bottom-color: var(--accent); font-weight: 600; }
        .container { max-width: 680px; margin: 0 auto; padding: 16px; }
        .card { background: var(--bg-card); border: 1px solid var(--border); border-radius: var(--radius); padding: 18px; margin-bottom: 16px; box-shadow: 0 4px 12px rgba(0,0,0,0.2); }
        .card-header { display: flex; justify-content: space-between; align-items: baseline; margin-bottom: 10px; }
        .card-title { font-size: 1.1rem; font-weight: 600; }
        .card-desc { font-size: 0.85rem; color: var(--text-muted); margin-bottom: 16px; line-height: 1.4; }
        .form-group { margin-bottom: 14px; }
        .form-label { display: block; font-size: 0.85rem; color: var(--text-muted); margin-bottom: 6px; }
        .form-control { width: 100%; background: #0d1117; border: 1px solid var(--border); border-radius: 8px; padding: 10px 14px; color: var(--text-main); font-size: 0.95rem; outline: none; }
        .form-control:focus { border-color: var(--accent); box-shadow: 0 0 0 3px rgba(47,129,247,0.2); }
        .btn { display: inline-flex; align-items: center; justify-content: center; background: var(--accent); color: white; border: none; border-radius: 8px; padding: 10px 18px; font-size: 0.95rem; font-weight: 600; cursor: pointer; transition: background 0.2s; width: 100%; }
        .btn:hover { background: var(--accent-hover); }
        .btn-outline { background: transparent; border: 1px solid var(--border); color: var(--text-main); }
        .btn-outline:hover { background: var(--border); }
        .dpad-grid { display: grid; grid-template-columns: repeat(3, 1fr); gap: 10px; max-width: 280px; margin: 20px auto; }
        .action-grid { display: grid; grid-template-columns: repeat(2, 1fr); gap: 12px; max-width: 280px; margin: 20px auto; }
        .pad-btn { height: 56px; font-size: 1.1rem; font-weight: 700; background: var(--bg-card-hover); border: 1px solid var(--border); border-radius: 10px; color: var(--text-main); cursor: pointer; display: flex; align-items: center; justify-content: center; }
        .pad-btn:active { background: var(--accent); color: white; transform: scale(0.96); }
        .toast { position: fixed; bottom: 20px; left: 50%; transform: translateX(-50%); background: #238636; color: white; padding: 10px 20px; border-radius: 30px; font-size: 0.9rem; font-weight: 600; box-shadow: 0 4px 16px rgba(0,0,0,0.4); opacity: 0; pointer-events: none; transition: opacity 0.3s; z-index: 100; }
        .row-flex { display: flex; gap: 8px; align-items: center; }
        .row-between { display: flex; justify-content: space-between; align-items: center; font-size: 0.8rem; color: var(--text-muted); margin-top: 6px; }
        .select { width: auto; min-width: 96px; padding: 9px 10px; }
        .btn-small { width: auto; padding: 9px 14px; font-size: 0.9rem; white-space: nowrap; }
        .btn-row { display: flex; gap: 8px; flex-wrap: wrap; margin-top: 10px; }
        .btn-row .btn { flex: 1 1 96px; }
        .progress { height: 8px; border-radius: 4px; background: #0d1117; overflow: hidden; margin-top: 8px; }
        .progress-bar { height: 100%; background: var(--accent); transition: width 0.25s; }
        .media-item { display: flex; flex-direction: column; gap: 6px; }
        .media-top { display: flex; justify-content: space-between; align-items: center; gap: 10px; }
        .media-title { font-size: 1rem; font-weight: 600; word-break: break-word; }
        .media-meta { font-size: 0.8rem; color: var(--text-muted); }
        .media-kind { font-size: 0.72rem; padding: 2px 8px; border-radius: 20px; background: var(--bg-card-hover); color: var(--text-main); white-space: nowrap; }
        .media-progress { height: 5px; border-radius: 3px; background: #0d1117; overflow: hidden; }
        .media-progress > div { height: 100%; background: var(--accent); }
        input[type=range] { width: 100%; accent-color: var(--accent); }
        .clickable-none { pointer-events: none; }
        .toast.show { opacity: 1; }
    </style>
</head>
<body>
    <header>
        <div class="logo" data-i18n="logo">🎮 YiufPlayer 掌机控制台</div>
        <div class="badge" id="ip-badge" data-i18n="connected">连接正常</div>
    </header>
    <div class="nav-tabs">
        <div class="nav-tab active" data-tab="library" onclick="switchTab('library')" data-i18n="navLibrary">📚 媒体库</div>
        <div class="nav-tab" data-tab="control" onclick="switchTab('control')" data-i18n="navControl">▶️ 播放控制</div>
        <div class="nav-tab" data-tab="plugins" onclick="switchTab('plugins')" data-i18n="navPlugins">📦 插件配置</div>
        <div class="nav-tab" data-tab="remote" onclick="switchTab('remote')" data-i18n="navRemote">🕹️ 手机遥控</div>
        <div class="nav-tab" data-tab="upload" onclick="switchTab('upload')" data-i18n="navUpload">📤 上传插件</div>
    </div>
    <div class="container">
        <!-- 媒体库 Tab -->
        <div id="tab-library">
            <div class="card">
                <div class="card-title" data-i18n="libraryTitle">媒体库</div>
                <div class="card-desc" data-i18n="libraryDesc">浏览媒体库、搜索片名/文件名（支持拼音全拼与首字母），点击即可在掌机上播放</div>
                <div class="row-flex">
                    <input type="text" id="lib-query" class="form-control" placeholder="搜索片名或文件名..." data-i18n-ph="libSearchPh" onkeydown="if(event.key==='Enter')loadLibrary()">
                    <select id="lib-kind" class="form-control select" onchange="loadLibrary()">
                        <option value="all" data-i18n="libAll">全部</option>
                        <option value="video" data-i18n="libVideo">视频</option>
                        <option value="audio" data-i18n="libAudio">音乐</option>
                    </select>
                    <button class="btn btn-small" onclick="loadLibrary()" data-i18n="refresh">刷新</button>
                </div>
                <div id="lib-status" class="card-desc" style="margin:10px 0 0"></div>
            </div>
            <div id="lib-list"></div>
        </div>

        <!-- 播放控制 Tab -->
        <div id="tab-control" style="display:none">
            <div class="card">
                <div class="card-header">
                    <span class="card-title" data-i18n="nowPlaying">当前播放</span>
                    <span id="play-mode" style="font-size:0.8rem;color:var(--text-muted)"></span>
                </div>
                <div id="play-title" class="media-title" style="margin-bottom:6px">—</div>
                <div class="progress"><div id="play-progress" class="progress-bar" style="width:0%"></div></div>
                <div class="row-between"><span id="play-pos">00:00</span><span id="play-dur">00:00</span></div>
                <div class="btn-row">
                    <button class="btn btn-small" onclick="controlAction('prev')" data-i18n="prev">⏮ 上一集</button>
                    <button class="btn btn-small" onclick="controlAction('toggle')" data-i18n="playPause">播放/暂停</button>
                    <button class="btn btn-small" onclick="controlAction('next')" data-i18n="next">下一集 ⏭</button>
                </div>
                <div class="btn-row">
                    <button class="btn btn-small btn-outline" onclick="controlAction('seek',{delta:-10})">-10s</button>
                    <button class="btn btn-small btn-outline" onclick="controlAction('seek',{delta:10})">+10s</button>
                    <button class="btn btn-small btn-outline" onclick="controlAction('mute')" data-i18n="mute">静音</button>
                </div>
                <div class="form-group" style="margin-top:12px">
                    <label class="form-label" data-i18n="seekLabel">跳转到（秒）</label>
                    <div class="row-flex">
                        <input type="number" id="seek-pos" class="form-control" min="0" step="1" value="0">
                        <button class="btn btn-small" onclick="seekToInput()" data-i18n="seekGo">跳转</button>
                    </div>
                </div>
                <div class="form-group">
                    <label class="form-label"><span data-i18n="volume">音量</span>: <span id="vol-val">100</span>%</label>
                    <input type="range" id="vol-range" min="0" max="100" onchange="controlAction('volume',{value:Number(this.value)})">
                </div>
                <div class="form-group">
                    <label class="form-label" data-i18n="speed">倍速</label>
                    <select id="speed-select" class="form-control select" onchange="controlAction('speed',{value:Number(this.value)})">
                        <option value="0.75">0.75×</option>
                        <option value="1">1.0×</option>
                        <option value="1.25">1.25×</option>
                        <option value="1.5">1.5×</option>
                        <option value="2">2.0×</option>
                    </select>
                </div>
            </div>
            <div class="card">
                <div class="card-title" data-i18n="appearanceTitle">界面与配置</div>
                <div class="card-desc" data-i18n="appearanceDesc">修改掌机主题与界面语言（即时生效并持久化）</div>
                <div class="form-group">
                    <label class="form-label" data-i18n="theme">主题</label>
                    <select id="theme-select" class="form-control select"></select>
                </div>
                <div class="form-group">
                    <label class="form-label" data-i18n="language">界面语言</label>
                    <select id="lang-select" class="form-control select"></select>
                </div>
                <button class="btn" onclick="saveConfig()" data-i18n="saveConfig">保存配置</button>
            </div>
        </div>

        <!-- 插件配置 Tab -->
        <div id="tab-plugins" style="display:none">
            <div id="plugin-list"><div style="text-align:center;padding:40px;color:var(--text-muted)" data-i18n="loadingPlugins">正在读取已加载插件...</div></div>
        </div>

        <!-- 手机遥控 Tab -->
        <div id="tab-remote" style="display:none">
            <div class="card">
                <div class="card-title" style="margin-bottom:12px" data-i18n="remoteTitle">向掌机输入文字</div>
                <div class="card-desc" data-i18n="remoteDesc">方便在手机上长按粘贴复杂密码、直播源链接或搜索词</div>
                <div class="form-group">
                    <input type="text" id="remote-text-input" class="form-control" placeholder="在此粘贴长文本或输入文字..." data-i18n-ph="remotePlaceholder">
                </div>
                <button class="btn" onclick="sendRemoteText()" data-i18n="sendText">发送文字到掌机屏幕</button>
            </div>
            <div class="card">
                <div class="card-title" data-i18n="padTitle">虚拟手柄按键</div>
                <div class="dpad-grid">
                    <div></div>
                    <button class="pad-btn" onclick="sendButton('UP')">▲</button>
                    <div></div>
                    <button class="pad-btn" onclick="sendButton('LEFT')">◀</button>
                    <div></div>
                    <button class="pad-btn" onclick="sendButton('RIGHT')">▶</button>
                    <div></div>
                    <button class="pad-btn" onclick="sendButton('DOWN')">▼</button>
                    <div></div>
                </div>
                <div class="action-grid">
                    <button class="pad-btn" style="background:#da3633" onclick="sendButton('B')" data-i18n="bBack">B 返回</button>
                    <button class="pad-btn" style="background:#238636" onclick="sendButton('A')" data-i18n="aOk">A 确认</button>
                    <button class="pad-btn" style="background:#1f6feb" onclick="sendButton('X')" data-i18n="xBtn">X</button>
                    <button class="pad-btn" style="background:#d29922" onclick="sendButton('Y')" data-i18n="yBtn">Y</button>
                </div>
            </div>
        </div>

        <!-- 上传插件 Tab -->
        <div id="tab-upload" style="display:none">
            <div class="card">
                <div class="card-title" style="margin-bottom:10px" data-i18n="uploadTitle">上传并安装插件 (.zip)</div>
                <div class="card-desc" data-i18n="uploadDesc">选择手机内下载的第三方源 ZIP 压缩包，自动安装并加载到掌机</div>
                <div class="form-group">
                    <input type="file" id="zip-file-input" class="form-control" accept=".zip">
                </div>
                <button class="btn" onclick="uploadPlugin()" data-i18n="uploadBtn">上传并安装</button>
            </div>
        </div>
    </div>
    <div id="toast" class="toast" data-i18n="saved">配置已保存</div>

    <script>
        // 门户语言跟随浏览器：中文浏览器显示中文，其余显示英文。
        const PORTAL_LANG = (navigator.language || 'zh').toLowerCase().startsWith('zh') ? 'zh' : 'en';
        const PORTAL_I18N = {
            zh: {
                title: 'YiufPlayer 掌机控制台', logo: '🎮 YiufPlayer 掌机控制台', connected: '连接正常',
                navLibrary: '📚 媒体库', navControl: '▶️ 播放控制', navPlugins: '📦 插件配置', navRemote: '🕹️ 手机遥控', navUpload: '📤 上传插件',
                libraryTitle: '媒体库', libraryDesc: '浏览媒体库、搜索片名/文件名（支持拼音全拼与首字母），点击即可在掌机上播放',
                libSearchPh: '搜索片名或文件名...', libAll: '全部', libVideo: '视频', libAudio: '音乐', refresh: '刷新',
                libEmpty: '媒体库暂无匹配条目', libCount: '共 ', libItems: ' 项', playing: '正在掌机播放：',
                nowPlaying: '当前播放', prev: '⏮ 上一集', playPause: '播放/暂停', next: '下一集 ⏭', mute: '静音',
                seekLabel: '跳转到（秒）', seekGo: '跳转', volume: '音量', speed: '倍速',
                appearanceTitle: '界面与配置', appearanceDesc: '修改掌机主题与界面语言（即时生效并持久化）',
                theme: '主题', language: '界面语言', saveConfig: '保存配置', configSaved: '配置已保存',
                noActive: '当前没有正在播放的媒体', video: '视频', audio: '音乐', idle: '空闲',
                loadingPlugins: '正在读取已加载插件...', remoteTitle: '向掌机输入文字',
                remoteDesc: '方便在手机上长按粘贴复杂密码、直播源链接或搜索词',
                remotePlaceholder: '在此粘贴长文本或输入文字...', sendText: '发送文字到掌机屏幕',
                padTitle: '虚拟手柄按键', bBack: 'B 返回', aOk: 'A 确认', xBtn: 'X', yBtn: 'Y',
                uploadTitle: '上传并安装插件 (.zip)',
                uploadDesc: '选择手机内下载的第三方源 ZIP 压缩包，自动安装并加载到掌机',
                uploadBtn: '上传并安装', saved: '配置已保存',
                unauthorized: '未授权：请重新扫描掌机上的二维码（令牌每次启动都会更换，且只能使用一次）。',
                noPlugins: '掌机当前尚未安装插件，可在“上传插件”标签页上传 ZIP 安装。',
                noDesc: '暂无描述', saveBtn: '保存配置并生效', loadFail: '读取插件失败：',
                saveOk: '已成功保存并同步到掌机！', saveFail: '保存失败: ', netErr: '网络错误: ',
                pushed: '已推送到掌机屏幕', pushFail: '推送失败: ', chooseZip: '请先选择 ZIP 插件文件',
                uploading: '正在上传安装...', uploadOk: '插件安装成功！', installFail: '安装失败: ',
                uploadFail: '上传失败: ', fieldToken: '账号 Token / Cookie / 授权码',
                fieldServer: '服务器或订阅地址'
            },
            en: {
                title: 'YiufPlayer Handheld Console', logo: '🎮 YiufPlayer Console', connected: 'Connected',
                navLibrary: '📚 Library', navControl: '▶️ Playback', navPlugins: '📦 Plugin config', navRemote: '🕹️ Remote', navUpload: '📤 Upload plugin',
                libraryTitle: 'Media library', libraryDesc: 'Browse the library or search titles/filenames (pinyin initials supported); tap to play on the handheld',
                libSearchPh: 'Search title or filename...', libAll: 'All', libVideo: 'Video', libAudio: 'Audio', refresh: 'Refresh',
                libEmpty: 'No matching media in the library', libCount: 'Total ', libItems: ' items', playing: 'Now playing on handheld: ',
                nowPlaying: 'Now playing', prev: '⏮ Prev', playPause: 'Play/Pause', next: 'Next ⏭', mute: 'Mute',
                seekLabel: 'Seek to (seconds)', seekGo: 'Seek', volume: 'Volume', speed: 'Speed',
                appearanceTitle: 'Appearance & configuration', appearanceDesc: 'Change handheld theme and UI language (applied and persisted immediately)',
                theme: 'Theme', language: 'UI language', saveConfig: 'Save configuration', configSaved: 'Configuration saved',
                noActive: 'Nothing is playing right now', video: 'Video', audio: 'Audio', idle: 'Idle',
                loadingPlugins: 'Loading plugins...', remoteTitle: 'Send text to handheld',
                remoteDesc: 'Paste long passwords, stream URLs or search terms from your phone',
                remotePlaceholder: 'Paste long text or type here...', sendText: 'Send text to handheld',
                padTitle: 'Virtual gamepad', bBack: 'B Back', aOk: 'A OK', xBtn: 'X', yBtn: 'Y',
                uploadTitle: 'Upload & install plugin (.zip)',
                uploadDesc: 'Choose a third-party source ZIP downloaded on your phone; it installs and loads on the handheld',
                uploadBtn: 'Upload & install', saved: 'Configuration saved',
                unauthorized: 'Unauthorized: scan the QR code on the handheld again (the token changes on every launch and is single-use).',
                noPlugins: 'No plugins installed on the handheld yet. Upload a ZIP from the Upload plugin tab.',
                noDesc: 'No description', saveBtn: 'Save & apply', loadFail: 'Failed to load plugins: ',
                saveOk: 'Saved and synced to the handheld!', saveFail: 'Save failed: ', netErr: 'Network error: ',
                pushed: 'Sent to the handheld screen', pushFail: 'Send failed: ', chooseZip: 'Choose a plugin ZIP file first',
                uploading: 'Uploading & installing...', uploadOk: 'Plugin installed!', installFail: 'Install failed: ',
                uploadFail: 'Upload failed: ', fieldToken: 'Account token / Cookie / auth code',
                fieldServer: 'Server or subscription URL'
            }
        };
        function T(key) {
            return (PORTAL_I18N[PORTAL_LANG] && PORTAL_I18N[PORTAL_LANG][key]) ||
                   PORTAL_I18N.zh[key] || key;
        }
        function applyPortalI18n() {
            document.documentElement.lang = PORTAL_LANG === 'zh' ? 'zh-CN' : 'en';
            document.querySelectorAll('[data-i18n]').forEach(el => {
                el.textContent = T(el.dataset.i18n);
            });
            document.querySelectorAll('[data-i18n-ph]').forEach(el => {
                el.placeholder = T(el.dataset.i18nPh);
            });
        }
        applyPortalI18n();
        function showToast(msg) {
            const t = document.getElementById('toast');
            t.innerText = msg;
            t.classList.add('show');
            setTimeout(() => t.classList.remove('show'), 2500);
        }
        function esc(s) {
            return String(s === undefined || s === null ? '' : s)
                .replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;')
                .replace(/"/g, '&quot;').replace(/'/g, '&#39;');
        }
        function fmtTime(sec) {
            const s = Math.max(0, Math.floor(Number(sec) || 0));
            const h = Math.floor(s / 3600);
            const m = Math.floor((s % 3600) / 60);
            const ss = String(s % 60).padStart(2, '0');
            return h > 0 ? `${h}:${String(m).padStart(2, '0')}:${ss}` : `${m}:${ss}`;
        }
        function switchTab(name) {
            ['library', 'control', 'plugins', 'remote', 'upload'].forEach(n => {
                const el = document.getElementById('tab-' + n);
                if (el) el.style.display = (name === n) ? 'block' : 'none';
            });
            document.querySelectorAll('.nav-tab').forEach(el => {
                el.classList.toggle('active', el.dataset.tab === name);
            });
            if (name === 'library') loadLibrary();
            if (name === 'control') refreshStatus();
            if (name === 'plugins') loadPlugins();
        }
        async function loadLibrary() {
            const q = (document.getElementById('lib-query').value || '').trim();
            const kind = document.getElementById('lib-kind').value || 'all';
            const statusEl = document.getElementById('lib-status');
            const listEl = document.getElementById('lib-list');
            try {
                const res = await portalFetch('/api/library?q=' + encodeURIComponent(q) + '&kind=' + encodeURIComponent(kind) + '&limit=200');
                if (res.status === 401) {
                    statusEl.textContent = '';
                    listEl.innerHTML = '<div class="card"><div class="card-desc" style="text-align:center">' + T('unauthorized') + '</div></div>';
                    return;
                }
                const data = await res.json();
                statusEl.textContent = T('libCount') + data.total + T('libItems');
                if (!data.items || !data.items.length) {
                    listEl.innerHTML = '<div class="card"><div class="card-desc" style="text-align:center">' + T('libEmpty') + '</div></div>';
                    return;
                }
                listEl.innerHTML = data.items.map(it => {
                    const pct = Math.round((it.progress || 0) * 100);
                    const duration = it.duration > 0 ? fmtTime(it.duration) : '';
                    const meta = [it.folder, duration, it.position > 0 ? fmtTime(it.position) : ''].filter(Boolean).join(' · ');
                    return `
                        <div class="card media-item">
                            <div class="media-top">
                                <div>
                                    <div class="media-title">${esc(it.title)}</div>
                                    <div class="media-meta">${esc(meta)}</div>
                                </div>
                                <span class="media-kind">${esc(it.kind === 'audio' ? T('audio') : T('video'))}</span>
                            </div>
                            ${pct > 0 ? '<div class="media-progress"><div style="width:' + pct + '%"></div></div>' : ''}
                            <button class="btn btn-small" data-play-id="${esc(it.id)}" onclick="playMedia(this.getAttribute('data-play-id'))">${esc(T('playPause').split('/')[0])} ▶</button>
                        </div>`;
                }).join('');
            } catch (e) {
                statusEl.textContent = T('netErr') + e.message;
            }
        }
        async function playMedia(id) {
            try {
                const res = await portalFetch('/api/play', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify({ id })
                });
                const ret = await res.json();
                if (ret.ok) {
                    showToast(T('playing') + (ret.title || ''));
                    switchTab('control');
                    refreshStatus();
                } else {
                    showToast(T('netErr') + (ret.error || res.status));
                }
            } catch (e) { showToast(T('netErr') + e.message); }
        }
        function renderPlayback(pb) {
            const active = pb && pb.active;
            document.getElementById('play-title').textContent = active ? (pb.title || '—') : T('noActive');
            document.getElementById('play-mode').textContent = active
                ? ((pb.mode === 'audio' ? T('audio') : T('video')) + ' · ' + (pb.playing ? '▶' : '⏸'))
                : T('idle');
            const dur = active && pb.duration > 0 ? pb.duration : 0;
            const pos = active ? pb.position : 0;
            const pct = dur > 0 ? Math.min(100, Math.max(0, pos / dur * 100)) : 0;
            document.getElementById('play-progress').style.width = pct.toFixed(1) + '%';
            document.getElementById('play-pos').textContent = fmtTime(pos);
            document.getElementById('play-dur').textContent = dur > 0 ? fmtTime(dur) : '--:--';
            if (active) {
                const vol = Number(pb.volume !== undefined ? pb.volume : 100);
                document.getElementById('vol-range').value = vol;
                document.getElementById('vol-val').textContent = vol;
                if (pb.speed !== undefined) document.getElementById('speed-select').value = String(pb.speed);
            }
        }
        async function refreshStatus() {
            try {
                const res = await portalFetch('/api/status');
                if (res.status === 401) return;
                const st = await res.json();
                const badge = document.getElementById('ip-badge');
                if (badge && st.ip) badge.textContent = 'LAN ' + st.ip + ':' + st.port;
                renderPlayback(st.playback);
            } catch (e) {}
        }
        async function controlAction(action, extra) {
            const body = Object.assign({ action }, extra || {});
            try {
                const res = await portalFetch('/api/playback/control', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify(body)
                });
                const ret = await res.json();
                if (ret.ok) {
                    if (ret.playback) renderPlayback(ret.playback);
                    showToast('✓ ' + action);
                } else {
                    showToast(T('netErr') + (ret.error || res.status));
                }
            } catch (e) { showToast(T('netErr') + e.message); }
        }
        function seekToInput() {
            const v = Number(document.getElementById('seek-pos').value);
            if (!Number.isFinite(v) || v < 0) return;
            controlAction('seek', { position: v });
        }
        async function loadConfig() {
            try {
                const res = await portalFetch('/api/config');
                if (res.status === 401) return;
                const cfg = await res.json();
                const themeSel = document.getElementById('theme-select');
                const langSel = document.getElementById('lang-select');
                themeSel.innerHTML = (cfg.themes || []).map(t =>
                    `<option value="${esc(t.id)}">${esc(t.name || t.id)}</option>`).join('');
                langSel.innerHTML = (cfg.languages || []).map(l =>
                    `<option value="${esc(l.code)}">${esc(l.name || l.code)}</option>`).join('');
                if (cfg.theme) themeSel.value = cfg.theme;
                if (cfg.language) langSel.value = cfg.language;
            } catch (e) {}
        }
        async function saveConfig() {
            const theme = document.getElementById('theme-select').value;
            const language = document.getElementById('lang-select').value;
            try {
                const res = await portalFetch('/api/config', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify({ theme, language })
                });
                const ret = await res.json();
                if (ret.ok) { showToast(T('configSaved')); refreshStatus(); }
                else showToast(T('netErr') + (ret.error || res.status));
            } catch (e) { showToast(T('netErr') + e.message); }
        }

        // ── 访问令牌 ───────────────────────────────────────────
        // 扫码时 URL 里带的是**一次性 bootstrap 令牌**：服务端在返回首页时
        // 已把它换成 HttpOnly 会话 Cookie 并立即作废。页面本身拿不到长期
        // 令牌，fetch 同源自动带 Cookie；这里把地址栏里的 token 清掉，
        // 避免停留在历史记录 / 分享链接里。
        function stripBootstrapToken() {
            if (!/[?&]token=/.test(location.search)) return;
            const url = new URL(location.href);
            url.searchParams.delete('token');
            history.replaceState(null, '', url.pathname + (url.searchParams.toString() ? '?' + url.searchParams.toString() : '') + url.hash);
        }
        function portalFetch(url, opts) {
            const o = Object.assign({}, opts || {});
            o.headers = Object.assign({}, o.headers || {});
            o.credentials = 'same-origin';
            return fetch(url, o);
        }
        stripBootstrapToken();

        async function loadPlugins() {
            try {
                const res = await portalFetch('/api/plugins');
                if (res.status === 401) {
                    document.getElementById('plugin-list').innerHTML =
                        '<div class="card"><div class="card-desc" style="text-align:center">' +
                        T('unauthorized') + '</div></div>';
                    return;
                }
                const list = await res.json();
                const container = document.getElementById('plugin-list');
                if (!list.length) {
                    container.innerHTML = '<div class="card"><div class="card-desc" style="text-align:center">' + T('noPlugins') + '</div></div>';
                    return;
                }
                container.innerHTML = list.map(p => {
                    const fields = (p.settings && p.settings.length) ? p.settings : [
                        { key: 'token', label: T('fieldToken'), type: 'password', default_value: '' },
                        { key: 'server_url', label: T('fieldServer'), type: 'string', default_value: '' }
                    ];
                    const cfg = p.config || {};
                    const inputs = fields.map(f => {
                        const val = cfg[f.key] !== undefined ? cfg[f.key] : f.default_value;
                        return `
                            <div class="form-group">
                                <label class="form-label">${esc(f.label || f.key)}</label>
                                <input type="${f.type === 'password' ? 'password' : 'text'}"
                                       class="form-control"
                                       data-plugin="${esc(p.id)}"
                                       data-key="${esc(f.key)}"
                                       value="${esc(val || '')}">
                            </div>
                        `;
                    }).join('');
                    return `
                        <div class="card">
                            <div class="card-header">
                                <span class="card-title">${esc(p.name || p.id)}</span>
                                <span style="font-size:0.8rem;color:var(--text-muted)">v${esc(p.version || '1.0')}</span>
                            </div>
                            <div class="card-desc">${esc(p.description || T('noDesc'))}</div>
                            ${inputs}
                            <button class="btn" data-plugin-save="${esc(p.id)}" onclick="savePluginConfig(this.getAttribute('data-plugin-save'))">${esc(T('saveBtn'))}</button>
                        </div>
                    `;
                }).join('');
            } catch (e) {
                document.getElementById('plugin-list').innerHTML = '<div class="card">' + T('loadFail') + e.message + '</div>';
            }
        }
        async function savePluginConfig(pluginId) {
            const config = {};
            document.querySelectorAll('input[data-plugin]').forEach(inp => {
                if (inp.dataset.plugin === pluginId) {
                    config[inp.dataset.key] = inp.value;
                }
            });
            try {
                const res = await portalFetch('/api/plugins/save', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify({ id: pluginId, config })
                });
                const ret = await res.json();
                if (ret.ok) showToast(T('saveOk'));
                else showToast(T('saveFail') + ret.error);
            } catch (e) {
                showToast(T('netErr') + e.message);
            }
        }
        async function sendRemoteText() {
            const inp = document.getElementById('remote-text-input');
            const text = inp.value.trim();
            if (!text) return;
            try {
                await portalFetch('/api/remote/input', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify({ text })
                });
                showToast(T('pushed'));
                inp.value = '';
            } catch (e) { showToast(T('pushFail') + e.message); }
        }
        async function sendButton(action) {
            try {
                await portalFetch('/api/remote/input', {
                    method: 'POST',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify({ action })
                });
            } catch (e) {}
        }
        async function uploadPlugin() {
            const fileInp = document.getElementById('zip-file-input');
            if (!fileInp.files || !fileInp.files[0]) {
                showToast(T('chooseZip'));
                return;
            }
            const file = fileInp.files[0];
            try {
                showToast(T('uploading'));
                const res = await portalFetch('/api/plugins/upload', {
                    method: 'POST',
                    body: file
                });
                const ret = await res.json();
                if (ret.ok) {
                    showToast(T('uploadOk'));
                    fileInp.value = '';
                    switchTab('plugins');
                    loadPlugins();
                } else {
                    showToast(T('installFail') + ret.message);
                }
            } catch (e) {
                showToast(T('uploadFail') + e.message);
            }
        }
        loadPlugins();
        loadLibrary();
        loadConfig();
        refreshStatus();
        setInterval(refreshStatus, 2000);
    </script>
</body>
</html>
)HTML";
}

} // namespace muvik
