#include <memory>
#include <mutex>
#include <string>
#include <set>
#include <vector>

#include <nlohmann/json.hpp>
#include "plugin/plugin_manager.hpp"
#include "plugin/js_plugin.hpp"
#include "plugin/muvik_plugin_abi.h"
#include "utils/app_paths.hpp"
#include "utils/url_redact.hpp"
#include "plugin/plugin_config_store.hpp"
#include <borealis/core/logger.hpp>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
namespace {
void* muvik_dlopen(const char* path) {
    return reinterpret_cast<void*>(LoadLibraryA(path));
}
void* muvik_dlsym(void* handle, const char* name) {
    return reinterpret_cast<void*>(reinterpret_cast<void*>(
        GetProcAddress(reinterpret_cast<HMODULE>(handle), name)));
}
void muvik_dlclose(void* handle) {
    if (handle) FreeLibrary(reinterpret_cast<HMODULE>(handle));
}
const char* muvik_dlerror() {
    static thread_local char buf[64];
    std::snprintf(buf, sizeof(buf), "LoadLibrary error %lu",
                  static_cast<unsigned long>(GetLastError()));
    return buf;
}
} // namespace
#define dlopen(path, flags) muvik_dlopen(path)
#define dlsym(handle, name) muvik_dlsym(handle, name)
#define dlclose(handle) muvik_dlclose(handle)
#define dlerror() muvik_dlerror()
#ifndef RTLD_NOW
#define RTLD_NOW 0
#endif
#ifndef RTLD_LOCAL
#define RTLD_LOCAL 0
#endif
#else
#include <dlfcn.h>
#endif
#if !defined(ANDROID)
// libcurl 只在桌面平台可用。Android 上首版不提供网络源插件，
// 见 host_http_request 的 stub 与 android/README.md 的“已知限制”。
#include <curl/curl.h>
#endif
#include <filesystem>
#include <cstring>
#include <cstdlib>
#include <mutex>
#include <set>
#include <vector>

namespace fs = std::filesystem;

namespace muvik {

// ---------------------------------------------------------------------------
// 宿主 API 实现
// ---------------------------------------------------------------------------

namespace {

void host_log(int level, const char* message) {
    if (!message) return;
    switch (level) {
        case 1:  brls::Logger::warning("plugin: {}", message); break;
        case 2:  brls::Logger::error("plugin: {}", message);   break;
        default: brls::Logger::info("plugin: {}", message);    break;
    }
}

// 当前正在初始化的插件 id。宿主回调需要它才能定位到该插件的配置。
// 插件是逐个加载并初始化的，因此这里用线程局部的简单状态即可。
static std::string g_current_plugin_id;

// 宿主配置回调：把请求转发到 PluginConfigStore。
// 注意：返回值只在下次调用前有效，与 ABI 约定一致
// （用 thread_local 缓冲避免跨调用生命周期问题）。
const char* host_get_config(const char* key) {
    if (!key) return nullptr;
    static thread_local std::string buffer;
    buffer = PluginConfigStore::getInstance().get(g_current_plugin_id, key);
    return buffer.empty() ? nullptr : buffer.c_str();
}

// ---------------------------------------------------------------------------
// HTTP：插件通过宿主发请求，无需自带网络栈。
// libcurl 采用 MIT/X 风格许可，允许闭源商业分发。
// ---------------------------------------------------------------------------

// libcurl 全局初始化只做一次（非线程安全，故用静态初始化包装）
#if !defined(ANDROID)
static void ensure_curl_global() {
    static std::once_flag once;
    std::call_once(once, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

struct CurlBuffer {
    char* data = nullptr;
    size_t size = 0;
};

static size_t curl_write_cb(char* ptr, size_t size, size_t nmemb, void* userdata) {
    size_t total = size * nmemb;
    CurlBuffer* buf = static_cast<CurlBuffer*>(userdata);
    char* grown = static_cast<char*>(realloc(buf->data, buf->size + total + 1));
    if (!grown) return 0; // 内存不足，让 curl 中止
    buf->data = grown;
    memcpy(buf->data + buf->size, ptr, total);
    buf->size += total;
    buf->data[buf->size] = '\0';
    return total;
}

#endif  // !defined(ANDROID)：curl 辅助函数仅桌面平台需要

muvik_status host_http_request(const char* method, const char* url,
                              const char* headers, const char* body,
                              char** out_body, size_t* out_len) {
    if (out_body) *out_body = nullptr;
    if (out_len) *out_len = 0;
    if (!url || !*url) return MUVIK_ERR_GENERIC;

#if defined(ANDROID)
    // Android 版本暂不链接 libcurl（NDK 不提供系统 curl，
    // 需要自行交叉编译）。网络源插件与在线刮削在此平台不可用，
    // 但本地媒体浏览/播放不受影响。
    // 返回明确的错误码，让插件 UI 显示「不支持」而不是静默超时。
    (void)method; (void)headers; (void)body;
    brls::Logger::warning("Android：网络请求不可用（未链接 libcurl）: {}",
                          redactUrlCredentials(url));
    return MUVIK_ERR_NOT_AVAILABLE;
#else

    // 安全限制：只允许 http/https，避免插件读取本地文件（file://）等
    if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0) {
        brls::Logger::warning("插件 HTTP 请求被拒绝（仅允许 http/https）: {}",
                              redactUrlCredentials(url));
        return MUVIK_ERR_GENERIC;
    }

    ensure_curl_global();

    CURL* curl = curl_easy_init();
    if (!curl) return MUVIK_ERR_GENERIC;

    CurlBuffer buf;
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &buf);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "YiufPlayer/1.0");
    // 屏蔽进度输出
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 1L);

