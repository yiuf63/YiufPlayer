#pragma once

// 本地元数据（NFO / 同目录海报）解析。
//
// 为什么需要它：
//   本项目原本只有「在线刮削」一条路，而在线刮削依赖第三方 API
//   （TMDB 需 Key、大陆不可达；豆瓣无简介无评分）。
//   但 Kodi / Jellyfin 这类产品的核心做法是**本地优先**：
//   片源旁边通常已经有 .nfo 和 poster.jpg，直接读就不用联网。
//
//   实测本项目此前完全不支持 NFO（grep "nfo" 在 src/ 下零结果）。
//
// 格式说明：
//   NFO 是 Kodi 定义的 XML 事实标准，不是某家公司的私有格式。
//   它只描述「这部电影叫什么」，不涉及版权内容的分发，
//   所以没有接口条款、Key、缓存期限这类约束。
//
//   最简示例：
//     <movie>
//       <title>星际穿越</title>
//       <originaltitle>Interstellar</originaltitle>
//       <plot>...</plot>
//       <year>2014</year>
//       <rating>9.4</rating>
//       <runtime>169</runtime>
//       <genre>科幻</genre>
//       <genre>冒险</genre>
//     </movie>
//
// 解析器刻意做成纯函数：输入 XML 字符串，输出结构体。
// 这样可以完全脱离文件系统做单测（本项目已有「测试恒真」的历史教训）。

#include <string>
#include <vector>

namespace muvik {

// 从 NFO 解析出的元数据。
//
// 字段与 MediaMetadata 对应，但**不直接复用**：解析层不应该依赖存储层，
// 否则加一个存储字段就要改解析器，反之亦然。
struct NfoMetadata {
    std::string title;
    std::string original_title;
    std::string plot;
    std::string tagline;
    int year = 0;
    std::string release_date;   // YYYY-MM-DD（NFO 里是 premiered / releasedate）
    double rating = -1.0;
    int runtime_minutes = -1;
    std::vector<std::string> genres;
    std::string poster;         // <thumb aspect="poster"> 的值
    std::string fanart;         // <fanart><thumb> 的值

    bool empty() const {
        return title.empty() && plot.empty() && poster.empty();
    }

    // 逗号拼接的类型串，与 MediaMetadata::genres 的存储形式一致
    std::string genreString() const;
};

// 解析 NFO 文本。失败返回 false 并置 err（不抛异常）。
//
// 容错策略（都有测试）：
//   · 非 XML / 截断 XML  → 返回 false，不崩
//   · 缺 title           → 仍算成功（片名可以从文件名兜底）
//   · 多个 <genre>       → 全部收集
//   · rating 超出 0-10   → 视为无效（-1）
//   · year 非法          → 0
bool parseNfo(const std::string& xml, NfoMetadata& out, std::string* err = nullptr);

// 在媒体文件所在目录寻找 NFO。
//
// 查找顺序（覆盖 Kodi/Jellyfin 的常见约定）：
//   1. <文件名去扩展名>.nfo     —— 最常见
//   2. movie.nfo                —— 目录级（一个目录一部片）
//   3. <目录名>.nfo             —— 部分工具这样生成
//
// 返回找到的路径；没有返回空串。**只看文件是否存在，不读内容**，
// 所以这个函数可以放心在扫描期间频繁调用。
std::string findNfoFor(const std::string& media_path);

// 在媒体文件所在目录寻找本地图片。
//
// 返回空串表示没找到。优先级：
//   海报： <base>-poster.jpg > <base>.jpg > poster.jpg > folder.jpg
//   背景： <base>-fanart.jpg > fanart.jpg > backdrop.jpg
//
// 扩展名同时接受 .jpg / .jpeg / .png（大小写不敏感）。
std::string findLocalPoster(const std::string& media_path);
std::string findLocalFanart(const std::string& media_path);

} // namespace muvik
