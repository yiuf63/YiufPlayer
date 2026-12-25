#pragma once

// 主界面列表的三种基础视图：MediaCell（卡片行）/ SectionHeader / EmptyState。
//
// 为什么不继续用 borealis 的 DetailCell：
//   DetailCell 是「左边一行文字 + 右边一行灰色文字 + 底部一条分割线」，
//   本质是设置页的样式。用它堆媒体库的结果就是：
//     · 每条都靠 [视频] / [音乐] 这种方括号前缀区分类型，像终端输出；
//     · 没有卡片、没有图标、没有层级，整页看上去是「一列文字」；
//     · 选中态只有一圈细边框，电视距离下几乎看不出焦点在哪。
//   这里改成自绘卡片：类型图标块 + 两级文字 + 右侧元信息 + 续播进度条，
//   选中态是「底色提亮 + 强调色描边 + 左侧短竖条」，一眼能看出焦点。
//
// 自绘（而不是拼 borealis 子控件）的原因：
//   1. 行内所有元素的垂直基线需要精确对齐，用 Yoga 嵌套 4 层 Box 反而更难控；
//   2. 文字截断、进度条、描边这些细节 borealis 控件不提供；
//   3. 一次 draw() 画完，没有子视图，滚动长列表时开销更低。

#include <chrono>
#include <functional>
#include <string>

#include <borealis/core/box.hpp>

#include "ui/icons.hpp"
#include "ui/scene_tile.hpp"

namespace brls { class ScrollingFrame; }

namespace muvik {

// 列表行。高度固定 76：手掌机触屏上小于 64 的点击区容易误触，
// 大于 88 一屏又放不下几项。
class MediaCell : public brls::Box {
public:
    static constexpr float HEIGHT = 76.0f;

    MediaCell(ui::Icon icon, std::string title, std::string subtitle = "");

    void setTitle(std::string title);
    void setSubtitle(std::string subtitle);
    // 右侧当前值（设置页等两栏行使用）；与 badge 不同，值用强调色显示。
    void setValue(std::string value);
    // 右侧当前值是否使用强调色（未就绪状态用次级文字色）。
    void setValueAccent(bool accent) { value_accent_ = accent; }
    // 右侧元信息（文件大小 / 时长 / 评分/状态）。空字符串表示不显示。
    void setBadge(std::string badge);
    // badge 使用强调色 / 带勾选图标（当前轨道「使用中」）。
    void setBadgeAccent(bool accent) { badge_accent_ = accent; }
    void setBadgeCheck(bool check) { badge_check_ = check; }
    // 低强调描边标签（插件页“示例”等），高 22、12dp 字、圆角 6。
    void setBadgeTag(bool tag) { badge_tag_ = tag; }
    // 当前播放状态文字（播放列表“播放中”）；空字符串时保留旧的小三角。
    void setPlayingLabel(std::string label) { playing_label_ = std::move(label); }
    // 覆盖左侧图标底板尺寸 / 正文字号（弹窗双行行高、历史页独立行高）。
    void setIconSize(float size) { icon_tile_ = size; }
    void setFontSizes(float title_size, float subtitle_size) {
        title_font_ = title_size;
        subtitle_font_ = subtitle_size;
    }
    // 续播进度 0..1；传 <0 隐藏。
    void setProgress(float ratio);
    // 进度条距卡片内底边距离（默认 8dp；剧集页 9dp）。
    void setProgressBottomInset(float inset) { progress_bottom_inset_ = inset; }
    // 进度条粗细（默认 4dp；剧集当前集 5dp）。
    void setProgressThickness(float thickness) { progress_thickness_ = thickness; }
    // 列表行左右内缩（默认 14）。首页最近添加 / 抽屉等需要与页面外边线
    // 对齐的场景设为 0，避免「页面 48 + 卡片内缩 14」的双重缩进。
    void setHorizontalInset(float inset) { horizontal_inset_ = inset; }
    // 行内固定宽度的前导字段（剧集集号等），空字符串不显示。
    void setLeadingField(std::string text) { leading_ = std::move(text); }
    // 当前播放态（浅蓝底，不含选中左侧蓝条；右侧可配播放图标）。
    void setPlaying(bool playing) { playing_ = playing; }

    // 这一行代表哪个条目（媒体绝对路径，或目录路径）。
    //
    // 为什么要挂在视图上：列表会被重建（缩略图到达、筛选变化、重扫），
    // 重建后按「第几项」恢复焦点是不可靠的 —— 同一序号可能已经是另一部片子。
    // 记身份才能在重建后回到同一个条目（fixture: restore-focus-by-item）。
    void setIdentity(std::string id) { identity_ = std::move(id); }
    // 当前选中项（分类菜单 / 筛选等）：accentSoft 底 + 左侧强调条，
    // 与「手柄焦点」（外圈焦点环）区分开。
    void setSelected(bool selected) { selected_ = selected; }
    bool isSelected() const { return selected_; }
    // 设置页左栏等「当前分类」控件：焦点只提亮填充，不画整行外框。
    void setQuietFocus(bool quiet) { quiet_focus_ = quiet; }
    // 供诊断/测试读取身份（哪一条媒体）。
    const std::string& getIdentity() const { return identity_; }
    const std::string& identity() const { return identity_; }
    // 目录 / 需要进入下一层的条目显示右箭头
    void setChevron(bool show);

