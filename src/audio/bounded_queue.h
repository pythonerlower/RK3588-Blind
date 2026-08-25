#ifndef RK3588_BLIND_AUDIO_BOUNDED_QUEUE_H
#define RK3588_BLIND_AUDIO_BOUNDED_QUEUE_H

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <utility>

namespace rk3588_blind {

enum class QueuePushResult {
    kPushed = 0,
    kDroppedOldest,
    kClosed,
};

/*
 * 实时音频队列只允许固定容量。生产者永不等待消费者；满载时覆盖最旧数据，
 * 使 ASR 过载不会反压 ALSA capture。消费者必须用帧序号识别中间缺口。
 */
template <typename T>
class DropOldestQueue {
public:
    explicit DropOldestQueue(size_t capacity) : capacity_(capacity) {}
    DropOldestQueue(const DropOldestQueue &) = delete;
    DropOldestQueue &operator=(const DropOldestQueue &) = delete;

    bool IsValid() const { return capacity_ != 0U; }

    QueuePushResult Push(T value)
    {
        bool dropped = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (closed_ || capacity_ == 0U) {
                return QueuePushResult::kClosed;
            }
            if (queue_.size() == capacity_) {
                queue_.pop_front();
                ++dropped_count_;
                dropped = true;
            }
            queue_.push_back(std::move(value));
            if (queue_.size() > high_watermark_) {
                high_watermark_ = queue_.size();
            }
        }
        condition_.notify_one();
        return dropped ? QueuePushResult::kDroppedOldest : QueuePushResult::kPushed;
    }

    bool WaitPop(T *value)
    {
        if (value == nullptr) {
            return false;
        }
        std::unique_lock<std::mutex> lock(mutex_);
        condition_.wait(lock, [this] { return closed_ || !queue_.empty(); });
        if (queue_.empty()) {
            return false;
        }
        *value = std::move(queue_.front());
        queue_.pop_front();
        return true;
    }

    void Close()
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            closed_ = true;
        }
        condition_.notify_all();
    }

    size_t Clear()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const size_t removed = queue_.size();
        queue_.clear();
        return removed;
    }

    size_t Size() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return queue_.size();
    }

    size_t Capacity() const { return capacity_; }

    uint64_t DroppedCount() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return dropped_count_;
    }

    size_t HighWatermark() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return high_watermark_;
    }

    bool IsClosed() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return closed_;
    }

private:
    const size_t capacity_;
    mutable std::mutex mutex_;
    std::condition_variable condition_;
    std::deque<T> queue_;
    uint64_t dropped_count_ = 0U;
    size_t high_watermark_ = 0U;
    bool closed_ = false;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_AUDIO_BOUNDED_QUEUE_H
