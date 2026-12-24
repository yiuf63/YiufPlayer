#pragma once

// 「一条媒体该画什么」的唯一入口。
//
// 文件夹四宫格、平铺网格、列表缩略图三处都要这组参数：缩略图缓存路径、
// 占位色种子、是不是音频。各自拼一遍的结果是其中一处忘了查缓存，
// 于是同一部片在网格里是真实帧、在列表里是占位色块。

#include "model/media_item.hpp"
#include "ui/scene_tile.hpp"
#include "utils/thumbnail_cache.hpp"

namespace muvik {

inline ui::SceneSpec sceneSpecFor(const MediaItem& item, bool backdrop = false) {
    ui::SceneSpec spec;
    if (backdrop) {
        // 续播主视觉优先用 1280 宽图；高清图未就绪时退回列表缩略图，
        // 保持卡片高度不变，等高清图完成后由 ResumeHero::refreshArt 淡入。
        spec.thumb_path = ThumbnailCache::getInstance().backdropPath(item.path);
        if (spec.thumb_path.empty()) {
            spec.thumb_path = ThumbnailCache::getInstance().filePath(item.path);
        }
    } else {
        spec.thumb_path = ThumbnailCache::getInstance().filePath(item.path);
    }
    spec.seed = ui::hashString(item.path);
    spec.audio = item.is_audio();
    return spec;
}

} // namespace muvik
