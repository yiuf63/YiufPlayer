#pragma once

// 媒体库首屏的文件夹卡片：四宫格拼贴 + 计数角标 + 名称。
//
// 为什么不是「一行一个文件夹」：
//   平铺 10 个「01.」「02.」开头的文件，一行一条，一屏只放得下 7 条，
//   用户扫不出「这几个是同一部剧」。文件夹是用户自己在文件管理器里分好的
//   桶，把桶画成卡片，一屏 8 个，比列表快得多。
//
// 为什么是四宫格而不是「取第一个文件当封面」：
//   单张封面会让这个目录长得像那一部片，用户会以为文件夹里只有它。
//   四格才读得出「这里装着一堆东西」。
//
// 四格的画面来源：
//   目前是「配色板 + 地平线 + 亮源」的占位画面（按路径哈希取色，同一文件
//   每次渲染恒定）。它看着像画面而不是色斑，是因为有一条硬边的地平线和
//   一个明确的亮源 —— 纯径向渐变会糊成一团雾。
//   抽帧管线落地后（mpv screenshot-to-file + 缓存），只需把 drawTile() 的
//   填充换成缩略图位图，卡片的尺寸、层级、交互都不用动。

#include <chrono>
#include <functional>
#include <string>
#include <vector>

#include <borealis/core/box.hpp>

#include "model/media_item.hpp"

namespace muvik {

class MediaFolderCard : public brls::Box {
public:
    // 卡片高 164：16:9 接近 284×150 的媒体卡比例，底部 scrim 叠印标题/副标题/计数。
    // 首屏在「继续观看」之后仍能完整露出「最近添加」的第一条内容。
    static constexpr float HEIGHT = 164.0f;

    // covers 最多取 4 个，用来铺四宫格；不足 4 个的位置留空，
    // 不复制已有条目来「补齐」—— 复制出来的画面会让用户以为有两部片。
    MediaFolderCard(std::string name, std::string path,
                    std::vector<MediaItem> covers,
                    int video_count, int audio_count);

    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override;

    // 卡片左右内缩（默认 8/8 → 相邻卡之间 16 缝、页面左右各多 8）。
    // 首页双列/四列卡把外侧设为 0、内侧保留 8，使卡片外边线对齐 48dp 页边距。
    void setHorizontalInsets(float left, float right) {
        inset_left_ = left;
        inset_right_ = right;
    }

    // 文件夹选项菜单回调（右上角 ··· 按钮 / 长按 450ms / 键盘菜单键共用）。
    void setOnOptions(std::function<void()> cb) { on_options_ = std::move(cb); }

    const std::string& path() const { return path_; }

    // 与 MediaCell / MediaGridCard 统一的身份接口：
    // 目录卡的身份就是它指向的文件夹路径。
    void setIdentity(std::string id) { path_ = std::move(id); }
    const std::string& identity() const { return path_; }

private:
    bool menuShown();
    bool hitMenu(float lx, float ly);

    std::string name_;
    std::string path_;
    std::vector<MediaItem> covers_;
    int videos_ = 0;
    int audios_ = 0;
    float inset_left_ = 8.0f;
    float inset_right_ = 8.0f;

    std::function<void()> on_options_;
    bool menu_last_ = false;
    float menu_anim_ = 0.0f;
    float menu_from_ = 0.0f;
    std::chrono::steady_clock::time_point menu_t0_{};
    std::chrono::steady_clock::time_point press_t0_{};
    bool menu_press_ = false;
    bool hover_active_ = false;
    std::chrono::steady_clock::time_point hover_t0_{};
};

} // namespace muvik