    struct curl_slist* header_list = nullptr;
    if (headers && *headers) {
        // 支持 "K: V\r\nK2: V2" 形式
        std::string hs(headers);
        size_t pos = 0;
        while (pos < hs.size()) {
            size_t nl = hs.find('\n', pos);
            std::string line = hs.substr(pos, (nl == std::string::npos) ? std::string::npos : nl - pos);
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            if (!line.empty()) header_list = curl_slist_append(header_list, line.c_str());
            if (nl == std::string::npos) break;
            pos = nl + 1;
        }
        if (header_list) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, header_list);
    }

    std::string m = method ? method : "GET";
    if (m == "POST") {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        if (body) {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)strlen(body));
        }
    } else if (m != "GET") {
        // PUT / DELETE / HEAD 等
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, m.c_str());
        if (body) {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)strlen(body));
        }
    }

    CURLcode rc = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

    if (header_list) curl_slist_free_all(header_list);
    curl_easy_cleanup(curl);

    if (rc != CURLE_OK) {
        brls::Logger::warning("插件 HTTP 失败 ({}): {}",
                              redactUrlCredentials(url),
                              curl_easy_strerror(rc));
        free(buf.data);
        if (rc == CURLE_OPERATION_TIMEDOUT || rc == CURLE_COULDNT_CONNECT ||
            rc == CURLE_COULDNT_RESOLVE_HOST) {
            return MUVIK_ERR_NETWORK;
        }
        return MUVIK_ERR_GENERIC;
    }

    if (http_code == 401 || http_code == 403) {
        free(buf.data);
        return MUVIK_ERR_AUTH;
    }

    if (out_body) *out_body = buf.data;
    if (out_len) *out_len = buf.size;
    return MUVIK_OK;
#endif  // !defined(ANDROID)
}

void host_free_buffer(char* buffer) {
    free(buffer);
}

// 全局宿主 API 表，生命周期长于所有插件
static muvik_host_api g_host_api = {
    &host_log,
    &host_get_config,
    &host_http_request,
    &host_free_buffer,
};

} // namespace

// ---------------------------------------------------------------------------
// PluginManager
// ---------------------------------------------------------------------------

PluginManager& PluginManager::getInstance() {
    static PluginManager instance;
    return instance;
}

std::string PluginManager::getSteamAppId() const {
    // 唯一实现在 AppPaths::steamAppId()，避免两处各读一遍环境变量
    //（第 232 轮：主题扫描曾用硬编码默认值，env 覆盖不生效）。
    return AppPaths::steamAppId();
}

std::vector<std::string> PluginManager::getWorkshopSearchPaths() const {
    return AppPaths::workshopSearchPaths(getSteamAppId());
}

