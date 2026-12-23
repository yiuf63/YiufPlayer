#include <set>
#include <string>
#include <vector>
#if !defined(ANDROID)
#include <tinyxml2.h>
#endif
#include "utils/webdav_client.hpp"
#include "utils/url_redact.hpp"
#include "utils/crypto_utils.hpp"

#if !defined(TESTING_WITHOUT_BOREALIS)
#include <borealis/core/logger.hpp>
#else
namespace brls {
class Logger {
public:
    template<typename... Args> static void info(Args&&...) {}
    template<typename... Args> static void warning(Args&&...) {}
    template<typename... Args> static void error(Args&&...) {}
};
}
#endif

// WebDAV 客户端完全依赖 libcurl。Android 版不链接 curl
// （CMakeLists 在 ANDROID 分支里把 CURL_FOUND 置为 FALSE），
// 因此整个实现必须条件编译，只保留能让链接通过的桩，
// 否则 Android 会在
//   #include <curl/curl.h>
// 处直接编译失败（实测：NDK 28 + build.gradle 原样参数编不过）。
#if !defined(ANDROID)
#include <curl/curl.h>
#endif

#include <cstring>
#include <cctype>
#include <algorithm>
#include <sstream>
#include <iomanip>
#include <functional>
#include <strings.h>