    // 勾选状态（用于「选择要扫描的目录」这类多选场景）。
    //
    // 三态：
    //   -1 = 不显示勾选框（默认，绝大多数列表）
    //    0 = 显示未勾选
    //    1 = 显示已勾选
    // 用 -1 而不是 bool，是因为「这一行本来就没有勾选框」和
    // 「有勾选框但没勾」在视觉上必须区分得开 —— 后者要占位，
    // 否则整列的标题会随是否多选而左右跳。
    void setCheckState(int state) { check_state_ = state; }
    int checkState() const { return check_state_; }
    // 用 16:9 缩略图替代左侧的类型图标块。
    // 只在视频行上调用 —— 音频没有画面，硬塞一张占位图只会让列表更花。
    // 可选显式尺寸：播放列表抽屉按设计稿固定 80×45。
    void setThumbnail(ui::SceneSpec spec, float w = 0.0f, float h = 0.0f);

    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override;

private:
    ui::Icon icon_;
    // 这条视图代表哪个条目（路径）。见 setIdentity() 的注释。
    std::string identity_;
    std::string title_;
    std::string subtitle_;
    std::string value_;
    std::string badge_;
    std::string leading_;
    float progress_ = -1.0f;
    float progress_bottom_inset_ = 8.0f;
    float progress_thickness_ = 4.0f;
    float horizontal_inset_ = 14.0f;
    bool value_accent_ = true;
    bool badge_accent_ = false;
    bool badge_check_ = false;
    bool badge_tag_ = false;
    std::string playing_label_;
    float icon_tile_ = 0.0f;
    float title_font_ = 0.0f;
    float subtitle_font_ = 0.0f;
    bool chevron_ = false;
    bool selected_ = false;
    bool quiet_focus_ = false;
    bool playing_ = false;
    float thumb_w_ = 0.0f;
    float thumb_h_ = 0.0f;
    int check_state_ = -1;
    bool has_thumb_ = false;
    ui::SceneSpec thumb_;

    // ── 焦点过渡（0 = 未选中，1 = 完全选中）──
    //
    // 为什么需要：原本选中态是硬切 —— 焦点一移动，底色、光晕、图标颜色
    // 在同一帧全部跳变。手柄连按方向键时，一屏十几行会变成一片闪烁，
    // 眼睛抓不住「现在选的是哪个」。加约 120ms 的插值之后，选中态像被
    // 推过去，视线能跟住。
    //
    // 实现上不引 tween 库：borealis 主循环每帧都会调 draw()，这里按墙钟
    // 时间算进度即可（与 mpv_player 的 OSD 用同一套办法）。
    float focus_anim_ = 0.0f;                           // 当前插值结果
    bool focus_last_ = false;                           // 上一帧是否选中
    std::chrono::steady_clock::time_point focus_t0_{};  // 本次过渡起点
    float focus_from_ = 0.0f;                           // 过渡起点的值
    float focus_dur_ = 100.0f;                          // 80ms 焦点 / 100ms 悬停
};

// 分组标题：小号大写感 + 大留白，负责把列表切成「段落」。
class SectionHeader : public brls::Box {
public:
    static constexpr float HEIGHT = 36.0f;
    explicit SectionHeader(std::string title);
    void setTitle(std::string title) { title_ = std::move(title); }
    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override;

private:
    std::string title_;
};

// 统一滚动条的观感。
// borealis 的滚动指示器是「白色 4px 竖条 + 0.3 透明度」，贴在内容右缘；
// 列表只有一屏多时，它的高度约等于整屏高，看上去就像一条来路不明的
// 分割线。这里把它调成几乎不可见的提示色——列表本身有卡片半露，
// 已经足够暗示「还能往下滚」。
void styleScrollingFrame(brls::ScrollingFrame* scroller, bool bottom_fade = false);

// 空状态：图标 + 主文案 + 说明。比一行灰字更像「软件」而不是「报错」。
class EmptyState : public brls::Box {
public:
    EmptyState(ui::Icon icon, std::string title, std::string hint);
    void setHint(std::string hint) { hint_ = std::move(hint); }
    // 空态的主操作按钮（添加媒体文件夹 / 去设置 / 加载外部字幕 …）。
    // 设置了 action 后整个空态可聚焦：A 键 / 触摸按钮都触发同一个回调。
    void setAction(std::string label, std::function<void()> on_action,
                   ui::Icon icon = ui::Icon::Plus);
    void setActionEnabled(bool enabled) { action_enabled_ = enabled; }
    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override;

private:
    bool inActionButton(float lx, float ly, float width, float height) const;
    ui::Icon icon_;
    std::string title_;
    std::string hint_;
    std::string action_label_;
    std::function<void()> action_cb_;
    ui::Icon action_icon_ = ui::Icon::Plus;
    bool action_enabled_ = false;
    bool action_focusable_ = false;
};

} // namespace muvik
