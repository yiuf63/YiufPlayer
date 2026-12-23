// 单元测试：统一取消令牌与任务组
#include "utils/task_cancel.hpp"
#include "test_framework.hpp"

#include <atomic>
#include <chrono>
#include <thread>

using namespace muvik;

int main() {
    TEST_SUITE();

    TEST_BEGIN("取消令牌 / 初始未取消");
    {
        CancellationToken t;
        CHECK_FALSE(t.cancelled(), "初始未取消");
        CHECK_TRUE(static_cast<bool>(t), "bool 转换表示仍可运行");
        t.cancel();
        CHECK_TRUE(t.cancelled(), "cancel 后立即为已取消");
        CHECK_FALSE(static_cast<bool>(t), "bool 转换表示已取消");
    }

    TEST_BEGIN("取消令牌 / 可取消等待");
    {
        CancellationToken t;
        const auto start = std::chrono::steady_clock::now();
        const bool cancelled = t.waitFor(10);
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
        CHECK_FALSE(cancelled, "未取消时 waitFor 正常超时返回 false");
        CHECK_TRUE(elapsed >= 5, "确实等待了接近给定时间");

        std::thread([&t]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            t.cancel();
        }).detach();
        const auto start2 = std::chrono::steady_clock::now();
        const bool woken = t.waitFor(5000);
        const auto elapsed2 = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start2).count();
        CHECK_TRUE(woken, "cancel 会唤醒等待");
        CHECK_TRUE(elapsed2 < 1000, "被唤醒而不是等满 5 秒");
    }

    TEST_BEGIN("任务组 / 析构取消全部任务");
    {
        std::atomic<int> started{0};
        std::atomic<int> stopped{0};
        {
            TaskGroup group;
            for (int i = 0; i < 4; ++i) {
                group.spawn([&](CancellationToken token) {
                    started.fetch_add(1);
                    while (!token.cancelled()) token.waitFor(50);
                    stopped.fetch_add(1);
                });
            }
            for (int i = 0; i < 100 && started.load() < 4; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            CHECK_EQ(started.load(), 4, "4 个任务均已启动");
        }
        for (int i = 0; i < 200 && stopped.load() < 4; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        CHECK_EQ(stopped.load(), 4, "任务组析构后所有后台任务在检查点退出");
    }

    TEST_END();
    return TEST_SUMMARY();
}