namespace muvik {

#if !defined(ANDROID)

namespace {

size_t curlWriteCallback(void* contents, size_t size, size_t nmemb, void* userp) {
    size_t total = size * nmemb;
    auto* s = static_cast<std::string*>(userp);
    s->append(static_cast<char*>(contents), total);
    return total;
}

// XML 解析改为 tinyxml2（仓库已随 borealis 构建它，见
// external/borealis/library/CMakeLists.txt）。
//
// 原实现是手写字符串扫描，有几个真实问题（第 104 轮审阅指出）：
//   1. 不处理 XML 实体，`&amp;` 会原样进入文件名 / 路径；
//   2. 只认固定的几种命名空间写法（`d:` / `D:` / 无前缀），
//      换成别的任意前缀（`lp1:`）就漏条目；
//   3. `resp_end += 13` 硬编码 `</d:response>` 长度，遇到
//      `</response>`（12 字符）会越过缓冲区并让最后的条目被截断；
//   4. 非 `<response>` 结构或畸形 XML 只会静默吐出空列表。
//
// 现在用 DOM 解析；名字按 local name（忽略命名空间前缀）匹配，
// 文本由 tinyxml2 自动解码实体。

const tinyxml2::XMLElement* firstChildWithName(
        const tinyxml2::XMLElement* parent, const char* name) {
    if (!parent) return nullptr;
    for (const tinyxml2::XMLElement* e = parent->FirstChildElement();
         e; e = e->NextSiblingElement()) {
        const char* n = e->Name();
        if (!n) continue;
        const char* colon = strchr(n, ':');
        const char* local = colon ? colon + 1 : n;
        if (strcasecmp(local, name) == 0) return e;
    }
    return nullptr;
}

// 在整棵子树中查找第一个 local name 匹配的元素（用于 resourcetype 下的 collection）
const tinyxml2::XMLElement* findDescendantWithName(
        const tinyxml2::XMLElement* parent, const char* name) {
    if (!parent) return nullptr;
    for (const tinyxml2::XMLElement* e = parent->FirstChildElement();
         e; e = e->NextSiblingElement()) {
        const char* n = e->Name();
        if (n) {
            const char* colon = strchr(n, ':');
            const char* local = colon ? colon + 1 : n;
            if (strcasecmp(local, name) == 0) return e;
        }
        const tinyxml2::XMLElement* deep = findDescendantWithName(e, name);
        if (deep) return deep;
    }
    return nullptr;
}

std::string childText(const tinyxml2::XMLElement* parent, const char* name) {
    const tinyxml2::XMLElement* e = firstChildWithName(parent, name);
    if (!e) return "";
    const char* t = e->GetText();
    return t ? std::string(t) : "";
}

bool hasCollectionType(const tinyxml2::XMLElement* response) {
    const tinyxml2::XMLElement* rtype = firstChildWithName(response, "resourcetype");
    if (!rtype) {
        // 有些服务器把 resourcetype 放在 propstat 里，firstChildWithName
        // 只在直接子元素找；退化到全子树搜索。
        rtype = findDescendantWithName(response, "resourcetype");
    }
    if (!rtype) return false;
    return firstChildWithName(rtype, "collection") != nullptr;
}

} // namespace

// 解析 PROPFIND 的 multistatus XML。
//
// 抽成独立函数（header 声明）是为了让单元测试能直接喂 fixture，
// 不必真起一个 WebDAV 服务器。
bool WebDAVClient::parsePropfindXml(const std::string& xml,
                                    const std::string& request_subpath,
                                    std::vector<MediaItem>& out_items,
                                    std::string& err_msg) {
    out_items.clear();
    if (xml.empty()) {
        err_msg = "服务器返回了空的目录列表";
        return false;
    }

    tinyxml2::XMLDocument doc;
    const tinyxml2::XMLError perr = doc.Parse(xml.c_str(), xml.size());
    if (perr != tinyxml2::XML_SUCCESS) {
        err_msg = std::string("无法解析 WebDAV 响应（XML 格式错误）：") +
                  (doc.ErrorStr() ? doc.ErrorStr() : "unknown");
        return false;
    }
    const tinyxml2::XMLElement* root = doc.RootElement();
    if (!root) {
        err_msg = "无法解析 WebDAV 响应（缺少根元素）";
        return false;
    }

    // 当前请求自身的规范路径，用于跳过自身项
    std::string self_norm = urlDecode(request_subpath.empty() ? "/" : request_subpath);
    while (self_norm.size() > 1 && self_norm.back() == '/') self_norm.pop_back();

    // 收集所有 <response> 元素（local name 匹配，兼容任意命名空间前缀）
    std::vector<const tinyxml2::XMLElement*> responses;
    std::function<void(const tinyxml2::XMLElement*)> collect =
        [&](const tinyxml2::XMLElement* parent) {
        for (const tinyxml2::XMLElement* e = parent->FirstChildElement();
             e; e = e->NextSiblingElement()) {
            const char* n = e->Name();
            if (n) {
                const char* colon = strchr(n, ':');
                const char* local = colon ? colon + 1 : n;
                if (strcasecmp(local, "response") == 0) {
                    responses.push_back(e);
                    continue;
                }
            }
            collect(e);
        }
    };
    collect(root);

    for (const tinyxml2::XMLElement* resp : responses) {
        // 提取 href（可能在顶层 response 下，也可能在 propstat 里）
        const tinyxml2::XMLElement* href_el = firstChildWithName(resp, "href");
        std::string raw_href;
        if (href_el && href_el->GetText()) {
            raw_href = href_el->GetText();
        } else {
            const tinyxml2::XMLElement* deep = findDescendantWithName(resp, "href");
            if (deep && deep->GetText()) raw_href = deep->GetText();
        }
        if (raw_href.empty()) continue;

        // href 可能是完整 URL（http://host/dav/a%20b/）或绝对路径。
        // 只取路径部分，避免把协议/主机混进比较与条目路径。
        std::string href_path = raw_href;
        const size_t scheme = href_path.find("://");
        if (scheme != std::string::npos) {
            const size_t slash = href_path.find('/', scheme + 3);
            href_path = (slash == std::string::npos) ? "/" : href_path.substr(slash);
        }
        std::string href = urlDecode(href_path);
        while (href.size() > 1 && href.back() == '/') href.pop_back();

        const bool is_dir = hasCollectionType(resp);

        // 取 displayname（或 propstat 里的）；没有就从 href 取最后一段
        std::string name = childText(resp, "displayname");
        if (name.empty()) {
            const tinyxml2::XMLElement* dn = findDescendantWithName(resp, "displayname");
            if (dn && dn->GetText()) name = dn->GetText();
        }
        if (name.empty()) {
            const size_t last_slash = href.find_last_of('/');
            if (last_slash != std::string::npos && last_slash + 1 < href.size()) {
                name = href.substr(last_slash + 1);
            } else {
                name = href;
            }
        }
        name = urlDecode(name);

        // 跳过自身项：href 与请求路径相等，或（服务器不返回规范化路径时）
        // 目录名等于当前目录最后一段且是目录。
        if (href == self_norm) continue;
        if (!self_norm.empty()) {
            const size_t slash = self_norm.find_last_of('/');
            const std::string self_last = (slash != std::string::npos) ? self_norm.substr(slash + 1) : self_norm;
            if (!self_last.empty() && name == self_last && is_dir) continue;
        }

        // 文件大小（0 或空都为 -1，与旧行为一致）
        std::string len_str = childText(resp, "getcontentlength");
        if (len_str.empty()) {
            const tinyxml2::XMLElement* len_el = findDescendantWithName(resp, "getcontentlength");
            if (len_el && len_el->GetText()) len_str = len_el->GetText();
        }
        int64_t file_size = -1;
        if (!len_str.empty()) {
            try { file_size = std::stoll(len_str); } catch (...) {}
        }

        // 过滤非媒体文件
        if (!is_dir && !isMediaExtension(name)) continue;

        MediaItem item;
        item.name = name;
        item.size = file_size;
        item.duration = -1;

        if (is_dir) {
            item.type = MediaType::Directory;
            item.path = raw_href;
        } else {
            static const std::vector<std::string> audio_exts = {
                ".flac", ".wav", ".ape", ".aiff", ".mp3", ".m4a", ".aac", ".ogg", ".opus", ".wma"
            };
            std::string lower = name;
            std::transform(lower.begin(), lower.end(), lower.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            bool is_audio = false;
            for (const auto& ae : audio_exts) {
                if (lower.size() >= ae.size() &&
                    lower.compare(lower.size() - ae.size(), ae.size(), ae) == 0) {
                    is_audio = true;
                    break;
                }
            }
            item.type = is_audio ? MediaType::Audio : MediaType::Video;
            item.path = raw_href;
        }

        out_items.push_back(std::move(item));
    }

    return true;
}

std::string WebDAVClient::urlDecode(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size() &&
            isxdigit(static_cast<unsigned char>(in[i+1])) &&
            isxdigit(static_cast<unsigned char>(in[i+2]))) {
            char hex[3] = { in[i+1], in[i+2], 0 };
            out += static_cast<char>(strtol(hex, nullptr, 16));
            i += 2;
        } else if (in[i] == '+') {
            out += ' ';
        } else {
            out += in[i];
        }
    }
    return out;
}

