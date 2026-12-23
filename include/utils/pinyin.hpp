#pragma once

// 汉字拼音/首字母索引（离线，无第三方运行时依赖）。
//
// 用于媒体库搜索：手柄软键盘只能输入 ASCII，中文片名可以通过全拼
// （xingheyehang）或首字母（xhyh）命中，不要求用户接实体键盘或系统输入法。

#include <cstdint>
#include <string>

namespace muvik::pinyin {

// 返回单个 Unicode 码点的常用无声调拼音；非汉字/无读音返回 nullptr。
const char* pinyinForCodepoint(uint32_t cp);

// 标题中每个汉字转全拼，ASCII 字母数字保留（小写），其他字符忽略。
std::string fullPinyin(const std::string& text);

// 每个汉字取拼音首字母，ASCII 字母数字保留（小写），其他字符忽略。
std::string pinyinInitials(const std::string& text);

// 标题是否匹配查询：原文字串（ASCII 大小写不敏感）、全拼、首字母三者任一命中即可。
bool matches(const std::string& text, const std::string& query);

} // namespace muvik::pinyin
