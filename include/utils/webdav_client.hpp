#pragma once

#include "model/network_source.hpp"
#include "model/media_item.hpp"

#include <string>
#include <vector>

namespace muvik {

class WebDAVClient {
public:
    // 测试网络连接与账号认证
    static bool testConnection(const NetworkSource& source, std::string& err_msg);

    // 列出指定路径下的文件与子文件夹
    static bool listDirectory(const NetworkSource& source,
                              const std::string& path,
                              std::vector<MediaItem>& out_items,
                              std::string& err_msg);

    // 将媒体路径解析为 libmpv 可直接播放的串流 URL（嵌入凭证）
    static std::string buildPlayUrl(const NetworkSource& source, const std::string& path);

    // 辅助工具：URL 百分号编解码
    static std::string urlDecode(const std::string& in);
    static std::string urlEncode(const std::string& in);

    // 错误是否属于「凭据问题」（401/403）。
    //
    // 用途：决定要不要给用户「编辑账号」这个操作。网络不通时改密码
    // 没有意义，摆出这个选项只会让人往错的方向排查。
    //
    // 判据用 HTTP 状态码而不是错误文案里的中文关键字 ——
    // 文案会随界面语言变，状态码不会。
    static bool isCredentialError(const std::string& err);

    // 解析 WebDAV PROPFIND 的 multistatus XML 响应。
    // 单独暴露便于单元测试直接喂 fixture（空格/中文/&amp;、无前缀、
    // 空目录、畸形 XML 等）。
    static bool parsePropfindXml(const std::string& xml,
                                 const std::string& request_subpath,
                                 std::vector<MediaItem>& out_items,
                                 std::string& err_msg);

private:
    static bool isMediaExtension(const std::string& filename);
};

} // namespace muvik