std::string WebDAVClient::urlEncode(const std::string& in) {
    std::ostringstream escaped;
    escaped.fill('0');
    escaped << std::hex;
    for (char c : in) {
        if (isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.' || c == '~' || c == '/') {
            escaped << c;
        } else {
            escaped << '%' << std::setw(2) << (static_cast<int>(c) & 0xff);
        }
    }
    return escaped.str();
}

namespace {

// **TLS 证书校验策略。**
//
// 原来两处都无条件写死：
//     curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
//     curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
//
// 也就是**完全不校验证书**。WebDAV 请求会带 `Authorization: Basic`
// （用户名:密码 base64），中间人换一张任意证书就能直接拿到凭据。
// 同仓库的插件 HTTP 客户端（js_runtime.cpp / plugin_manager.cpp）
// 没关校验，只有这里关 —— 说明是写代码时图省事，不是设计决定。
//
// 现在：默认校验；只有在「该网络源显式勾选了允许自签名证书」时
// 才放行（家用 NAS 常见自签证书，保留这个出口，但必须用户主动选）。
void applyTlsPolicy(CURL* curl, const NetworkSource& source) {
    if (source.insecure_tls) {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
        brls::Logger::warning(
            "WebDAV: 该网络源开启了「允许自签名证书」，已跳过 TLS 校验: {}",
            muvik::redactUrlCredentials(source.url));
    } else {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    }
}

} // namespace

bool WebDAVClient::isCredentialError(const std::string& err) {
    return err.find("401") != std::string::npos ||
           err.find("403") != std::string::npos;
}

bool WebDAVClient::isMediaExtension(const std::string& filename) {
    static const std::vector<std::string> exts = {
        ".mp4", ".mkv", ".webm", ".mov", ".m4v", ".avi", ".flv", ".wmv",
        ".ts", ".m2ts", ".mpg", ".mpeg", ".rmvb", ".rm", ".3gp", ".ogv",
        ".flac", ".wav", ".ape", ".aiff", ".mp3", ".m4a", ".aac", ".ogg",
        ".opus", ".wma", ".mka", ".ac3", ".dts", ".iso"
    };
    std::string lower = filename;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    for (const auto& ext : exts) {
        if (lower.size() >= ext.size() &&
            lower.compare(lower.size() - ext.size(), ext.size(), ext) == 0) {
            return true;
        }
    }
    return false;
}

