#pragma once

#include <chrono>
#include <functional>
#include <string>
#include <vector>
#include <map>
#include <borealis.hpp>
#include <mpv/client.h>
#include <mpv/render_gl.h>
#include <string>
#include <vector>
#include <functional>
#include "utils/subtitle_style.hpp"
#include "utils/sleep_timer.hpp"
#include "utils/ab_loop.hpp"
#include "model/media_item.hpp"

namespace muvik {

enum class GestureMode {
    None,
    Brightness,
    Volume,
    Seek
};

struct TrackInfo {
    int id = 0;
    std::string type;   // "video", "audio", "sub"
    std::string title;
    std::string lang;
    std::string codec;  // 如 subrip / ass / hdmv_pgs_subtitle，用于区分图形字幕
    std::string external_filename; // 外挂字幕的真实文件名（用于可读轨道名）
    int channels = 0;       // 音频声道数（2=立体声；0 表示未知）
    int sample_rate = 0;    // 音频采样率 Hz（0 表示未知）
    bool selected = false;
    bool external = false; // true = 外挂字幕文件，false = 内嵌于容器

    // 是否为图形字幕（蓝光 PGS / DVD SUB）。
    // 这类字幕本质是位图，无法转文本，但 mpv 可直接渲染。
    bool is_bitmap() const {
        return codec == "hdmv_pgs_subtitle" || codec == "dvd_subtitle" ||
               codec == "dvb_subtitle" || codec == "xsub";
    }

    // 展示用名称：优先 title，其次语言，最后回落到轨道号
    std::string displayName() const {
        auto looksLikeCodec = [](const std::string& v) {
            return v == "ass" || v == "ssa" || v == "srt" || v == "sub" ||
                   v == "vtt" || v == "sup" || v == "pgs" || v == "hdmv_pgs_subtitle" ||
                   v == "dvd_subtitle" || v == "subrip" || v == "webvtt";
        };
        std::string out;
        if (!title.empty() && !(external && looksLikeCodec(title))) out = title;
        if (out.empty() && external && !external_filename.empty()) {
            std::string base = external_filename;
            const size_t slash = base.find_last_of("/\\");
            if (slash != std::string::npos) base = base.substr(slash + 1);
            const size_t dot = base.find_last_of('.');
            if (dot != std::string::npos && dot > 0) base = base.substr(0, dot);
            if (!base.empty() && !looksLikeCodec(base)) out = base;
        }
        if (!lang.empty()) {
            if (!out.empty()) out += " [" + lang + "]";
            else out = lang;
        }
        if (out.empty()) out = external ? ("外挂字幕 #" + std::to_string(id))
                                        : ("轨道 #" + std::to_string(id));
        return out;
    }

    // 类型标记，用于界面区分内嵌 / 外挂
    std::string sourceLabel() const {
        return external ? "外挂" : "内嵌";
    }
};

class MPVPlayerView : public brls::Box {
public:
    MPVPlayerView();
    ~MPVPlayerView() override;

    // 打开播放文件
    void openFile(const std::string& path, const std::string& title = "", int64_t resume_position = 0,
                  const std::vector<std::string>& extra_subtitles = {});

    // 设置流媒体自定义 HTTP Headers (User-Agent, Referer, Cookie 等)
    void setStreamHeaders(const std::map<std::string, std::string>& headers) {
        stream_headers_ = headers;
    }

    // 基础播放控制
    void togglePlayPause();
    void play();
    void pause();
    bool isPlaying() const { return is_playing_; }
    bool isOsdVisible() const { return osd_visible_; }
    int64_t getCurrentPosition() const { return current_position_; }
    int64_t getTotalDuration() const { return total_duration_; }
    std::string getTitle() const { return video_title_; }
    void seek(int64_t seconds_offset);
    void seekTo(int64_t target_seconds);

    // 打开「选择外部字幕文件」选择器（Y 字幕面板里的入口）。
    // 公开是为了让自动化能验这条路径：`FilePickerActivity::files`
    // 的文件模式（扩展名过滤 / 片名匹配排序 / 同名徽标）此前没有
    // 任何 UI 检查（第 228 轮）。
    void openExternalSubtitlePicker() { promptLoadExternalSubtitle(); }

