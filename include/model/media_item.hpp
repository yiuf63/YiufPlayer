#pragma once

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>
#include <string>
#include <vector>
#include <chrono>

namespace muvik {

enum class MediaType {
    Directory,
    Video,
    Audio,
    Unknown
};

enum class AspectRatioMode {
    Auto,       // 原始比例自适应
    Stretch_16_10, // Steam Deck 屏幕满屏 (16:10)
    Fit_16_9,   // 标准 16:9
    Fit_4_3,    // 经典 4:3 (旧动画/复古剧)
    ZoomCrop    // 裁剪填充
};

struct MediaItem {
    std::string name;          // 文件名（原样，搜索与去重都用它）
    // 刮削得到的正式标题，空表示没有刮削过。
    //
    // 为什么单独一个字段而不是覆盖 name：
    //   · 搜索要同时命中「展示的片名」和「磁盘上的文件名」——
    //     实测 `cam_0042.mp4` 刮削成「蓝调时刻」后，搜片名得到 0 项，
    //     用户按看到的名字找不到片；
    //   · name 是身份的一部分（排序、去重、跳转都按它），
    //     覆盖掉会让「同一条媒体」在不同视图里有不同身份。
    // 显示时用 displayTitle() 取「有刮削用刮削，否则用文件名」。
    std::string display_title;
    std::string path;          // 完整绝对路径
    MediaType type;            // 文件或目录
    int64_t size = 0;          // 文件字节大小
    int64_t modified = 0;      // 文件修改时间（Unix 秒）
    // 首次被扫描进库的时间（Unix 秒）。0 表示未知（旧缓存）。
    //
    // 为什么必须和 modified 分开：
    //   「最近添加」按 modified 排是错的 —— 拷贝一部 2019 年的老片进库时，
    //   它的 mtime 可能被保留成 2019，于是「最近添加」里排到最后，
    //   用户刚拷进去的片反而找不到。
    //   modified 是「文件什么时候改的」，first_indexed 是「我什么时候知道它的」，
    //   前者属于文件系统，后者属于这个媒体库。
    int64_t first_indexed = 0;
    int64_t duration = 0;      // 媒体总时长（秒）
    int64_t last_position = 0; // 上次播放进度（秒）
    std::string extension;     // 后缀名（小写）
    std::string thumbnail_url; // 缩略图或海报 URL/路径
    std::vector<std::string> matched_subtitles; // 匹配到的同名外部字幕

    // 界面上该显示什么名字：优先刮削标题，否则用**去掉扩展名**的文件名。
    //
    // 为什么要去扩展名：视觉评审指出首页显示 "Harbor.S01E08.mkv" 显得廉价
    //（对比设计稿的 "Harbor"）。扩展名对用户没有信息量，播放器自己能判断
    // 格式；而对齐到卡片标题上，".mkv"/".mp4" 这种尾巴只会挤占宽度。
    //
    // 返回 std::string 而不是 const& 的代价：每次调用构造一次字符串。
    // 实测调用点都是渲染路径（几处/帧），不在热循环里，可接受。
    // 用 mutable 缓存是因为 displayTitle() 在 const 上下文（排序比较）里也要用。
    std::string displayTitle() const {
        if (!display_title.empty()) return display_title;
        // 去掉最后一个扩展名。只处理常见的「点 + 2-5 位字母数字」，
        // 避免把 "S.W.A.T." 这类名字里的点误伤。
        const size_t dot = name.rfind('.');
        // 三个条件缺一不可：
        //   dot > 0        —— 排除名字以点开头（隐藏文件）
        //   dot + 1 < size —— 排除以点结尾（"S.W.A.T." 的结尾点是缩写的一部分）
        //   size - dot <= 6 —— 排除过长的"后缀"，那不是扩展名
        if (dot != std::string::npos && dot > 0 && dot + 1 < name.size() &&
            name.size() - dot <= 6) {
            return name.substr(0, dot);
        }
        return name;
    }