bool WebDAVClient::testConnection(const NetworkSource& source, std::string& err_msg) {
    if (source.url.empty()) {
        err_msg = "服务器地址不能为空";
        return false;
    }

    CURL* curl = curl_easy_init();
    if (!curl) {
        err_msg = "初始化网络客户端失败";
        return false;
    }

    std::string read_buffer;
    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Depth: 0");
    headers = curl_slist_append(headers, "Content-Type: application/xml; charset=utf-8");

    if (!source.username.empty()) {
        std::string auth_raw = source.username + ":" + source.password;
        std::string auth_header = "Authorization: Basic " + crypto::base64Encode(auth_raw);
        headers = curl_slist_append(headers, auth_header.c_str());
    }

    // PROPFIND 请求
    static const char* kPropfindXml =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
        "<D:propfind xmlns:D=\"DAV:\"><D:prop><D:resourcetype/></D:prop></D:propfind>";

    curl_easy_setopt(curl, CURLOPT_URL, source.url.c_str());
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PROPFIND");
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, kPropfindXml);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &read_buffer);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    applyTlsPolicy(curl, source);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "YiufPlayer/1.0");

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        err_msg = std::string("连接失败: ") + curl_easy_strerror(res);
        return false;
    }

    if (http_code == 401) {
        err_msg = "认证失败：用户名或密码错误 (HTTP 401)";
        return false;
    } else if (http_code == 403) {
        err_msg = "拒绝访问：无权限访问此目录 (HTTP 403)";
        return false;
    } else if (http_code == 404) {
        err_msg = "未找到服务：请检查 WebDAV 路径是否正确 (HTTP 404)";
        return false;
    } else if (http_code != 200 && http_code != 207) {
        err_msg = "服务器返回异常状态码: HTTP " + std::to_string(http_code);
        return false;
    }

    return true;
}

bool WebDAVClient::listDirectory(const NetworkSource& source,
                                const std::string& path,
                                std::vector<MediaItem>& out_items,
                                std::string& err_msg) {
    out_items.clear();

    if (source.url.empty()) {
        err_msg = "服务器地址为空";
        return false;
    }

    CURL* curl = curl_easy_init();
    if (!curl) {
        err_msg = "初始化网络客户端失败";
        return false;
    }

    // 拼接请求 URL
    std::string req_url = source.url;
    while (!req_url.empty() && req_url.back() == '/') {
        req_url.pop_back();
    }

    std::string sub = path;
    if (!sub.empty() && sub != "/") {
        if (sub.front() != '/') req_url += "/";
        req_url += sub;
    }
    // 目录以斜杠结尾
    if (req_url.back() != '/') {
        req_url += "/";
    }

    std::string read_buffer;
    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Depth: 1");
    headers = curl_slist_append(headers, "Content-Type: application/xml; charset=utf-8");

    if (!source.username.empty()) {
        std::string auth_raw = source.username + ":" + source.password;
        std::string auth_header = "Authorization: Basic " + crypto::base64Encode(auth_raw);
        headers = curl_slist_append(headers, auth_header.c_str());
    }

    static const char* kPropfindXml =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
        "<D:propfind xmlns:D=\"DAV:\">"
        "<D:prop><D:displayname/><D:resourcetype/><D:getcontentlength/>"
        "<D:getcontenttype/></D:prop></D:propfind>";

    curl_easy_setopt(curl, CURLOPT_URL, req_url.c_str());
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PROPFIND");
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, kPropfindXml);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &read_buffer);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    applyTlsPolicy(curl, source);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "YiufPlayer/1.0");

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        err_msg = std::string("网络请求错误: ") + curl_easy_strerror(res);
        return false;
    }

    if (http_code == 401) {
        err_msg = "认证失败，请检查账号密码 (HTTP 401)";
        return false;
    } else if (http_code != 200 && http_code != 207) {
        err_msg = "服务器返回错误状态码: HTTP " + std::to_string(http_code);
        return false;
    }

    // 解析 WebDAV XML 响应（tinyxml2；兼容命名空间前缀、XML 实体与畸形输入）
    if (!parsePropfindXml(read_buffer, sub, out_items, err_msg)) {
        return false;
    }

    return true;
}

