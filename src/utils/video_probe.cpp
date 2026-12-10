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

std::string VideoProbe::resolutionLabel() const {
    if (width <= 0 || height <= 0) return {};
    // 按**短边**判定档位。
    //
    // 为什么不按长边：1920x804 这类带黑边的片源长边是 1920（1080P 档），
    // 短边 804 明显小于 1080。按长边会正确归为 1080P，但 720x1280 的
    // 竖屏视频按长边会被判成 1080P —— 那是错的。
    const int short_edge = width < height ? width : height;
    if (short_edge >= 2000) return "4K";
    if (short_edge >= 1000) return "1080P";
    if (short_edge >= 700) return "720P";
    if (short_edge >= 400) return "480P";
    return "SD";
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
