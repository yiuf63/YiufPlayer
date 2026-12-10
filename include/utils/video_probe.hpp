#pragma once

// 视频文件的轻量元信息探测。
//
// 用途：续播块的元数据标签（设计稿里片名下方那排 chips：
// [1080P] [HEVC] [还剩 15 分钟]）。其中的分辨率和编码需要从文件读。
//
// 与 thumbnail_cache 的区别：
//   那边要**解码一帧**再缩放，是重操作；
//   这里只读容器头的流信息（avformat_find_stream_info），不解码、不建
//   解码器上下文，通常是毫秒级。所以可以在渲染前同步调用。
//
// 为什么单独成模块：探测逻辑要在没有 Qt/UI 的环境下单测。
// 编译器开关 MUVIK_HAVE_FFMPEG 关闭时返回空信息，调用方据此不显示标签。

#include <string>

namespace muvik {

struct VideoProbe {
    int width = 0;          // 0 = 未知
    int height = 0;         // 0 = 未知
    int64_t duration_ms = 0;// 0 = 未知
    std::string codec;      // "H.264" / "HEVC" / "AV1" …；空 = 未知

    bool valid() const { return width > 0 || duration_ms > 0; }

    // 分辨率档位标签："4K" / "1080P" / "720P" / "SD"。
    // 按较短边判定，这样 1920x804 这种带黑边的片源仍算 1080P。
    std::string resolutionLabel() const;
};

// 读元信息。失败返回全 0 的 VideoProbe（不抛异常）。
VideoProbe probeVideo(const std::string& path);

} // namespace muvik