std::string WebDAVClient::buildPlayUrl(const NetworkSource& source, const std::string& path) {
    if (path.empty()) return "";

    std::string base = source.url;
    while (!base.empty() && base.back() == '/') base.pop_back();

    std::string play_url;
    if (path.find("://") != std::string::npos) {
        play_url = path;
    } else {
        // 如果 path 已经包含完整的服务器路径（例如 /dav/movies/1.mkv）
        // 检查 base 的 host 根
        size_t scheme_pos = base.find("://");
        std::string host_root = base;
        if (scheme_pos != std::string::npos) {
            size_t path_pos = base.find('/', scheme_pos + 3);
            if (path_pos != std::string::npos) {
                host_root = base.substr(0, path_pos);
            }
        }

        if (!path.empty() && path.front() == '/') {
            play_url = host_root + path;
        } else {
            play_url = base + "/" + path;
        }
    }

    // 嵌入 Basic 认证凭证: http://user:pass@host:port/...
    if (!source.username.empty()) {
        size_t scheme_end = play_url.find("://");
        if (scheme_end != std::string::npos) {
            // 确保还没有 @
            size_t next_slash = play_url.find('/', scheme_end + 3);
            std::string auth_part = play_url.substr(scheme_end + 3,
                (next_slash == std::string::npos ? play_url.size() : next_slash) - (scheme_end + 3));

            if (auth_part.find('@') == std::string::npos) {
                std::string scheme = play_url.substr(0, scheme_end + 3);
                std::string rest = play_url.substr(scheme_end + 3);
                play_url = scheme + source.username + ":" + source.password + "@" + rest;
            }
        }
    }

    return play_url;
}

#else  // ANDROID：无 libcurl，提供可链接的桩实现

// Android 首版不提供网络存储浏览（见 android/README.md 的「已知限制」）。
// 这里保留同名签名，让界面层能正常编译与链接，并在运行时给出明确提示，
// 而不是让整个 APK 编不出来。
//
// 所有方法都返回 false / 空串，UI 会走到既有的错误分支显示
// 「无法访问此目录」，用户能看到「当前平台不支持」而不是无声失败。

bool WebDAVClient::listDirectory(const NetworkSource&, const std::string&,
                                 std::vector<MediaItem>& out_items,
                                 std::string& err_msg) {
    out_items.clear();
    err_msg = "当前平台（Android）暂不支持网络存储：未链接 libcurl";
    return false;
}

bool WebDAVClient::testConnection(const NetworkSource&, std::string& err_msg) {
    err_msg = "当前平台（Android）暂不支持网络存储：未链接 libcurl";
    return false;
}

bool WebDAVClient::parsePropfindXml(const std::string&, const std::string&,
                                    std::vector<MediaItem>& out_items,
                                    std::string& err_msg) {
    out_items.clear();
    err_msg = "当前平台（Android）暂不支持网络存储：未链接 libcurl";
    return false;
}

std::string WebDAVClient::buildPlayUrl(const NetworkSource&, const std::string&) {
    return "";
}

std::string WebDAVClient::urlDecode(const std::string& in) { return in; }

std::string WebDAVClient::urlEncode(const std::string& in) { return in; }

// Android 上 WebDAV 整体不可用（未链接 curl），但 network_browser_activity
// 仍会调用这个函数判断是否需要给「编辑账号」入口。
//
// **这个桩是补上去的。** 原本这一段只保留了 listDirectory / testConnection /
// buildPlayUrl / urlDecode / urlEncode 五个桩，漏了 isCredentialError ——
// Android 链接立刻失败：
//
//   ld.lld: error: undefined symbol:
//     muvik::WebDAVClient::isCredentialError(const std::string&)
//
// 这个缺陷只在 Android 链接期暴露，桌面/Linux 构建都看不到（那边有真实实现）。
// 是推送后跑 CI 才发现的。
bool WebDAVClient::isCredentialError(const std::string& err) {
    // 平台不支持，不存在「凭据失效」这回事。
    (void)err;
    return false;
}

#endif  // !defined(ANDROID)

} // namespace muvik
