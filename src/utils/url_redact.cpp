#include "utils/url_redact.hpp"

#include <string>

namespace muvik {

namespace {

// query 里哪些参数名算敏感（大小写不敏感，含子串匹配）。
//
// 插件常用 `?api_key=...`、网盘直链常带 `?sign=...&token=...`，
// 这些和 `user:pass@` 一样不该进日志。
bool isSensitiveParam(const std::string& key) {
    std::string k;
    k.reserve(key.size());
    for (char c : key) {
        k += (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    }
    static const char* kNeedles[] = {
        "api_key", "apikey", "api-key", "token", "access_token",
        "refresh_token", "secret", "password", "passwd", "pwd",
        "sign", "signature", "auth", "credential", "key",
    };
    for (const char* n : kNeedles) {
        if (k.find(n) != std::string::npos) return true;
    }
    return false;
}

// 把 query 里敏感参数的值换成 ***，其余保持原样。
// 返回空串表示「没有任何改动」。
std::string redactQuery(const std::string& query) {
    std::string out;
    size_t pos = 0;
    bool changed = false;
    while (pos <= query.size()) {
        size_t amp = query.find('&', pos);
        const std::string part = query.substr(
            pos, amp == std::string::npos ? std::string::npos : amp - pos);
        size_t eq = part.find('=');
        if (eq != std::string::npos && isSensitiveParam(part.substr(0, eq))) {
            out += part.substr(0, eq) + "=***";
            changed = true;
        } else {
            out += part;
        }
        if (amp == std::string::npos) break;
        out += '&';
        pos = amp + 1;
    }
    return changed ? out : std::string();
}

} // namespace

std::string redactUrlCredentials(const std::string& url) {
    const size_t scheme_end = url.find("://");
    if (scheme_end == std::string::npos) return url;   // 本地路径：不动

    std::string result = url;

    // ① authority 里的 `user:pass@`
    const size_t host_start = scheme_end + 3;
    size_t authority_end = result.find_first_of("/?#", host_start);
    if (authority_end == std::string::npos) authority_end = result.size();
    const size_t at = result.rfind('@', authority_end);
    if (at != std::string::npos && at >= host_start) {
        result = result.substr(0, host_start) + "***@" + result.substr(at + 1);
    }

    // ② query 里的敏感参数（api_key / token / sign …）
    const size_t q = result.find('?');
    if (q != std::string::npos) {
        const size_t hash = result.find('#', q);
        const std::string query = result.substr(
            q + 1, hash == std::string::npos ? std::string::npos : hash - q - 1);
        const std::string red = redactQuery(query);
        if (!red.empty()) {
            result = result.substr(0, q + 1) + red +
                     (hash == std::string::npos ? "" : result.substr(hash));
        }
    }
    return result;
}

} // namespace muvik
