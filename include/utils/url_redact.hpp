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
// 两种凭据都要脱敏：
//   · authority 里的 `user:pass@` → `***@`
//   · query 里的 `api_key` / `token` / `sign` / `secret` 等 → 值换成 `***`
//
// 第二种是插件直链的常态（TMDB 示例插件就是 `?api_key=`，网盘直链带
// `?sign=&token=`），只脱 `user:pass@` 是漏的（第 198 轮补）。
//
// 非 URL（本地路径）原样返回。无可脱敏内容的 URL 也原样返回。
std::string redactUrlCredentials(const std::string& url);

} // namespace muvik
