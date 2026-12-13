#include "utils/ab_loop.hpp"

namespace muvik {

ABLoop::Step ABLoop::cycle(int64_t now) {
    if (a_ < 0) {
        a_ = now;
        b_ = -1;
        return Step::SetA;
    }

    if (b_ < 0) {
        // 用户按在了 A 之前 —— 自动交换。
        // 不交换的话 current_pos >= b_ 永远不成立，循环不会触发，
        // 用户会认为「设了没用」。
        if (now <= a_) {
            b_ = a_;
            a_ = now;
        } else {
            b_ = now;
        }
        // 区间太短（<1 秒）判为误触：保持只有 A 的状态，等用户再按。
        if (b_ - a_ < 1) {
            b_ = -1;
            return Step::TooShort;
        }
        return Step::SetB;
    }

    clear();
    return Step::Cleared;
}

} // namespace muvik
