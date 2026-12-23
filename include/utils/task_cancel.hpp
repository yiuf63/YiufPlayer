#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace muvik {

// 统一的异步任务取消令牌。
//
// 此前各 Activity 用 `shared_ptr<atomic<bool>>` 防回调访问已销毁对象，
// 但那只保护回调，**挡不住后台工作本身**：扫描大目录、网络请求、
// 抽缩略图、刮削请求在页面销毁后仍会继续跑。多次进出页面会累积
// detached 线程（第 104 轮审阅指出的 P1）。
//
// CancellationToken 同时承担两件事：
//   · `cancelled()`：回调/循环里最先检查（替代裸 atomic bool）
//   · `waitFor(ms)`：可被 cancel() 立即唤醒的 sleep，后台线程不用干等
class CancellationToken {
public:
    CancellationToken() : state_(std::make_shared<State>()) {}

    void cancel() {
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            state_->cancelled.store(true, std::memory_order_release);
        }
        state_->cv.notify_all();
    }

    bool cancelled() const {
        return state_->cancelled.load(std::memory_order_acquire);
    }

    // 可取消的等待：返回 true 表示已取消，调用方应尽快退出。
    bool waitFor(int64_t ms) const {
        if (ms <= 0) return cancelled();
        std::unique_lock<std::mutex> lock(state_->mutex);
        if (state_->cv.wait_for(lock, std::chrono::milliseconds(ms),
                                [this]() { return state_->cancelled.load(); })) {
            return true;
        }
        return false;
    }

    explicit operator bool() const { return !cancelled(); }

private:
    struct State {
        std::atomic<bool> cancelled{false};
        std::mutex mutex;
        std::condition_variable cv;
    };
    std::shared_ptr<State> state_;
};

// 一个 Activity / 页面持有的任务组：所有经它启动的后台任务共享取消语义。
// 析构时自动 cancel 全部令牌；线程本身仍 detach（不能在 UI 线程里
// 等待一个可能卡在 DNS / 网络超时的线程），但任务循环会在下一个检查点退出。
class TaskGroup {
public:
    // 创建一个登记在本组里的令牌（适合只需取消一个长任务的场景）。
    CancellationToken token() {
        auto token = CancellationToken();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            tokens_.push_back(token);
        }
        return token;
    }

    // 启动一个后台任务；fn 接收自己的取消令牌。返回该令牌。
    CancellationToken spawn(std::function<void(CancellationToken)> fn) {
        auto token = CancellationToken();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            tokens_.push_back(token);
        }
        std::thread([fn = std::move(fn), token]() mutable {
            try {
                if (fn) fn(token);
            } catch (...) {}
        }).detach();
        return token;
    }

    void cancelAll() {
        std::vector<CancellationToken> copy;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            copy = tokens_;
        }
        for (auto& t : copy) t.cancel();
    }

    ~TaskGroup() { cancelAll(); }

private:
    std::mutex mutex_;
    std::vector<CancellationToken> tokens_;
};

} // namespace muvik