    // 播放倍速 (1.0x → 1.25x → 1.5x → 2.0x → 0.75x 循环切换)
    void cyclePlaybackSpeed();
    // 按档位前后移动（键盘 [ / ]，delta = -1 / +1）
    void stepPlaybackSpeed(int delta);
    void setPlaybackSpeed(double speed);
    double getPlaybackSpeed() const;

    // 画面比例切换 (自适应, 16:10满屏, 16:9, 4:3, 裁剪)
    void cycleAspectRatio();
    void setAspectRatio(AspectRatioMode mode);

    // OSD 控制栏显隐切换
    void toggleOSD();
    void showOSD(bool show = true);

    // 锁屏防误触
    void toggleTouchLock();
    bool isTouchLocked() const { return touch_locked_; }

    // 音量与亮度
    void setVolume(int volume_0_100);
    int getVolume() const;
    // 静音切换（M 键 / 触控按钮）：记住静音前音量，再按恢复
    void toggleMute();
    bool isMuted() const { return volume_ <= 0; }
    void setBrightness(float brightness_0_1);
    float getBrightness() const;

    // 音视频与字幕轨道控制
    std::vector<TrackInfo> getTracks(const std::string& type);

    // A-B 循环（nPlayer / MX Player 的常用功能，追剧时反复看某个片段）。
    //
    // 状态机：未设置 → 设 A → 设 B 并开始循环 → 清除。
    // A 必须在 B 之前，用户先按靠后位置再按靠前时自动交换。
    // 用 -1 表示「未设置」而不是 0 —— 0 是合法时间点。
    bool abActive() const { return ab_loop_.active(); }
    // 推进状态机，返回给用户的提示文案。
    std::string cycleABLoop();

    // 睡眠定时：设定分钟后自动暂停。minutes=0 表示关闭。
    void setSleepTimer(int minutes);

    // 字幕样式（逻辑在 utils/subtitle_style，可单测）
    SubtitleStyle& subtitleStyle() { return sub_style_; }
    // 把当前样式应用到 mpv（改字号/颜色/描边后调用）
    void applySubtitleStyle();
    bool sleepTimerActive() const { return sleep_timer_.active(); }
    int64_t sleepTimerRemaining() const { return sleep_timer_.remaining(); }
    void selectTrack(const std::string& type, int track_id, bool show_hud = true);
    void setSubtitleDelay(float seconds);
    float getSubtitleDelay() const { return subtitle_delay_; }

    // 加载外部字幕文件（对话框选择路径后调用）
    void loadExternalSubtitle(const std::string& path);

    // 回调事件
    void setOnFinishCallback(std::function<void()> cb) { on_finish_cb_ = cb; }
    void setOnPrevNextCallback(std::function<void(bool is_next)> cb) { on_prev_next_cb_ = cb; }
    // 供 WebPortal 遥控切集（与 OSD 上一集/下一集同一回调）。
    void triggerPrevNext(bool is_next) { if (on_prev_next_cb_) on_prev_next_cb_(is_next); }

    // 打开播放列表（由 PlayerActivity 提供内容与跳转能力）。
    // 若未设置，则按「播放列表」键不会有反应——单文件播放时也没有列表可显示。
    void setOnShowPlaylistCallback(std::function<void()> cb) { on_show_playlist_cb_ = cb; }
    // 打开「更多」抽屉（A-B 循环 / 睡眠定时 / 字幕样式 / 音轨 / 画面比例 / 锁定）。
    void setOnShowMoreCallback(std::function<void()> cb) { on_show_more_cb_ = cb; }
    // 当前打开的一级抽屉入口（播放列表 / 更多），用于 OSD 出口高亮。
    void markOverlayOpened(bool playlist);

    // Borealis 绘制与事件
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style, brls::FrameContext* ctx) override;
    brls::View* getDefaultFocus() override { return this; }

private:
    // 帧末渲染（在 nanoVG 提交之后执行，避免被覆盖）
    void renderMPV();
    void blitVideoTexture(int dst_x, int dst_y, int dst_w, int dst_h);
    void drawOverlay();
    void drawHud(NVGcontext* vg, float x, float y, float width, float height,
                 bool with_top = true);

