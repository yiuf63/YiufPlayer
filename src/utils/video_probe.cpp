#include "utils/video_probe.hpp"

#include <string>

#ifdef MUVIK_HAVE_FFMPEG
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
}
#endif

namespace muvik {

std::string resolutionLabelFor(int width, int height) {
    if (width <= 0 || height <= 0) return {};
    // 按**长边**判定档位：横屏按宽度、竖屏按高度。
    //
    // 旧实现按短边，1920x804 这类 2.39:1 宽银幕片源短边只有 804，
    // 会被误降成 720p，而播放器 OSD 按宽度算成 1080p —— 首页与 OSD
    // 对同一文件给出两个矛盾的规格。长边判定同时兼顾竖屏视频，
    // 且与 mpv 的像素宽度口径一致。
    const int long_edge = width > height ? width : height;
    if (long_edge >= 3800) return "2160p";
    if (long_edge >= 2500) return "1440p";
    if (long_edge >= 1900) return "1080p";
    if (long_edge >= 1260) return "720p";
    if (long_edge >= 840) return "480p";
    return "SD";
}

std::string VideoProbe::resolutionLabel() const {
    return resolutionLabelFor(width, height);
}

VideoProbe probeVideo(const std::string& path) {
    VideoProbe out;
#ifdef MUVIK_HAVE_FFMPEG
    if (path.empty()) return out;

    AVFormatContext* fmt = nullptr;
    if (avformat_open_input(&fmt, path.c_str(), nullptr, nullptr) < 0) return out;

    // 不解码，但要拿到流参数就必须让 ffmpeg 探一下头。
    // 失败也不致命 —— 有些容器（如纯 mp3）没有视频流，走下面的时长为 0。
    avformat_find_stream_info(fmt, nullptr);

    if (fmt->duration > 0) {
        out.duration_ms = fmt->duration / (AV_TIME_BASE / 1000);
    }

    const int vs = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (vs >= 0) {
        AVStream* st = fmt->streams[vs];
        out.width = st->codecpar->width;
        out.height = st->codecpar->height;
        // 编码名：用解复用器给的字符串，比硬编码 codec_id 表更全。
        // 常见为 "h264" / "hevc" / "av1" / "vp9"。
        if (st->codecpar->codec_id != AV_CODEC_ID_NONE) {
            const char* n = avcodec_get_name(st->codecpar->codec_id);
            if (n) out.codec = n;
        }
    }

    avformat_close_input(&fmt);
#else
    (void)path;
#endif
    return out;
}

} // namespace muvik