std::vector<std::string> PluginManager::getDlcSearchPaths() const {
    std::vector<std::string> paths;
    const char* env_dlc = std::getenv("STEAM_DLC_PATH");
    if (!env_dlc || !*env_dlc) env_dlc = std::getenv("MUVIK_DLC_DIR");
    if (env_dlc && *env_dlc) {
        if (fs::exists(env_dlc)) paths.push_back(env_dlc);
    }

    std::string home = AppPaths::homeDir();
    // **目录名必须与实际安装目录一致。**
    //
    // Steam 上 `steamapps/common/<目录名>` 的目录名默认取 App 名称。
    // 本项目 2026-10 从 Muvik 改名为 Yiuf Player，但这里还留着旧名 ——
    // 用户装了 DLC 也找不到（表现为「DLC 装了但界面里没有」）。
    //
    // 保留旧名作为回退：已经装过旧版本的用户目录仍是 Muvik。
    std::vector<std::string> candidates = {
        "dlc",
        "./dlc",
        home + "/.local/share/Steam/steamapps/common/Yiuf Player/dlc",
        home + "/.steam/steam/steamapps/common/Yiuf Player/dlc",
        home + "/Library/Application Support/Steam/steamapps/common/Yiuf Player/dlc",
        // 旧名回退（2026-10 之前安装的）
        home + "/.local/share/Steam/steamapps/common/Muvik/dlc",
        home + "/.steam/steam/steamapps/common/Muvik/dlc",
        home + "/Library/Application Support/Steam/steamapps/common/Muvik/dlc",
        home + "/Library/Application Support/Steam/steamapps/common/Muvik/dlc",
    };
    for (const auto& c : candidates) {
        if (fs::exists(c) && std::find(paths.begin(), paths.end(), c) == paths.end()) {
            paths.push_back(c);
        }
    }
    if (!paths.empty()) {
        // 可观测性：目录探测结果此前完全不可见 ——
        // 界面只显示「已检测到 / 未检测到」，出问题时无法判断
        // 是路径算错了还是目录真的不存在。
        brls::Logger::info("[DLC] 检测到 {} 个候选目录，首个: {}",
                           paths.size(), paths.front());
    }
    return paths;
}