    // 手柄 OSD 导航焦点项
    // 一级入口当前打开态（字幕 / 播放列表 / 更多）。
    enum class ActiveOverlay {
        None = 0,
        Subtitle,
        Playlist,
        More,
    };
    ActiveOverlay active_overlay_ = ActiveOverlay::None;
    bool overlay_in_front_ = false;
    bool drawer_tools_hidden_ = false;

    enum class OsdFocusItem {
        None = 0,
        ProgressBar,
        Prev,
        SeekBack,
        PlayPause,
        SeekForward,
        Next,
        SubtitleTrack,
        AudioTrack,
        Speed,
        Aspect,
        Playlist,
        Lock,
        More,
        Back
    };
    OsdFocusItem osd_focus_ = OsdFocusItem::PlayPause;
    bool isOsdActive() const;
    void navigateOsdFocus(brls::FocusDirection direction);
    void activateOsdFocus();

    // 触摸控件：触屏用户无法用 A/X/Y 键，必须有一排可点按钮。
    enum class TouchAction {
        PlayPause, SeekBack, SeekForward,
        Prev, Next,            // 上一集 / 下一集
        AudioTrack, SubtitleTrack,
        Aspect,                // 画面比例
        Speed,                 // 倍速
        Lock,                  // 防误触锁
        Playlist,              // 播放列表 / 选集
        More,                  // 更多设置
        VolumeMute,            // 扬声器图标：静音切换
        VolumeSlider,          // 展开后的音量滑杆：点击定位
        Back                   // 退出播放页
    };
    struct HitRect { float x, y, w, h; TouchAction action; };

    // 进度条拖动。
    // 触摸判定区比可视条高得多（可视 8px，判定 44px），
    // 否则手指根本点不中——这是「进度条只能看不能拖」之外的第二层问题。
    struct SeekBarRect {
        float x = 0, y = 0, w = 0, h = 0;   // 可视区域
        float hit_y = 0, hit_h = 0;         // 触摸判定区（以可视条为中心加高）
        bool valid() const { return w > 0.0f && h > 0.0f; }
    };
    SeekBarRect seek_bar_;
    bool seek_dragging_ = false;      // 正在拖动
    double seek_preview_ = 0.0;       // 拖动中的预览位置（不立即 seek）
    double seek_preview_total_ = 0.0; // 拖动开始时的总时长，避免中途变化

    // 把屏幕 x 坐标换算成目标时间（秒）
    double seekBarTimeAt(float px) const;
    // drawTouchControls 每次重绘时刷新 hit_rects_，
    // 与屏幕上的按钮位置严格对应（窗口尺寸变化后自动更新）。
    std::vector<HitRect> hit_rects_;
    // 当前「按下未松手」的按钮，用于绘制按下态（描边加粗）。
    TouchAction locked_action_ = TouchAction::Back;   // 仅当 has_locked_action_ 为真时有效
    bool has_locked_action_ = false;

    // 长按加速：按住屏幕不动约 0.45 秒 → 临时提速，松手恢复。
    // 这是所有成熟播放器都有、而本项目此前缺失的基础功能
    // （跳过片头/快进广告时非常依赖它）。
    bool touch_down_ = false;                 // 手指是否还按着
    bool press_moved_ = false;                // 按下后是否已滑动（滑动就不算长按）
    bool hold_boosting_ = false;              // 当前是否处于长按加速中
    double speed_before_boost_ = 1.0;         // 用于松手后恢复
    std::chrono::steady_clock::time_point press_down_time_{};
    void updateHoldBoost();   // 每帧调用：到达阈值才真正提速
    void beginHoldBoost();
    void endHoldBoost();

    // 上一次点击的落点，用于双击判定（要求两次位置接近）。
    brls::Point last_touch_pos_{};
    void drawTouchControls(NVGcontext* vg, float x, float y, float width, float height,
                           float dy = 0.0f);
    bool hitTouchControls(float px, float py);
    void performTouchAction(TouchAction action);

    struct DrawRect { float x = 0, y = 0, w = 0, h = 0; };
    DrawRect last_draw_;
    bool pending_render_ = false;

    // 离屏渲染资源：mpv 先画到纹理，再由 nanoVG 把纹理合成到界面，
    // 这样视频就被当作普通图层，UI（OSD / 进度条）可以正常叠加在上面。
    unsigned int vid_fbo_ = 0;
    unsigned int vid_tex_ = 0;
    int vid_tex_w_ = 0;
    int vid_tex_h_ = 0;
    int nvg_image_ = 0;
    bool ensureVideoTarget(int w, int h);
    void releaseVideoTarget();

