// 单元测试：网络存储源与 WebDAV 客户端
#include "model/network_source.hpp"
#include "utils/webdav_client.hpp"
#include "test_framework.hpp"

#include <cstdlib>
#include <filesystem>
#include <sys/stat.h>

using namespace muvik;

int main() {
    TEST_SUITE();
    setenv("XDG_CONFIG_HOME", "/tmp/muvik_test_netsrc", 1);
    std::filesystem::remove_all("/tmp/muvik_test_netsrc");

    auto& store = NetworkSourceStore::getInstance();
    store.clear();

    TEST_BEGIN("网络源模型 / 基础 CRUD");
    CHECK_EQ(store.getSources().size(), 0, "初始网络源列表为空");

    NetworkSource src1;
    src1.id = "net_test_1";
    src1.name = "我的群晖 NAS";
    src1.type = NetworkSourceType::WebDAV;
    src1.url = "http://192.168.1.100:5005";
    src1.username = "admin";
    src1.password = "secret123";
    src1.root_path = "/";

    CHECK_TRUE(store.addSource(src1), "添加网络源成功");
    CHECK_EQ(store.getSources().size(), 1, "源数量为 1");

    NetworkSource found;
    CHECK_TRUE(store.getSource("net_test_1", found), "查找源成功");
    CHECK_EQ(found.name, std::string("我的群晖 NAS"), "源名称一致");
    CHECK_EQ(found.url, std::string("http://192.168.1.100:5005"), "URL 一致");
    CHECK_EQ(found.typeString(), std::string("WebDAV"), "类型正确");

    // 更新源
    found.name = "群晖 NAS (修改)";
    CHECK_TRUE(store.updateSource(found), "更新源成功");

    NetworkSource found2;
    CHECK_TRUE(store.getSource("net_test_1", found2), "重新获取源成功");
    CHECK_EQ(found2.name, std::string("群晖 NAS (修改)"), "更新生效");

    TEST_BEGIN("网络源模型 / 持久化");
    store.save();
    store.clearInMemory();
    CHECK_EQ(store.getSources().size(), 0, "内存清空后源数量为 0");
    store.load();
    CHECK_EQ(store.getSources().size(), 1, "重新加载后恢复源数据");
    CHECK_TRUE(store.getSource("net_test_1", found), "恢复后查找到指定源");
    CHECK_EQ(found.name, std::string("群晖 NAS (修改)"), "持久化数据一致");

    // ── 凭据文件权限必须是 0600 ──
    //
    // **实测（第 199 轮）**：`network_sources.json` / `plugin_config.dat` /
    // `history.dat` 都是默认 umask 下的 0644 —— 同机其他用户能读到
    // NAS 密码与插件 API key。
    //
    // 判据：save() 之后 stat 文件的 mode，组与其他用户位必须为 0。
    TEST_BEGIN("网络源模型 / 凭据文件权限收紧");
    {
        struct stat st{};
        const std::string f = "/tmp/muvik_test_netsrc/yiufplayer/network_sources.json";
        CHECK_TRUE(::stat(f.c_str(), &st) == 0, "配置文件存在");
        const bool owner_only = (st.st_mode & (S_IRWXG | S_IRWXO)) == 0;
        CHECK_TRUE(owner_only, "network_sources.json 仅属主可读写（无组/其他权限）");
        CHECK_TRUE((st.st_mode & S_IRUSR) != 0, "属主可读");
    }

    // 删除源
    CHECK_TRUE(store.removeSource("net_test_1"), "删除源成功");
    CHECK_EQ(store.getSources().size(), 0, "删除后数量为 0");

    // ── 错误分类（决定给用户哪个恢复动作）──
    //
    // 交接文档 05-providers.md 要求：断网给「重试 / 返回来源」，
    // 凭据失效给「编辑账号」。分类错了会让用户往错的方向排查 ——
    // 网络不通时提示「改密码」是最典型的误导。
    TEST_BEGIN("WebDAVClient / 错误分类");
    {
        // webdav_client 实际生成的文案（见其 401/403 分支）
        CHECK_TRUE(WebDAVClient::isCredentialError(
                       "认证失败：用户名或密码错误 (HTTP 401)"),
                   "401 判为凭据问题");
        CHECK_TRUE(WebDAVClient::isCredentialError("权限不足 (HTTP 403)"),
                   "403 判为凭据问题");
        CHECK_TRUE(WebDAVClient::isCredentialError("HTTP 401"), "只含状态码也能识别");

        // 这几类不该提示「编辑账号」
        CHECK_FALSE(WebDAVClient::isCredentialError(
                        "连接失败: Could not resolve host"),
                    "DNS 解析失败不是凭据问题");
        CHECK_FALSE(WebDAVClient::isCredentialError(
                        "连接失败: Connection refused"),
                    "连接被拒不是凭据问题");
        CHECK_FALSE(WebDAVClient::isCredentialError("服务器地址不能为空"),
                    "配置缺失不是凭据问题");
        CHECK_FALSE(WebDAVClient::isCredentialError(""), "空错误串不误判");
    }

    TEST_BEGIN("WebDAVClient / URL 编解码");
    std::string orig = "电影 2024 [4K]/The Matrix.mkv";
    std::string encoded = WebDAVClient::urlEncode(orig);
    CHECK_CONTAINS(encoded, "%20", "空格编码为 %20");
    std::string decoded = WebDAVClient::urlDecode(encoded);
    CHECK_EQ(decoded, orig, "URL 编解码可逆");

    TEST_BEGIN("WebDAVClient / 播放 URL 构建");
    NetworkSource dav_src;
    dav_src.url = "http://192.168.1.50:5244/dav";
    dav_src.username = "alice";
    dav_src.password = "p@ss";

    std::string play_url = WebDAVClient::buildPlayUrl(dav_src, "/dav/movies/film.mp4");
    CHECK_CONTAINS(play_url, "http://alice:p@ss@192.168.1.50:5244/dav/movies/film.mp4",
                   "播放 URL 自动注入账号密码");

    // 无账号时的 URL
    NetworkSource anon_src;
    anon_src.url = "http://192.168.1.50:8080";
    std::string anon_url = WebDAVClient::buildPlayUrl(anon_src, "video.mkv");
    CHECK_EQ(anon_url, std::string("http://192.168.1.50:8080/video.mkv"),
             "无账号时生成干净的 URL");

    TEST_BEGIN("WebDAVClient / PROPFIND XML 解析");
    {
        // 含空格、中文、XML 实体（&amp;）、无前缀标签、空目录与自身项。
        const std::string xml =
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
            "<multistatus xmlns=\"DAV:\">\n"
            "  <response>"
            "    <href>/dav/movies/</href>"
            "    <propstat><prop>"
            "      <displayname>movies</displayname>"
            "      <resourcetype><collection/></resourcetype>"
            "    </prop></propstat>"
            "  </response>\n"
            "  <response>"
            "    <href>/dav/movies/My%20Movie%20%26%20More.mp4</href>"
            "    <propstat><prop>"
            "      <displayname>My Movie &amp; More.mp4</displayname>"
            "      <resourcetype/>"
            "      <getcontentlength>12345</getcontentlength>"
            "    </prop></propstat>"
            "  </response>\n"
            "  <response>"
            "    <href>/dav/movies/%E7%94%B5%E5%BD%B1/</href>"
            "    <propstat><prop>"
            "      <displayname>电影</displayname>"
            "      <resourcetype><collection/></resourcetype>"
            "    </prop></propstat>"
            "  </response>\n"
            "  <response>"
            "    <href>/dav/movies/readme.txt</href>"
            "    <propstat><prop>"
            "      <displayname>readme.txt</displayname>"
            "      <resourcetype/>"
            "      <getcontentlength>9</getcontentlength>"
            "    </prop></propstat>"
            "  </response>\n"
            "</multistatus>";
        std::vector<MediaItem> items;
        std::string err;
        CHECK_TRUE(WebDAVClient::parsePropfindXml(xml, "/dav/movies/", items, err),
                   "无命名空间前缀的 multistatus 可解析");
        CHECK_EQ(items.size(), (size_t)2, "跳过自身与非媒体文件，剩 2 项");
        if (items.size() >= 2) {
            bool has_movie = false, has_dir = false;
            for (const auto& it : items) {
                if (it.type == MediaType::Video && it.name == "My Movie & More.mp4") {
                    has_movie = true;
                    CHECK_EQ(it.size, (int64_t)12345, "文件大小正确");
                }
                if (it.type == MediaType::Directory && it.name == "电影") has_dir = true;
            }
            CHECK_TRUE(has_movie, "XML 实体 &amp; 被解码为 &，空格与 %20 均还原");
            CHECK_TRUE(has_dir, "中文 href 百分号解码正确");
        }

        // 空目录（只有自身项）
        std::vector<MediaItem> empty_items;
        const std::string empty_xml =
            "<D:multistatus xmlns:D=\"DAV:\"><D:response>"
            "<D:href>/dav/empty/</D:href><D:propstat><D:prop>"
            "<D:resourcetype><D:collection/></D:resourcetype>"
            "</D:prop></D:propstat></D:response></D:multistatus>";
        CHECK_TRUE(WebDAVClient::parsePropfindXml(empty_xml, "/dav/empty/",
                                                  empty_items, err),
                   "空目录响应可解析");
        CHECK_EQ(empty_items.size(), (size_t)0, "空目录不产生条目");

        // 任意命名空间前缀（lp1:）与最后一项恰好收尾（无尾部字节）
        std::vector<MediaItem> prefixed;
        const std::string prefixed_xml =
            "<lp1:multistatus xmlns:lp1=\"DAV:\"><lp1:response>"
            "<lp1:href>/dav/</lp1:href><lp1:propstat><lp1:prop>"
            "<lp1:resourcetype><lp1:collection/></lp1:resourcetype>"
            "</lp1:prop></lp1:propstat></lp1:response>"
            "<lp1:response><lp1:href>/dav/last.mp4</lp1:href>"
            "<lp1:propstat><lp1:prop><lp1:displayname>last.mp4</lp1:displayname>"
            "<lp1:resourcetype/><lp1:getcontentlength>77</lp1:getcontentlength>"
            "</lp1:prop></lp1:propstat></lp1:response></lp1:multistatus>";
        CHECK_TRUE(WebDAVClient::parsePropfindXml(prefixed_xml, "/dav/",
                                                  prefixed, err),
                   "任意命名空间前缀可解析");
        CHECK_EQ(prefixed.size(), (size_t)1, "最后一项未被截断（旧实现会越界）");
        if (!prefixed.empty()) {
            CHECK_EQ(prefixed[0].name, std::string("last.mp4"), "最后一项名字正确");
            CHECK_EQ(prefixed[0].size, (int64_t)77, "最后一项大小正确");
        }

        // 畸形 XML：给出可读错误，而不是静默返回空列表
        std::vector<MediaItem> bad_items;
        err.clear();
        CHECK_FALSE(WebDAVClient::parsePropfindXml("<D:multistatus><D:response>",
                                                   "/", bad_items, err),
                    "畸形 XML 返回失败");
        CHECK_CONTAINS(err, std::string("XML"), "错误信息可读并指明 XML 格式");
        CHECK_TRUE(err.find("\n") == std::string::npos, "错误信息为单行可读文本");
    }

    TEST_BEGIN("WebDAVClient / 真实测试服务（如果可用）");
    const char* dav_env = std::getenv("MUVIK_TEST_DAV");
    if (dav_env && dav_env[0]) {
        NetworkSource live_src;
        live_src.id = "live_test";
        live_src.name = "Live Test";
        live_src.url = dav_env;
        live_src.username = "u";
        live_src.password = "p";

        std::string err;
        bool ok = WebDAVClient::testConnection(live_src, err);
        CHECK_TRUE(ok, "连接测试服务器成功");

        std::vector<MediaItem> items;
        bool list_ok = WebDAVClient::listDirectory(live_src, "/", items, err);
        CHECK_TRUE(list_ok, "读取根目录成功");
        CHECK_FALSE(items.empty(), "读取到目录或文件");

        // 测试错误凭证
        live_src.password = "wrong";
        bool bad_ok = WebDAVClient::testConnection(live_src, err);
        CHECK_FALSE(bad_ok, "错误密码应当连接失败");
        CHECK_CONTAINS(err, "401", "错误信息包含 401");
    }

    // ── TLS 证书校验：默认必须校验（第 196 轮）──
    //
    // 原实现两处无条件 `CURLOPT_SSL_VERIFYPEER=0`，等于对任意证书放行；
    // WebDAV 请求带 Basic Auth 凭据，中间人可直取账号密码。
    //
    // 现在：默认校验；只有 `insecure_tls = true`（用户在添加对话框里
    // 显式勾选「允许自签名证书」）才跳过。
    //
    // 判据用**自签名 HTTPS 测试服务**：同一地址、同一凭据，
    //   · insecure_tls = false → 必须失败
    //   · insecure_tls = true  → 必须成功
    // 两个方向都验，证明「拒绝」不是因为服务没起或地址写错。
    TEST_BEGIN("WebDAVClient / TLS 证书校验");
    {
        const char* tls_env = std::getenv("MUVIK_TEST_DAV_TLS");
        if (tls_env && tls_env[0]) {
            NetworkSource tls_src;
            tls_src.id = "tls_test";
            tls_src.name = "TLS Test";
            tls_src.url = tls_env;
            tls_src.username = "u";
            tls_src.password = "p";
            tls_src.insecure_tls = false;

            std::string err;
            bool strict_ok = WebDAVClient::testConnection(tls_src, err);
            CHECK_FALSE(strict_ok,
                        "默认应当拒绝自签名证书（证书校验开启）");
            // curl 的证书错误码/文案，确认失败原因确实是 TLS 而不是别处
            CHECK_TRUE(err.find("SSL") != std::string::npos ||
                       err.find("certificate") != std::string::npos ||
                       err.find("CERT") != std::string::npos,
                       "失败原因是证书校验，而不是网络错误");

            tls_src.insecure_tls = true;
            err.clear();
            bool loose_ok = WebDAVClient::testConnection(tls_src, err);
            CHECK_TRUE(loose_ok,
                       "显式开启 insecure_tls 后能连上自签名服务");

            // 列表接口走的是另一处 curl 调用，同样要受策略控制
            std::vector<MediaItem> items;
            tls_src.insecure_tls = false;
            err.clear();
            bool strict_list = WebDAVClient::listDirectory(tls_src, "/", items, err);
            CHECK_FALSE(strict_list, "listDirectory 默认也拒绝自签名证书");
        } else {
            // 没有 openssl / 服务没起：不静默跳过，明确打印
            printf("  [skip] MUVIK_TEST_DAV_TLS 未设置，跳过 TLS 校验用例\n");
        }
    }

    TEST_END();
    return TEST_SUMMARY();
}
