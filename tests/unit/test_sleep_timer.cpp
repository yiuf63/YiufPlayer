// 单元测试：睡眠定时状态机
//
// 覆盖三个易错点：
//   1. 暂停期间不该继续倒计时（靠「不喂 tick」实现，这里验证 tick 语义）
//   2. 多次设置是覆盖而非叠加
//   3. 到点后不自动关闭，由调用方决定动作（否则会重复触发）

#include "utils/sleep_timer.hpp"
#include "test_framework.hpp"

using muvik::SleepTimer;

int main() {
    TEST_SUITE();

    // 设定与倒计时
    {
        SleepTimer st;
        CHECK_FALSE(st.active(), "初始未激活");
        st.set(15, SleepTimer::Mode::PausePlayback);
        CHECK_TRUE(st.active(), "设置后激活");
        CHECK_EQ(st.remaining(), 15 * 60, "剩余 15 分钟");
        CHECK_TRUE(st.mode() == SleepTimer::Mode::PausePlayback, "模式为暂停");
    }

    // 倒计时到点
    {
        SleepTimer st;
        st.set(1, SleepTimer::Mode::PausePlayback);   // 60 秒
        CHECK_FALSE(st.tick(30), "走 30 秒未到点");
        CHECK_EQ(st.remaining(), 30, "剩 30 秒");
        CHECK_FALSE(st.tick(29), "走 29 秒未到点");
        CHECK_EQ(st.remaining(), 1, "剩 1 秒");
        CHECK_TRUE(st.tick(1), "走 1 秒正好到点");
        CHECK_EQ(st.remaining(), 0, "剩余归零");
    }

    // 到点后不自动关闭 —— 由调用方执行动作后自己 cancel。
    // 若自动置 Off，调用方若在一次判定里漏了动作就永远停不下来。
    {
        SleepTimer st;
        st.set(1, SleepTimer::Mode::ExitPlayer);
        CHECK_TRUE(st.tick(60), "到点返回 true");
        // 此时仍 active（由调用方处理），再 tick 不应再次返回 true
        CHECK_FALSE(st.tick(10), "到点后不再重复触发");
    }

    // 多次设置是覆盖，不是叠加
    {
        SleepTimer st;
        st.set(60, SleepTimer::Mode::PausePlayback);
        CHECK_EQ(st.remaining(), 3600, "先设 60 分钟");
        st.set(15, SleepTimer::Mode::ExitPlayer);
        CHECK_EQ(st.remaining(), 900, "再设 15 分钟应覆盖（不是 4500）");
        CHECK_TRUE(st.mode() == SleepTimer::Mode::ExitPlayer, "模式也跟着换");
    }

    // set(0) 等于关闭
    {
        SleepTimer st;
        st.set(30, SleepTimer::Mode::PausePlayback);
        CHECK_TRUE(st.active(), "30 分钟激活");
        st.set(0, SleepTimer::Mode::PausePlayback);
        CHECK_FALSE(st.active(), "设 0 分钟后不再激活");
    }

    // cancel 后 tick 无效
    {
        SleepTimer st;
        st.set(5, SleepTimer::Mode::PausePlayback);
        st.cancel();
        CHECK_FALSE(st.active(), "cancel 后未激活");
        CHECK_FALSE(st.tick(1000), "cancel 后 tick 不触发");
    }

    // 时间格式化
    {
        char buf[32];
        SleepTimer::formatRemaining(59, buf, sizeof(buf));
        CHECK_TRUE(std::string(buf) == "0:59", "59 秒 -> 0:59");
        SleepTimer::formatRemaining(90, buf, sizeof(buf));
        CHECK_TRUE(std::string(buf) == "1:30", "90 秒 -> 1:30");
        SleepTimer::formatRemaining(3661, buf, sizeof(buf));
        CHECK_TRUE(std::string(buf) == "1:01:01", "3661 秒 -> 1:01:01");
        SleepTimer::formatRemaining(0, buf, sizeof(buf));
        CHECK_TRUE(std::string(buf) == "0:00", "0 秒 -> 0:00");
    }

    return TEST_SUMMARY();
}