    void initMPV();
    void destroyMPV();
    void checkMPVEvents();
    // duration_ms: 提示停留时间。默认 1500ms 适合「操作反馈」
    //（切倍速、切音轨），但**错误提示需要更久** ——
    // 用户视线可能在别处，1.5 秒后再看就什么都没有了。
    void showHUD(const std::string& icon, const std::string& text,
                 float progress = -1.0f, int64_t duration_ms = 1500);
    std::string getCurrentTimeStr() const;

    // 触控手势
    void setupGestures();
    void setupGestureSelfTest();
    void updateTouchUI();
    void promptLoadExternalSubtitle();

    mpv_handle* mpv_ = nullptr;
    mpv_render_context* mpv_gl_ = nullptr;

    std::string current_file_path_;
    std::string video_title_;
    std::vector<std::string> pending_subtitles_;
    bool is_playing_ = false;
    int64_t current_position_ = 0; // 秒
    int64_t total_duration_ = 0;   // 秒

    // A-B 循环状态机（纯逻辑在 utils/ab_loop，便于单测）
    ABLoop ab_loop_;

    // 睡眠定时（逻辑在 utils/sleep_timer，可单测）
    SleepTimer sleep_timer_;

    // 字幕样式
    SubtitleStyle sub_style_;
    int64_t sleep_tick_accum_ = 0;   // 累计未满 1 秒的小数部分
    int64_t pending_resume_position_ = 0; // 断点续播等待 FILE_LOADED 确认加载
    // 字幕轨延迟就位重试计数。
    //
    // 为什么需要：Android 上实测 FILE_LOADED 触发的瞬间，mpv 的 track-list
    // 里还**没有**内嵌字幕轨（getTracks("sub") 返回 0 条）；而 track-list
    // 的 property-change 事件在此之前就发过了，之后不再重发。
    // 于是「等事件」永远等不到，字幕永远不会被自动选中。
    // 这里改为在每帧 tick 里轮询若干次，拿到轨道就立刻选中。
    int sub_retry_left_ = 0;
    // 格式徽标是否待计算（推迟一帧，避开 FILE_LOADED 时的属性同步等待）
    bool badges_pending_ = false;
    // pause 复位推迟到事件循环外执行（见 FILE_LOADED 分支的注释）
    bool pause_reset_pending_ = false;
    int64_t last_saved_position_ = 0;     // 上次已持久化到历史的秒数（节流落盘）
    int volume_ = 100;
    int volume_before_mute_ = 100;
    float brightness_ = 1.0f;
    // 平台有没有真正的背光接口（Steam Deck / 安卓 / Switch 有，桌面没有）。
    // 有就直接调系统背光，没有才退回「叠一层黑色蒙层」的模拟。
    bool backlight_capable_ = false;
    double playback_speed_ = 1.0;
    // 按语言偏好从候选轨里挑一条：中文优先（chi/zh/zho/cmn/yue），
    // 都不匹配时返回 fallback。音轨与字幕共用。
    static int pickTrackByLang(const std::vector<TrackInfo>& tracks,
                               int fallback);

    // 音轨是否来自「历史记录里的用户选择」。
    // 为 true 时必须尊重它；为 false 时按语言偏好自动选（中文优先）。
    bool audio_pref_from_history_ = false;
    // 字幕轨是否来自历史记录里的用户选择（同 audio_pref_from_history_）。
    bool sub_pref_from_history_ = false;

    AspectRatioMode aspect_mode_ = AspectRatioMode::Auto;
    bool touch_locked_ = false;
    std::chrono::steady_clock::time_point last_a_press_time_{}; // 用于手柄双击 A 快速解锁
    float subtitle_delay_ = 0.0f;
    int selected_sid_ = 1;  // 用户选择的字幕轨（<=0 表示关闭）
    bool subtitle_chosen_ = false;  // 本次加载是否已自动选过字幕
    int selected_aid_ = 1;  // 用户选择的音轨

    // 用于 OSD 顶部信息行（分辨率 / 硬解状态 / 格式徽标）。
    // 在 FILE_LOADED 时向 mpv 查询一次即可，不必每帧读属性。
    struct FormatBadge {
        std::string text;
        bool is_accent = false;
    };
    std::vector<FormatBadge> format_badges_;
    void updateFormatBadges();

