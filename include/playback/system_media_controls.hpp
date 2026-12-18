#pragma once

#include <string>

namespace muvik {

// 系统级「正在播放」信息与媒体键（macOS MediaPlayer）。
//
// 音乐由 AudioPlayer 在后台播放，但用户按键盘上的媒体键、或在控制中心
// / 锁屏界面看到的曲目信息，需要宿主显式发布给系统。macOS 上用
// MPNowPlayingInfoCenter + MPRemoteCommandCenter 实现；
// Linux / SteamOS / Android 目前为空实现（不影响应用内播放）。
class SystemMediaControls {
public:
    // 发布当前曲目信息（频繁调用是安全的；实现内部按变化节流日志）。
    static void update(const std::string& title,
                       const std::string& artist,
                       const std::string& album,
                       double position,
                       double duration,
                       bool playing);

    // 清空系统「正在播放」信息（停止播放或切到无音频时调用）。
    static void clear();

    // 解除媒体键回调并清空信息（程序退出前调用）。
    static void shutdown();

    // 当前平台是否接入系统媒体控制。
    static bool available();
};

} // namespace muvik
