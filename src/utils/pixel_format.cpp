#include "utils/pixel_format.hpp"

#include <cctype>
#include <string>

namespace muvik {

namespace {

// 去掉末尾字节序后缀（le/be）与 MSB 标记（msb）。
std::string stripSuffixes(std::string s) {
    for (;;) {
        if (s.size() > 2 &&
            (s.compare(s.size() - 2, 2, "le") == 0 ||
             s.compare(s.size() - 2, 2, "be") == 0)) {
            s.resize(s.size() - 2);
            continue;
        }
        if (s.size() > 3 && s.compare(s.size() - 3, 3, "msb") == 0) {
            s.resize(s.size() - 3);
            continue;
        }
        break;
    }
    return s;
}

} // namespace

int pixelFormatDepth(const std::string& raw) {
    if (raw.empty()) return 0;
    std::string s;
    s.reserve(raw.size());
    for (char c : raw) s.push_back((char)std::tolower((unsigned char)c));
    s = stripSuffixes(s);
    if (s.empty()) return 0;

    // 硬件解码器名不是像素格式 —— 返回 0（未知），让调用方改用另一个属性。
    // 实测（第 221 轮）：硬解时 `video-params/pixelformat` 是 `videotoolbox`，
    // 而 `video-params/hw-pixelformat` 才是 `nv12` / `p010`。
    if (s.rfind("videotoolbox", 0) == 0 || s == "vaapi" || s == "cuda" ||
        s == "qsv" || s == "vdpau" || s == "mediacodec" || s == "vulkan" ||
        s == "d3d11va" || s == "d3d11" || s == "dxva2" || s == "dxva2_vld" ||
        s.rfind("d3d11", 0) == 0 || s.rfind("dxva2", 0) == 0) {
        return 0;
    }

    // ── 8-bit 的「名字里带 12 / 16」陷阱 ──
    //
    // 这几族的数字是**色度采样 / 布局编号**，不是位深：
    //   nv12 / nv21        → 8-bit 4:2:0（第 221 轮 8-bit 被标成 10-BIT 的元凶）
    //   nv16 / nv24 / nv42 → 8-bit 4:2:2 / 4:4:4
    //   yv12 / iyuv / i420 → 8-bit 平面 4:2:0（名字同样带 "12"）
    //   rgb565 / rgb555 / rgb444 → 低位深 packed
    static const char* const kEightBit[] = {
        "nv12", "nv21", "nv16", "nv24", "nv42", "nv11",
        "yv12", "yv16", "yv24", "iyuv", "i420", "i422", "i444",
        "yuyv422", "uyvy422", "yvyu422",
        "rgb24", "bgr24", "rgba", "bgra", "argb", "abgr", "0rgb", "0bgr",
        "rgb0", "bgr0", "rgb565", "bgr565", "rgb555", "bgr555",
        "rgb444", "bgr444", "monow", "monob", "pal8", "ya8",
        "rgb8", "rgb4", "rgb4_byte",
    };
    for (const char* e : kEightBit) {
        if (s == e) return 8;
    }

    // ── 16-bit packed（48/64 是总位数，不是每分量位深）──
    if (s == "rgb48" || s == "bgr48" || s == "rgba64" || s == "bgra64" ||
        s == "ayuv64" || s == "xv48" || s == "x2rgb10" || s == "x2bgr10") {
        return s == "x2rgb10" || s == "x2bgr10" ? 10 : 16;
    }

    // ── 位深编码在「名称中的固定两位」的几族 ──
    //
    //   y210 / y212 / y216 —— 末两位
    //   p010 / p012 / p016 —— 末两位
    //   p210 / p212 / p216 / p410 / p412 / p416 —— 末两位
    //   xv30 / xv36 —— 末两位
    //   v30x —— 中间两位
    if (s == "v30x" || s == "xv30") return 10;
    if (s == "xv36" || s == "xyz12") return 12;
    if (s == "nv20") return 10;
    if (s.size() == 4 &&
        (s.compare(0, 2, "y2") == 0 || s.compare(0, 1, "p") == 0)) {
        const int last2 = (s[2] - '0') * 10 + (s[3] - '0');
        if (last2 == 10 || last2 == 12 || last2 == 16) return last2;
    }

    // 通用规则：末尾数字（9 / 10 / 12 / 14 / 16）即位深。
    // 覆盖 yuv420p9/10/12/14/16、gbrp10、gray16、yuva422p10、gbrap16 等。
    size_t i = s.size();
    while (i > 0 && std::isdigit((unsigned char)s[i - 1])) --i;
    if (i < s.size()) {
        int d = 0;
        for (size_t k = i; k < s.size(); ++k) d = d * 10 + (s[k] - '0');
        if (d == 9 || d == 10 || d == 12 || d == 14 || d == 16) return d;
        if (d == 16) return 16;
        // 带数字但不是位深语义的（rgb565 / rgb8 等）→ 不当作高位深
        return 0;
    }

    // 无数字后缀的常规格式（yuv420p / yuv422p / gbrp / gray / rgba …）→ 8-bit
    return 8;
}

} // namespace muvik
