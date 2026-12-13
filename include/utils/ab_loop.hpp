#pragma once

#include <cstdint>
#include <string>

namespace muvik {

// A-B 循环的状态机（纯逻辑，不依赖 mpv / UI）。
//
// 抽出来的原因：这段逻辑有三个容易写错的地方 ——
//   1. 用户先按靠后位置再按靠前位置，必须自动交换，否则永远不触发
//   2. 区间过短（<1 秒）大概率是误触，应保持等 B 而不是开始循环
//   3. 用 -1 而非 0 表示「未设置」，因为 0 是合法时间点
//
// 放在 MPVPlayerView 里就只能靠 GUI 验证；抽成纯函数后可以单测。
class ABLoop {
public:
    // 未设置 → 设 A → 设 B 并开始循环 → 清除。
    // now: 当前播放位置（秒）。返回给用户看的提示（含时间点）。
    // 返回的第一个字段是「提示文案是否有效」，由调用方翻译；
    // 这里只产出结构化的结果，避免把 i18n 依赖带进来。
    enum class Step {
        SetA,       // 刚记录 A 点
        SetB,       // 刚记录 B 点，开始循环
        Cleared,    // 已清除
        TooShort,   // B-A 太短，未生效（仍是只有 A 的状态）
    };

    Step cycle(int64_t now);

    bool active() const { return a_ >= 0 && b_ > a_; }
    int64_t a() const { return a_; }
    int64_t b() const { return b_; }
    void clear() { a_ = -1; b_ = -1; }

private:
    int64_t a_ = -1;
    int64_t b_ = -1;
};

} // namespace muvik
