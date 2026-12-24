#include <string>
#include "ui/scene_tile.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <vector>

#include "ui/design.hpp"
#include "ui/icons.hpp"

namespace muvik::ui {

namespace {

// 图像句柄缓存。nanoVG 的图片按 context 创建，但同一个 backend 下句柄可复用；
// 窗口重建会换 context，所以缓存里同时记 path，句柄失效时（画不出来）重载。
std::unordered_map<std::string, int> g_images;

// 缩略图缓存格式：4 字节 "DPT1" + uint16 宽 + uint16 高 + RGBA。
// 不用 PNG 是因为 nvgCreateImageRGBA 直接能吃裸像素，省掉一个编码器依赖。
int loadRgbaImage(NVGcontext* vg, const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) return -1;
    char magic[4] = {0};
    f.read(magic, 4);
    if (std::memcmp(magic, "DPT1", 4) != 0) return -1;
    uint16_t w = 0, h = 0;
    f.read(reinterpret_cast<char*>(&w), sizeof(w));
    f.read(reinterpret_cast<char*>(&h), sizeof(h));
    if (w < 8 || h < 8) return -1;
    std::vector<uint8_t> buf(static_cast<size_t>(w) * h * 4);
    f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    if (!f.good() && f.gcount() != static_cast<std::streamsize>(buf.size())) return -1;
    return nvgCreateImageRGBA(vg, w, h, 0, buf.data());
}

int imageHandle(NVGcontext* vg, const std::string& path) {
    auto it = g_images.find(path);
    if (it != g_images.end()) return it->second;

    int handle = loadRgbaImage(vg, path);
    if (handle <= 0) {
        // 不是本程序写的缓存（例如外部放了一张 PNG），交给 nanoVG 自己认
        handle = nvgCreateImage(vg, path.c_str(), 0);
    }
    // 失败不缓存：抽帧可能刚好在下一帧完成，缓存记住 -1 就永远画不出来了
    if (handle > 0) g_images[path] = handle;
    return handle;
}

void drawPlaceholder(NVGcontext* vg, float x, float y, float w, float h,
                     float tl, float tr, float br, float bl, bool audio) {
    // 抽帧失败 / 尚未就绪：深蓝灰底 #1B2632 + 居中类型图标。
    // 不再使用与真实内容无关的彩色风景占位（会让人误以为是真实剧照）。
    NVGpaint bg = nvgLinearGradient(vg, x, y, x, y + h,
                                    hex(0x1F2B38), hex(0x1B2632));
    nvgBeginPath(vg);
    nvgRoundedRectVarying(vg, x, y, w, h, tl, tr, br, bl);
    nvgFillPaint(vg, bg);
    nvgFill(vg);
    const float s = std::clamp(std::min(w, h) * 0.30f, 14.0f, 30.0f);
    drawIcon(vg, audio ? Icon::Music : Icon::Video, x + w * 0.5f, y + h * 0.5f,
             s, hex(0xD7E2EE, 0.24f), 1.8f);
}

} // namespace

uint32_t hashString(const std::string& s) {
    uint32_t h = 2166136261u;
    for (unsigned char c : s) {
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

bool drawCoverImage(NVGcontext* vg, const std::string& path,
                    float x, float y, float w, float h, float radius) {
    if (!vg || path.empty() || w < 2.0f || h < 2.0f) return false;
    const int img = imageHandle(vg, path);
    if (img <= 0) return false;
    int iw = 0, ih = 0;
    nvgImageSize(vg, img, &iw, &ih);
    if (iw <= 0 || ih <= 0) return false;
    const float scale = std::max(w / static_cast<float>(iw),
                                 h / static_cast<float>(ih));
    const float dw = iw * scale;
    const float dh = ih * scale;
    NVGpaint paint = nvgImagePattern(vg, x + (w - dw) * 0.5f,
                                     y + (h - dh) * 0.5f, dw, dh, 0.0f, img, 1.0f);
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, w, h, radius);
    nvgFillPaint(vg, paint);
    nvgFill(vg);
    return true;
}

bool sceneImageReady(const std::string& path) {
    return !path.empty() && g_images.find(path) != g_images.end() &&
           g_images[path] > 0;
}

void drawScene(NVGcontext* vg, float x, float y, float w, float h,
               float tl, float tr, float br, float bl, const SceneSpec& spec) {
    if (w < 8.0f || h < 8.0f) return;

    // 真实帧优先：等比例铺满 + 圆角裁剪。
    // 抽帧的宽高比与卡片不一定一致（16:9 的帧放进 16:9.4 的格子），
    // 用 cover 语义裁掉多出来的部分，而不是压扁。
    bool drew = false;
    if (!spec.thumb_path.empty()) {
        const int img = imageHandle(vg, spec.thumb_path);
        if (img > 0) {
            int iw = 0, ih = 0;
            nvgImageSize(vg, img, &iw, &ih);
            if (iw > 0 && ih > 0) {
                // 直接用「圆角路径 + 图片填充」：填充天然按路径裁剪，
                // 不需要 nvgClip（nanoVG 里也没有这个函数，只有 nvgScissor，
                // 而 scissor 只能矩形，圆角会被切掉）
                const float scale = std::max(w / static_cast<float>(iw),
                                             h / static_cast<float>(ih));
                const float dw = iw * scale;
                const float dh = ih * scale;
                NVGpaint paint = nvgImagePattern(vg, x + (w - dw) * 0.5f,
                                                 y + (h - dh) * 0.5f, dw, dh,
                                                 0.0f, img, 1.0f);
                nvgBeginPath(vg);
                nvgRoundedRectVarying(vg, x, y, w, h, tl, tr, br, bl);
                nvgFillPaint(vg, paint);
                nvgFill(vg);
                drew = true;
            }
        }
    }
    if (!drew) {
        drawPlaceholder(vg, x, y, w, h, tl, tr, br, bl, spec.audio);
    }

    // 音频角标：音频没有「画面」，光靠配色分不出来
    if (spec.audio && w >= 44.0f) {
        const float chip = std::min(20.0f, h * 0.42f);
        const float chipX = x + 6.0f;
        const float chipY = y + h - chip - 6.0f;
        fillRoundRect(vg, chipX, chipY, chip, chip, 6.0f, hex(0x000000, 0.6f));
        drawIcon(vg, Icon::Music, chipX + chip * 0.5f, chipY + chip * 0.5f,
                 chip * 0.62f, hex(0xE7EDF5, 0.92f), 1.8f);
    }
}

} // namespace muvik::ui
