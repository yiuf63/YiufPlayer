#pragma once

// 每个媒体目录的刮削源绑定规则。
//
// 需求（交接文档 05-providers.md）：
//   「每个已注册目录可继承默认源、选择一个首选源或关闭刮削。
//     电影目录可记住中文资料源，游戏录屏目录可关闭刮削。」
//
// 为什么需要目录级而不是全局：
//   一个库里常同时有电影、剧集、游戏录屏。录屏目录刮削没有任何意义
//   （搜不到，还会因为同名命中别的片子而写错元数据），
//   而电影目录希望固定用某个中文资料源。
//
// 存储形式刻意选「单列字符串」而不是结构体序列化：
//   libraries.dat 是 4 列竖线分隔的简单格式，插入一个复杂的嵌套结构
//   会让「读旧文件」和「写新文件」都变复杂。
//   用一个短字符串就能表达三种状态，且天然向后兼容（旧文件没第 5 列）。

#include <string>

namespace muvik {

// 一个目录的刮削策略。
struct ScraperBinding {
    enum class Mode {
        Inherit,   // 跟随全局默认（默认值，也是旧文件的语义）
        UseSource, // 指定某个刮削插件
        Off,       // 完全关闭刮削
    };

    Mode mode = Mode::Inherit;
    // mode == UseSource 时有效：插件标识（路径或 id）。
    std::string source_id;
};

// 编码成 libraries.dat 的第 5 列。
//
// 格式（保持简短，因为要写进每一行）：
//   空串        → Inherit
//   "off"       → Off
//   "src:<id>"  → UseSource
//
// 用 "src:" 前缀而不是裸写 id：插件 id 可能恰好是 "off" 这种词，
// 裸写会产生歧义。
std::string encodeBinding(const ScraperBinding& b);

// 解析第 5 列。任何无法识别的输入都退回 Inherit ——
// 这是「宁可跟随默认，也不要因为一个坏字符导致整个目录被静默关闭」。
ScraperBinding decodeBinding(const std::string& raw);

// 该目录最终是否应当刮削。
//
// 注意 Inherit 且全局默认关闭时也不刮 —— 但那是调用方传入的
// global_enabled，本函数只负责合成目录级策略。
bool shouldScrape(const ScraperBinding& b, bool global_enabled);

// 全局默认刮削源（持久化在 scraper.conf）。
//
// 为什么需要它：目录绑定里的 Inherit 需要有个「默认」可继承。
// 没有它的话，Inherit 只能退化成「第一个已装插件」——
// 用户装了多个刮削器时，继承哪一个是不确定的（依赖加载顺序）。
class ScraperDefaults {
public:
    // 读取默认源标识；空串表示未设置。
    static std::string getDefaultSource();
    // 写入并持久化（空串 = 清除）。
    static void setDefaultSource(const std::string& id);
};

// 该目录最终使用哪个插件；返回 false 表示不刮削。
//   · UseSource 直接返回 source_id
//   · Inherit 返回 default_source_id
//   · Off 返回 false
bool resolveScraperSource(const ScraperBinding& b,
                          const std::string& default_source_id,
                          std::string& out);

} // namespace muvik