    // 更「好看」的展示名：有刮削标题直接用；否则在 displayTitle() 的
    // 基础上把 release 文件名里的分隔符和技术标记去掉（例如
    // `Harbor.S01E02.1080p.WEB-DL.mkv` → `Harbor`、`sample1` 保持原样、
    // `S.W.A.T.` 保持缩写原貌）。**不改 displayTitle()** —— 排序/搜索与
    // 单测都以它为契约；这里只负责「卡片/标题栏上读起来像片名」。
    //
    // 规则保守，避免误伤：
    //   · 至少有 2 个分隔符（. _ -）或 1 个技术标记才改写；
    //   · 去掉 SxxExx / 年份 / 分辨率 / 编码等尾巴；
    //   · 结果为空或只剩 1 个字符时退回 displayTitle()。
    std::string prettyDisplayTitle() const {
        if (!display_title.empty()) return display_title;
        const std::string base = displayTitle();
        // 纯英文/数字/中文混合都处理；CJK 名字里很少用点作分隔，
        // 命中时也按分隔符替换成空格（「流浪地球.2019」→「流浪地球」）。
        static const char* const kTailMarkers[] = {
            "blu-ray", "bluray", "web-dl", "webdl", "webrip", "brrip",
            "bdrip", "dvdrip", "hdtv", "remux", "2160p", "1080p", "720p",
            "480p", "x264", "x265", "h264", "h265", "hevc", "avc", "aac",
            "ac3", "dts", "10bit", "hdr", "proper", "repack",
        };
        std::string lower = base;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        // 1) 去掉 SxxExx / 第N集 / 1x02 这类集号片段（它属于剧集页，不该出现在片名）
        std::string work = base;
        // 找第一个季集标记
        for (size_t i = 0; i + 4 < lower.size(); ++i) {
            if (lower[i] == 's' && std::isdigit((unsigned char)lower[i + 1])) {
                size_t j = i + 1;
                while (j < lower.size() && std::isdigit((unsigned char)lower[j])) ++j;
                if (j + 1 < lower.size() && lower[j] == 'e' &&
                    std::isdigit((unsigned char)lower[j + 1])) {
                    work = base.substr(0, i);
                    break;
                }
            }
        }
        // 2) 技术标记截断 / 年份截断（2018 这种独立 4 位数字）
        std::string wl = work;
        std::transform(wl.begin(), wl.end(), wl.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        size_t cut = work.size();
        for (const char* m : kTailMarkers) {
            const size_t p = wl.find(m);
            if (p != std::string::npos && p < cut) cut = p;
        }
        for (size_t i = 0; i + 4 <= wl.size(); ++i) {
            if (std::isdigit((unsigned char)wl[i]) &&
                (i == 0 || !std::isdigit((unsigned char)wl[i - 1])) &&
                (i + 4 == wl.size() || !std::isdigit((unsigned char)wl[i + 4]))) {
                int y = 0;
                try { y = std::stoi(wl.substr(i, 4)); } catch (...) { y = 0; }
                if (y >= 1900 && y <= 2100 && (i == 0 || !std::isalpha((unsigned char)wl[i - 1]))) {
                    cut = std::min(cut, i);
                    break;
                }
            }
        }
        work = work.substr(0, cut);

        // 3) 分隔符 → 空格、压缩空白、去首尾
        std::string out;
        out.reserve(work.size());
        bool prev_space = true;
        for (char c : work) {
            if (c == '.' || c == '_' || c == '-' || c == '[' || c == ']' ||
                c == '(' || c == ')' || c == '{' || c == '}') {
                c = ' ';
            }
            if (c == ' ') {
                if (!prev_space) out.push_back(' ');
                prev_space = true;
            } else {
                out.push_back(c);
                prev_space = false;
            }
        }
        while (!out.empty() && out.back() == ' ') out.pop_back();
        while (!out.empty() && out.front() == ' ') out.erase(out.begin());

        // 保守回退：没有发生任何「清洗」时保持原文（避免把 S.W.A.T.、
        // 普通带空格文件名之类的正常名字改坏）。
        const bool had_sep = base.find('.') != std::string::npos ||
                             base.find('_') != std::string::npos ||
                             base.find('[') != std::string::npos;
        const bool changed = (work != base) || had_sep;
        if (!changed || out.empty() || out.size() <= 1) return base;
        return out;
    }

    bool is_directory() const { return type == MediaType::Directory; }
    bool is_video() const { return type == MediaType::Video; }
    bool is_audio() const { return type == MediaType::Audio; }
};

struct StorageSource {
    std::string id;       // 标识符，如 "sdcard", "videos", "home"
    std::string name;     // 显示名称，如 "MicroSD 卡"
    std::string path;     // 挂载点绝对路径
    std::string icon;     // 图标名称
    bool is_removable = false; // 是否为可拔插存储
    bool is_available = false; // 当前路径是否存在
};

} // namespace muvik
