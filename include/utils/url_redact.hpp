#pragma once

#include <string>

namespace muvik {

// **脱敏 URL 里的凭据。**
//
// 为什么需要：网络源（WebDAV / NAS）的播放地址会把 Basic Auth 凭据
// 直接嵌进 URL：
//
//     http://alice:s3cret@192.168.1.50:5244/dav/movies/film.mp4
//
// 这个串会被两处**持久化/外泄**：
//   1. `PlaybackHistory` 以 path 为键写进 `history.dat` —— 明文密码落盘
//   2. `MPVPlayerView: 打开文件 <url>` 写进 `yiufplayer.log` ——
//      用户把日志发出来求助时就把密码发出去了
//
// 两处都改用本函数脱敏：只保留「协议 + 主机 + 路径」，
// 把 `user:pass@` 换成 `***@`（保留 @ 前后的结构，便于排障时看出
// 「这里本来有凭据」）。
//
// 非 URL（本地路径）原样返回。无凭据的 URL 也原样返回。
std::string redactUrlCredentials(const std::string& url);

} // namespace muvik
