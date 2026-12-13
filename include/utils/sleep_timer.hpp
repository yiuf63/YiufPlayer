#pragma once

#include <cstdint>

namespace muvik {

// 睡眠定时（Sleep Timer）。
//
// 常见于 nPlayer / MX Player：设定一段时间后自动暂停或退出，
// 用于「睡前看剧，不想爬起来关」。
//
// ## 为什么抽成纯逻辑
//
// 三个容易写错的地方，都靠单测覆盖而不靠 GUI：
//   1. **暂停期间不该继续倒计时**。用户在 15 分钟时暂停去倒水，
//      回来发现定时已经走完了 —— 那不是用户设的时间。
//   2. **seek / 切换剧集不该重置**。定时是「从现在起 N 分钟」，
//      与播放进度无关；跟着进度重置会让定时永远不到点。
//   3. **多次设置要覆盖，不是叠加**。用户改成 30 分钟时，
//      期望的是 30 分钟后停，不是「先 15 再 30」。
//
// ## 时间源
//
// 用「已播放的秒数」而不是墙钟（steady_clock）——
// 这样暂停时只要不喂 tick 就自然停止计时，不需要额外状态。
class SleepTimer {
public:
    enum class Mode {
        Off,
        PausePlayback,   // 到点暂停（默认，最轻）
        ExitPlayer,      // 到点退出播放页
    };

    // 常用档位（分钟）。0 表示关闭。
    static constexpr int kPresets[] = {0, 15, 30, 45, 60, 90};

    void set(int minutes, Mode mode) {
        remaining_ = static_cast<int64_t>(minutes) * 60;
        total_ = remaining_;
        mode_ = (minutes > 0) ? mode : Mode::Off;
    }

    // 秒级设定。生产界面用分钟档位（set），自动化测试用这个 ——
    // 状态机的 tick() 本来就是秒级的，没必要为了测试等一整分钟。
    void setSeconds(int64_t seconds, Mode mode) {
        remaining_ = seconds > 0 ? seconds : 0;
        total_ = remaining_;
        mode_ = (seconds > 0) ? mode : Mode::Off;
    }

    void cancel() { remaining_ = 0; total_ = 0; mode_ = Mode::Off; }

    // 喂入时间增量（秒）。只在「正在播放」时调用。
    // 返回 true 表示此刻到点，调用方应执行 mode() 对应的动作。
    bool tick(int64_t delta_seconds) {
        if (!active() || delta_seconds <= 0) return false;
        remaining_ -= delta_seconds;
        if (remaining_ <= 0) {
            remaining_ = 0;
            return true;      // 到点。不自动置 Off —— 由调用方决定
        }
        return false;
    }

    bool active() const { return mode_ != Mode::Off && remaining_ > 0; }
    Mode mode() const { return mode_; }
    int64_t remaining() const { return remaining_; }
    int64_t total() const { return total_; }

    // 剩余时间的显示文本：「14:32」或「1:05:00」
    // 纯函数，便于单测（不需要实例状态之外的依赖）。
    static void formatRemaining(int64_t seconds, char* buf, int buflen);

private:
    int64_t remaining_ = 0;   // 剩余秒数
    int64_t total_ = 0;       // 设定时的总秒数（用于画进度环）
    Mode mode_ = Mode::Off;
};

} // namespace muvik
