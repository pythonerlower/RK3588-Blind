#ifndef RK3588_BLIND_VIDEO_LATEST_FRAME_H
#define RK3588_BLIND_VIDEO_LATEST_FRAME_H

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <utility>

namespace rk3588_blind {

/* 单槽 Latest Frame：消费者变慢时覆盖旧值，避免历史帧无界积压。 */
template <typename T>
class LatestFrameSlot {
public:
    LatestFrameSlot() = default;
    LatestFrameSlot(const LatestFrameSlot &) = delete;
    LatestFrameSlot &operator=(const LatestFrameSlot &) = delete;

    bool Push(T &&value)
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopped_) {
                return false;
            }
            if (has_value_) {
                overwritten_count_.fetch_add(1U, std::memory_order_relaxed);
            }
            value_ = std::move(value);
            has_value_ = true;
        }
        condition_.notify_one();
        return true;
    }

    bool WaitPop(T *value)
    {
        if (value == nullptr) {
            return false;
        }
        std::unique_lock<std::mutex> lock(mutex_);
        condition_.wait(lock, [this] { return stopped_ || has_value_; });
        if (!has_value_) {
            return false;
        }
        *value = std::move(value_);
        has_value_ = false;
        return true;
    }

    void Stop()
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopped_ = true;
            has_value_ = false;
        }
        condition_.notify_all();
    }

    uint64_t OverwrittenCount() const
    {
        return overwritten_count_.load(std::memory_order_relaxed);
    }

    size_t Size() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return has_value_ ? 1U : 0U;
    }

private:
    mutable std::mutex mutex_;
    std::condition_variable condition_;
    T value_{};
    bool has_value_ = false;
    bool stopped_ = false;
    std::atomic<uint64_t> overwritten_count_{0U};
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_VIDEO_LATEST_FRAME_H
