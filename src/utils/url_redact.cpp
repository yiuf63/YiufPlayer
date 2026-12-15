#include "utils/url_redact.hpp"

#include <string>

namespace muvik {

std::string redactUrlCredentials(const std::string& url) {
    const size_t scheme_end = url.find("://");
    if (scheme_end == std::string::npos) return url;   // 本地路径：不动

    const size_t host_start = scheme_end + 3;
    // 凭据只在 authority 段里（到第一个 / ? # 为止）
    size_t authority_end = url.find_first_of("/?#", host_start);
    if (authority_end == std::string::npos) authority_end = url.size();

    const size_t at = url.rfind('@', authority_end);
    if (at == std::string::npos || at < host_start) return url;  // 没有凭据

    // 保留 scheme 与 `@` 之后的主机，把中间那截换成 ***
    return url.substr(0, host_start) + "***@" + url.substr(at + 1);
}

} // namespace muvik