    int video_w_ = 0;
    int video_h_ = 0;
    bool hwdec_active_ = false;
    // 触控锁定后轻点屏幕时，短暂显示「已锁定 · 双击解锁」提示。
    std::chrono::steady_clock::time_point lock_hint_until_{};

    // 触控手势状态
    GestureMode current_gesture_ = GestureMode::None;    brls::Point touch_start_point_;
    int64_t seek_start_pos_ = 0;
    int volume_start_ = 100;
    float brightness_start_ = 1.0f;
    std::chrono::steady_clock::time_point last_touch_down_time_;

    // 手势进行中的实时反馈值
    bool gesture_active_ = false;
    bool gesture_double_tap_pending_ = false;
    int64_t gesture_preview_position_ = 0;
    float gesture_accumulatedY_ = 0.0f;
    float gesture_accumulatedX_ = 0.0f;

    // OSD 悬浮显示状态
    bool osd_visible_ = true;
    // 控制栏是不是**用户主动唤出**的（按方向键 / 点屏幕 / 按键操作）。
    //
    // 为什么要单独记：进入播放页时控制栏会自动显示一次（osd_visible_ 初值就是
    // true），并在 4.5 秒内保持「活跃」。B 键的设计是「控制栏显示时先关控制栏，
    // 再按才退出播放页」，但那个设计只对**用户主动唤出**的控制栏成立。
    // 若不区分，用户进播放页立刻按 B，只会看到控制栏消失、页面不退出，
    // 表现成「返回键没反应」，必须再按一次 —— 实测复现，冒烟测试也因此失败。
    bool osd_user_invoked_ = false;
    // OSD 渐显动画（帧率无关：目标翻转时记录起点 alpha 与时刻，每帧按耗时插值）。
    // 背景：此前 osd_shown 是纯 bool，控制栏瞬间出现/消失——「直挺挺显示」。
    float osd_alpha_ = 1.0f;        // 当前透明度 0..1
    float osd_alpha_from_ = 1.0f;   // 本次动画的起点 alpha
    bool  osd_anim_target_ = true;  // 动画目标（true=显示）
    std::chrono::steady_clock::time_point osd_anim_t0_{};  // 动画开始时刻
    std::chrono::steady_clock::time_point last_user_action_time_;
    // 桌面键鼠：鼠标移动显示/保持 OSD；播放空闲时自动隐藏指针。
    std::chrono::steady_clock::time_point player_enter_time_{};
    brls::Point last_mouse_pos_{};
    bool has_last_mouse_pos_ = false;
    void updateMouseInteraction();

    // OSD 悬停提示 / 时间气泡 / 音量滑杆
    OsdFocusItem osd_hover_item_ = OsdFocusItem::None;
    std::chrono::steady_clock::time_point osd_hover_t0_{};
    OsdFocusItem osd_focus_seen_ = OsdFocusItem::None;
    std::chrono::steady_clock::time_point osd_focus_t0_{};
    bool osd_bar_hover_ = false;
    float osd_volume_anim_ = 0.0f;
    float osd_volume_from_ = 0.0f;
    bool osd_volume_target_ = false;
    std::chrono::steady_clock::time_point osd_volume_t0_{};
    float osd_volume_slider_x_ = 0.0f;
    float osd_volume_slider_y_ = 0.0f;
    float osd_volume_slider_w_ = 0.0f;
    float osd_volume_slider_h_ = 0.0f;
    std::string hud_icon_;
    std::string hud_text_;
    float hud_progress_ = -1.0f;
    std::chrono::steady_clock::time_point hud_expire_time_;

    std::function<void()> on_finish_cb_;
    bool eof_fired_ = false;   // 防止 eof-reached 重复触发连播
    bool file_loaded_ = false;  // 已收到 FILE_LOADED，才接受 eof 信号
    std::chrono::steady_clock::time_point last_eof_time_{};  // 连播防抖
    std::function<void(bool)> on_prev_next_cb_;
    std::function<void()> on_show_playlist_cb_;
    std::function<void()> on_show_more_cb_;
    std::map<std::string, std::string> stream_headers_;
};

} // namespace muvik
