#include "utils/sleep_timer.hpp"

#include <cstdio>

namespace muvik {

void SleepTimer::formatRemaining(int64_t seconds, char* buf, int buflen) {
    if (seconds < 0) seconds = 0;
    const int64_t h = seconds / 3600;
    const int64_t m = (seconds % 3600) / 60;
    const int64_t s = seconds % 60;
    if (h > 0) {
        std::snprintf(buf, static_cast<size_t>(buflen), "%lld:%02lld:%02lld",
                      static_cast<long long>(h), static_cast<long long>(m),
                      static_cast<long long>(s));
    } else {
        std::snprintf(buf, static_cast<size_t>(buflen), "%lld:%02lld",
                      static_cast<long long>(m), static_cast<long long>(s));
    }
}

} // namespace muvik
