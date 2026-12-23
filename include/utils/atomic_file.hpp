#pragma once

#include <string>

namespace muvik {

// 统一的配置文件原子写入。
//
// 为什么需要：此前十多个持久化点各自用 `std::ofstream(path, std::ios::trunc)`
// 直接覆盖原文件。进程在写入中途崩溃、被杀或设备断电，就会留下半截
// 配置 —— 下次启动读不出来，用户的媒体库 / 播放历史 / 插件配置全丢。
// 含凭据的文件（network_sources.json、history.dat、plugin_config.dat）
// 还要求 0600 权限，散落各处很容易漏掉。
//
// 实现：写入**同目录**临时文件 → fsync → chmod（可选 0600）→ rename
// 覆盖目标 → fsync 目录。同目录保证 rename 不跨文件系统，替换是原子的。
//
// 返回 false 时不会破坏原目标文件（临时文件会被清理）。
bool atomicWriteFile(const std::string& path, const std::string& content,
                     bool owner_only = false);

// 读取整个文件；失败或文件不存在时返回 false 并保持 out 不变。
bool readWholeFile(const std::string& path, std::string& out);

} // namespace muvik