namespace {
std::string lowerStr(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool looksLikeExamplePlugin(const std::string& id, const std::string& name) {
    const std::string lid = lowerStr(id);
    const std::string lname = lowerStr(name);
    auto has = [](const std::string& hay, const char* needle) {
        return hay.find(needle) != std::string::npos;
    };
    return has(lid, "demo") || has(lid, "example") || has(lid, "template") ||
           has(lname, "demo") || has(lname, "example") || has(lname, "template") ||
           has(name, "示例") || has(name, "模板");
}
} // namespace

bool PluginManager::loadPlugin(const std::string& file_path, PluginSourceType source, const std::string& workshop_id) {
    if (file_path.empty()) return false;

    // 加锁：本函数会读 plugins_（去重）并写 plugins_ / js_plugins_。
    // 它是 public 的，而且 loadAll() 在网络线程里被调用（门户上传插件后热重载），
    // 与主线程的 getPlugins()/getScraperPluginPaths() 并发就会撞上
    // vector 扩容 —— 另一个线程遍历到的是已释放的旧缓冲区。
    // 锁是 recursive 的，loadAll 持锁再调本函数不会自死锁。
    std::lock_guard<std::recursive_mutex> lock(plugins_mutex_);

    // 防止重复加载同一插件
    for (const auto& p : plugins_) {
        if (p.path == file_path) return false;
    }

    std::error_code ec;
    // 1. 优先检测是否为现代 JS 插件目录
    if (fs::is_directory(file_path, ec)) {
        if (fs::exists(file_path + "/manifest.json", ec)) {
            std::string err;
            auto js_plug = JSPlugin::loadFromDirectory(file_path, &err);
            if (!js_plug) {
                brls::Logger::warning("加载 JS 插件目录失败 {}: {}", file_path, err);
                return false;
            }

            // 防止同 ID 插件重复加入
            for (const auto& p : plugins_) {
                if (p.id == js_plug->getId()) return false;
            }

            LoadedPlugin info;
            info.path = file_path;
            info.id = js_plug->getId();
            info.name = js_plug->getName();
            info.version = js_plug->getVersion();
            info.author = js_plug->getAuthor();
            info.description = js_plug->getDescription();
            info.is_js_plugin = true;
            info.has_video_source = js_plug->hasMediaStream() || js_plug->hasStorage();
            info.has_scraper = js_plug->hasScraper();
            info.has_storage = js_plug->hasStorage();
            info.is_example = looksLikeExamplePlugin(info.id, info.name);
            info.source_type = source;
            info.workshop_item_id = workshop_id;
            if (source == PluginSourceType::Workshop) {
                info.source_badge = "[创意工坊]";
            } else if (source == PluginSourceType::DLC) {
                info.source_badge = "[DLC]";
            } else {
                info.source_badge = "[本地]";
            }

            // JS 插件这条分支原本**完全不打印加载日志** ——
            // 于是「创意工坊订阅的插件有没有被加载」从外部不可见，
            // verify_ui 也只能靠界面像素猜。
            // 这里复用已有的 source_badge（本地/创意工坊/DLC）。
            brls::Logger::info(
                "已加载插件: {} v{} {} [{}] (JS)",
                info.name, info.version, info.source_badge, info.id);
            if (source == PluginSourceType::Workshop) {
                // 订阅 ID 是 Steam 侧的标识，卸载/排查时要用
                brls::Logger::info("  └ 创意工坊订阅 ID: {}", workshop_id);
            }
            js_plugins_[file_path] = js_plug;
            js_plugins_[info.id] = js_plug;
            plugins_.push_back(std::move(info));
            return true;
        }
        return false;
    }

    // 2. 原生 C 动态库加载保护：
    // 根据安全架构约束，原生 C 动态库插件默认已禁用，仅在显式配置时作为兼容过渡。
    const char* env_native = std::getenv("MUVIK_ENABLE_NATIVE_PLUGINS");
    if (!env_native || strcmp(env_native, "1") != 0) {
        brls::Logger::info("跳过原生 C 插件 {}：默认已禁用（需设置 MUVIK_ENABLE_NATIVE_PLUGINS=1 启用）", file_path);
        return false;
    }

    void* handle = dlopen(file_path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        const char* err = dlerror();
        brls::Logger::warning("插件加载失败 {}: {}", file_path, err ? err : "unknown");
        return false;
    }

    // 只认固定入口符号，避免误加载普通动态库
    auto entry = reinterpret_cast<muvik_plugin_entry_fn>(
        dlsym(handle, MUVIK_PLUGIN_ENTRY_SYMBOL));
    if (!entry) {
        brls::Logger::warning("跳过 {}：未导出 {}（非 Yiuf Player 插件或版本过旧）",
                              file_path, MUVIK_PLUGIN_ENTRY_SYMBOL);
        dlclose(handle);
        return false;
    }

    const muvik_plugin_descriptor* desc = entry();
    if (!desc) {
        brls::Logger::warning("跳过 {}：插件入口返回空", file_path);
        dlclose(handle);
        return false;
    }

    // ABI 版本校验：不匹配直接拒绝，避免内存布局错位引发崩溃
    if (desc->abi_version != MUVIK_ABI_VERSION) {
        brls::Logger::error(
            "跳过 {}：ABI 版本不匹配（插件 {}，宿主 {}）",
            file_path, desc->abi_version, MUVIK_ABI_VERSION);
        dlclose(handle);
        return false;
    }

    LoadedPlugin info;
    info.path = file_path;
    info.name = desc->plugin_name ? desc->plugin_name : fs::path(file_path).stem().string();
    info.version = desc->plugin_version ? desc->plugin_version : "0.0.0";
    info.author = desc->plugin_author ? desc->plugin_author : "";
    info.has_video_source = desc->create_video_source != nullptr;
    info.has_scraper = desc->create_scraper != nullptr;
    info.is_example = looksLikeExamplePlugin(info.id, info.name);
    info.dl_handle = handle;
    info.source_type = source;
    info.workshop_item_id = workshop_id;
    if (source == PluginSourceType::Workshop) {
        info.source_badge = "[创意工坊]";
    } else if (source == PluginSourceType::DLC) {
        info.source_badge = "[DLC]";
    } else {
        info.source_badge = "[本地]";
    }

    // 让插件完成初始化（把宿主 API 与它自己的配置交给它）
    auto init_source = [&desc, &info](const std::string& plugin_id) {
        if (!desc->create_video_source) return;
        muvik_video_source* vs = desc->create_video_source();
        if (!vs) return;
        if (vs->init) {
            std::string cfg = PluginConfigStore::getInstance().toJson(plugin_id);
            g_current_plugin_id = plugin_id;
            muvik_status st = vs->init(vs->impl, cfg.c_str(), &g_host_api);
            g_current_plugin_id.clear();
            if (st != MUVIK_OK) {
                brls::Logger::warning("{} 的视频源初始化未完成（返回 {}）",
                                      info.name, (int)st);
            }
        }
        if (vs->destroy) vs->destroy(vs->impl);
    };

    // 插件 id 取自插件的 get_id，但 create 之前拿不到；
    // 先用库文件名作为初始 id，get_id 之后再校准一次。
    std::string plugin_id = fs::path(file_path).stem().string();
    init_source(plugin_id);

    plugins_.push_back(std::move(info));
    // 日志里带上**来源**，不只是能力。
    //
    // 原来只打「已加载插件: X v1.0 (视频源)」，看不出它是本地装的、
    // 创意工坊订阅的还是 DLC 带的。排查「插件从哪来」时只能猜，
    // 也无法从外部验证创意工坊这条链路是否真的接通了。
    const char* src_name = "本地";
    if (source == PluginSourceType::Workshop) src_name = "创意工坊";
    else if (source == PluginSourceType::DLC) src_name = "DLC";
    brls::Logger::info("已加载插件: {} v{} [{}{}{}{}]",
                       plugins_.back().name, plugins_.back().version,
                       src_name,
                       workshop_id.empty() ? "" : " 订阅ID=",
                       workshop_id,
                       plugins_.back().has_video_source ? " 视频源" : "",
                       plugins_.back().has_scraper ? " 刮削" : "");
    return true;
}

size_t PluginManager::loadAll(const std::string& plugins_dir) {
    // 与 getPlugins/unloadAll/listVideoSourceItems 用同一把锁：
    // loadAll 会 dlopen 并往 plugins_ 追加，与遍历方并发即数据竞争。
    std::lock_guard<std::recursive_mutex> lock(plugins_mutex_);
    size_t count = 0;

    auto tryLoadDir = [this, &count](const fs::path& dir, PluginSourceType source, const std::string& ws_id = "") {
        if (!fs::exists(dir)) return;

        // 如果该目录本身就是一个 JS 插件目录（含 manifest.json）
        if (fs::exists(dir / "manifest.json")) {
            if (loadPlugin(dir.string(), source, ws_id)) count++;
            return;
        }

        auto tryLoadFile = [this, &count, source, ws_id](const fs::path& p) {
            std::string ext = p.extension().string();
            if (ext != ".so" && ext != ".dylib" && ext != ".dll") return;
            if (loadPlugin(p.string(), source, ws_id)) count++;
        };

        try {
            for (const auto& entry : fs::directory_iterator(dir)) {
                if (entry.is_directory()) {
                    // 优先检查是否为 JS 插件目录
                    if (fs::exists(entry.path() / "manifest.json")) {
                        if (loadPlugin(entry.path().string(), source, ws_id)) count++;
                    } else {
                        // 普通子目录：扫描其中的原生动态库
                        std::error_code ec;
                        for (const auto& sub : fs::directory_iterator(entry.path(), ec)) {
                            if (ec) break;
                            if (sub.is_regular_file()) tryLoadFile(sub.path());
                        }
                    }
                } else if (entry.is_regular_file()) {
                    tryLoadFile(entry.path());
                }
            }
        } catch (const std::exception& e) {
            brls::Logger::error("扫描插件目录出错 {}: {}", dir.string(), e.what());
        }
    };

    if (!plugins_dir.empty()) {
        tryLoadDir(plugins_dir, PluginSourceType::Local);
        return count;
    }

    // 1. 扫描本地标准与掌机便携插件目录（自动去重真实路径）
    std::vector<std::string> search_dirs = {
        AppPaths::pluginsDir(),
        "./plugins",
        "plugins"
    };
    if (AppPaths::isTrimUI()) {
        search_dirs.push_back("/mnt/SDCARD/Apps/YiufPlayer/plugins");
    }
    const char* env_plug = std::getenv("MUVIK_PLUGINS_DIR");
    if (env_plug && *env_plug) {
        search_dirs.push_back(env_plug);
    }

    std::set<std::string> canonical_dirs;
    for (const auto& d : search_dirs) {
        std::error_code ec;
        if (!fs::exists(d, ec)) continue;
        fs::path canon = fs::canonical(d, ec);
        std::string canon_str = ec ? d : canon.string();
        if (canonical_dirs.insert(canon_str).second) {
            tryLoadDir(canon, PluginSourceType::Local);
        }
    }

    // 2. Steam 创意工坊订阅目录
    for (const auto& ws_path : getWorkshopSearchPaths()) {
        if (!fs::exists(ws_path)) continue;
        try {
            for (const auto& item_entry : fs::directory_iterator(ws_path)) {
                if (item_entry.is_directory()) {
                    std::string item_id = item_entry.path().filename().string();
                    tryLoadDir(item_entry.path(), PluginSourceType::Workshop, item_id);
                }
            }
        } catch (const std::exception& e) {
            brls::Logger::error("扫描创意工坊出错: {}", e.what());
        }
    }

    // 3. Steam DLC 扩展目录
    for (const auto& dlc_path : getDlcSearchPaths()) {
        if (!fs::exists(dlc_path)) continue;
        tryLoadDir(dlc_path, PluginSourceType::DLC);
    }

    return count;
}

std::vector<LoadedPlugin> PluginManager::getPlugins() const {
    std::lock_guard<std::recursive_mutex> lock(plugins_mutex_);
    return plugins_;   // 返回副本，调用方不会持有内部引用
}

void PluginManager::unloadAll() {
    std::lock_guard<std::recursive_mutex> lock(plugins_mutex_);
    js_plugins_.clear();
    for (auto& p : plugins_) {
        if (p.dl_handle) {
            dlclose(p.dl_handle);
            p.dl_handle = nullptr;
        }
    }
    plugins_.clear();
}

std::shared_ptr<JSPlugin> PluginManager::getJSPlugin(const std::string& path_or_id) const {
    std::lock_guard<std::recursive_mutex> lock(plugins_mutex_);
    auto it = js_plugins_.find(path_or_id);
    if (it != js_plugins_.end()) return it->second;
    for (const auto& kv : js_plugins_) {
        if (kv.second && (kv.second->getId() == path_or_id || kv.second->getDirectory() == path_or_id)) {
            return kv.second;
        }
    }
    return nullptr;
}

bool PluginManager::canSearch(const std::string& plugin_path_or_id) const {
    std::lock_guard<std::recursive_mutex> lock(plugins_mutex_);
    auto js_plug = getJSPlugin(plugin_path_or_id);
    if (js_plug) {
        return js_plug->hasSearch();
    }
    return false;
}

bool PluginManager::searchVideoSource(const std::string& plugin_path_or_id,
                                      const std::string& keyword,
                                      int page,
                                      std::vector<MediaItem>& out_items,
                                      bool& out_has_more,
                                      const std::string& scope_path) {
    out_items.clear();
    out_has_more = false;
    std::lock_guard<std::recursive_mutex> lock(plugins_mutex_);
    auto js_plug = getJSPlugin(plugin_path_or_id);
    if (js_plug) {
        return js_plug->search(keyword, page, out_items, out_has_more, scope_path);
    }
    return false;
}

bool PluginManager::loadStreamLinks(const std::string& plugin_path_or_id,
                                    const std::string& episode_id,
                                    PlayLinksResult& out_links) {
    std::lock_guard<std::recursive_mutex> lock(plugins_mutex_);
    auto js_p = getJSPlugin(plugin_path_or_id);
    if (js_p) {
        return js_p->loadLinks(episode_id, out_links);
    }
    return false;
}

bool PluginManager::resolvePlayUrl(const std::string& plugin_path_or_id,
                                   const std::string& path,
                                   StreamSource& out_source) {
    std::lock_guard<std::recursive_mutex> lock(plugins_mutex_);
    auto js_p = getJSPlugin(plugin_path_or_id);
    if (js_p) {
        return js_p->resolvePlayUrl(path, out_source);
    }
    return false;
}

bool PluginManager::loadDetail(const std::string& plugin_path_or_id,
                               const std::string& id,
                               MediaDetail& out_detail) {
    std::lock_guard<std::recursive_mutex> lock(plugins_mutex_);
    auto js_p = getJSPlugin(plugin_path_or_id);
    if (js_p) {
        return js_p->loadDetail(id, out_detail);
    }
    return false;
}

bool PluginManager::listVideoSourceItems(const std::string& plugin_path,
                                        const std::string& dir_path,
                                        std::vector<MediaItem>& out) {
    out.clear();
    std::lock_guard<std::recursive_mutex> lock(plugins_mutex_);

    // 优先分发给 JS 驱动插件
    auto js_plug = getJSPlugin(plugin_path);
    if (js_plug) {
        if (js_plug->hasStorage()) {
            return js_plug->listDirectory(dir_path, out);
        } else if (js_plug->hasMediaStream()) {
            bool has_more = false;
            return js_plug->search("", 1, out, has_more);
        }
        return false;
    }

    // 遗留 C ABI 动态库分发
    for (const auto& p : plugins_) {
        if (p.path != plugin_path || !p.has_video_source || !p.dl_handle) continue;

        auto entry = reinterpret_cast<muvik_plugin_entry_fn>(
            dlsym(p.dl_handle, MUVIK_PLUGIN_ENTRY_SYMBOL));
        if (!entry) return false;
        const muvik_plugin_descriptor* desc = entry();
        if (!desc || !desc->create_video_source) return false;

        muvik_video_source* vs = desc->create_video_source();
        if (!vs) return false;

        // 必须对每个新建实例调用 init，把宿主 API 与该插件自己的配置交给它。
        // 漏掉这一步时插件拿不到 base_url，list_items 会直接返回
        // MUVIK_ERR_NOT_AVAILABLE，表现为「插件浏览页永远读不到任何内容」。
        if (vs->init) {
            const std::string plugin_id = std::filesystem::path(p.path).stem().string();
            const std::string cfg = PluginConfigStore::getInstance().toJson(plugin_id);
            g_current_plugin_id = plugin_id;
            muvik_status st = vs->init(vs->impl, cfg.c_str(), &g_host_api);
            g_current_plugin_id.clear();
            if (st != MUVIK_OK) {
                brls::Logger::warning("插件 {} 初始化失败（返回 {}），无法列出目录",
                                      p.name, (int)st);
                if (vs->destroy) vs->destroy(vs->impl);
                return false;
            }
        }

        bool ok = false;
        if (vs->list_items) {
            muvik_media_list* list = nullptr;
            muvik_status lst = vs->list_items(vs->impl, dir_path.c_str(), &list);
            if (lst == MUVIK_OK && list) {
                for (size_t i = 0; i < list->count; ++i) {
                    const muvik_media_item& it = list->items[i];
                    MediaItem mi;
                    mi.name = it.name ? it.name : "";
                    mi.path = it.path ? it.path : "";
                    mi.size = it.size;
                    mi.duration = it.duration;
                    switch (it.type) {
                        case MUVIK_MEDIA_DIRECTORY: mi.type = MediaType::Directory; break;
                        case MUVIK_MEDIA_VIDEO:     mi.type = MediaType::Video; break;
                        case MUVIK_MEDIA_AUDIO:     mi.type = MediaType::Audio; break;
                        default:                   mi.type = MediaType::Unknown; break;
                    }
                    out.push_back(std::move(mi));
                }
                ok = true;
            }
            // 释放：优先用插件自己的 free_list，否则用宿主的释放约定
            if (vs->free_list) {
                vs->free_list(list);
            } else {
                free(list);
            }
        }
        if (vs->destroy) vs->destroy(vs->impl);
        return ok;
    }
    return false;
}

bool PluginManager::scrapeSearch(const std::string& plugin_path,
                                 const std::string& query, int64_t year,
                                 std::string& out_json) {
    out_json.clear();
    std::lock_guard<std::recursive_mutex> lock(plugins_mutex_);
    auto js_it = js_plugins_.find(plugin_path);
    if (js_it != js_plugins_.end() && js_it->second) {
        return js_it->second->scrapeSearch(query, year, out_json);
    }

    for (const auto& p : plugins_) {
        if (p.path != plugin_path || !p.has_scraper || !p.dl_handle) continue;

        auto entry = reinterpret_cast<muvik_plugin_entry_fn>(
            dlsym(p.dl_handle, MUVIK_PLUGIN_ENTRY_SYMBOL));
        if (!entry) return false;
        const muvik_plugin_descriptor* desc = entry();
        if (!desc || !desc->create_scraper) return false;

        muvik_scraper* sc = desc->create_scraper();
        if (!sc) return false;

        bool ok = false;
        if (sc->search) {
            char* json = nullptr;
            if (sc->search(sc->impl, query.c_str(), year, &json) == MUVIK_OK && json) {
                out_json = json;
                ok = true;
                free(json);
            }
        }
        if (sc->destroy) sc->destroy(sc->impl);
        return ok;
    }
    return false;
}

bool PluginManager::scrapeFetchDetail(const std::string& plugin_path,
                                      const std::string& candidate_id,
                                      ScrapeDetail& out) {
    std::lock_guard<std::recursive_mutex> lock(plugins_mutex_);
    auto js_it = js_plugins_.find(plugin_path);
    if (js_it != js_plugins_.end() && js_it->second) {
        return js_it->second->scrapeDetail(candidate_id, out);
    }

    for (const auto& p : plugins_) {
        if (p.path != plugin_path || !p.has_scraper || !p.dl_handle) continue;

        auto entry = reinterpret_cast<muvik_plugin_entry_fn>(
            dlsym(p.dl_handle, MUVIK_PLUGIN_ENTRY_SYMBOL));
        if (!entry) return false;
        const muvik_plugin_descriptor* desc = entry();
        if (!desc || !desc->create_scraper) return false;

        muvik_scraper* sc = desc->create_scraper();
        if (!sc) return false;

        bool ok = false;
        if (sc->fetch_detail) {
            muvik_scrape_result* r = nullptr;
            if (sc->fetch_detail(sc->impl, candidate_id.c_str(), &r) == MUVIK_OK && r) {
                // 复制到 C++ 对象，随后立即释放插件侧内存
                out.title = r->title ? r->title : "";
                out.overview = r->overview ? r->overview : "";
                out.poster_url = r->poster_url ? r->poster_url : "";
                out.backdrop_url = r->backdrop_url ? r->backdrop_url : "";
                out.release_date = r->release_date ? r->release_date : "";
                out.genres = r->genres ? r->genres : "";
                out.rating = r->rating;
                out.runtime_minutes = r->runtime_minutes;
                ok = true;
                if (sc->free_result) sc->free_result(r);
                else free(r);
            }
        }
        if (sc->destroy) sc->destroy(sc->impl);
        return ok;
    }
    return false;
}

size_t parseScrapeCandidates(const std::string& json,
                             std::vector<ScrapeCandidate>& out,
                             std::string* err) {
    out.clear();

    // 插件契约是 [{id,title,year}]，但历史插件未必守约，
    // 所以逐项容错：缺 id 的跳过，缺 title 的用 id 兜底，
    // 年份可能叫 year，也可能是 release_date 的前四位。
    nlohmann::json arr;
    try {
        arr = nlohmann::json::parse(json);
    } catch (const std::exception& e) {
        if (err) *err = std::string("parse_failed: ") + e.what();
        return 0;
    }
    if (!arr.is_array()) {
        if (err) *err = "not_array";
        return 0;
    }

    for (const auto& item : arr) {
        if (!item.is_object()) continue;
        ScrapeCandidate c;
        auto pickStr = [&item](const char* k) -> std::string {
            auto it = item.find(k);
            return (it != item.end() && it->is_string()) ? it->get<std::string>()
                                                         : std::string();
        };
        c.id = pickStr("id");
        if (c.id.empty()) continue;   // 没有 id 无法拉详情
        c.title = pickStr("title");
        c.release_date = pickStr("release_date");
        if (c.title.empty()) c.title = c.id;

        auto yit = item.find("year");
        if (yit != item.end()) {
            if (yit->is_number()) {
                c.year = yit->get<int>();
            } else if (yit->is_string()) {
                try { c.year = std::stoi(yit->get<std::string>()); } catch (...) {}
            }
        }
        if (c.year == 0 && c.release_date.size() >= 4) {
            try { c.year = std::stoi(c.release_date.substr(0, 4)); } catch (...) {}
        }
        out.push_back(std::move(c));
    }

    if (out.empty() && err) *err = "no_candidates";
    return out.size();
}

bool PluginManager::scrapeCandidates(const std::string& plugin_path,
                                     const std::string& query,
                                     int64_t year,
                                     std::vector<ScrapeCandidate>& out,
                                     std::string* err) {
    out.clear();
    std::string json;
    if (!scrapeSearch(plugin_path, query, year, json)) {
        if (err) *err = "search_failed";
        return false;
    }

    parseScrapeCandidates(json, out, err);

    if (out.empty()) {
        if (err) *err = "no_candidates";
        return false;
    }
    return true;
}

bool PluginManager::scrapeForFile(const std::string& plugin_path,
                                  const std::string& query,
                                  int64_t year,
                                  ScrapeDetail& out) {
    // 复用 scrapeCandidates，避免两处 JSON 解析各写一份
    //（原实现是手写子串查找，不处理转义、不区分字段归属，
    // 一旦插件把 "id" 写在别的字段里就会取错）。
    std::vector<ScrapeCandidate> cands;
    if (!scrapeCandidates(plugin_path, query, year, cands)) return false;
    return scrapeFetchDetail(plugin_path, cands.front().id, out);
}

std::vector<std::string> PluginManager::getScraperPluginPaths() const {
    // 必须加锁：遍历 plugins_ 时，另一线程可能正在 loadAll() 里 push_back。
    // 真实时序：WebPortal 的 /api/plugins/upload 在网络线程调 loadAll()，
    // 同时刮削流程在主线程调本函数；vector 扩容会重新分配并搬移元素，
    // 遍历方读到的是已释放的旧缓冲区（含 std::string 成员）。
    std::lock_guard<std::recursive_mutex> lock(plugins_mutex_);
    std::vector<std::string> out;
    for (const auto& p : plugins_) {
        if (p.has_scraper) out.push_back(p.path);
    }
    return out;
}

} // namespace muvik
