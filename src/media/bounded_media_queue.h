#ifndef RK3588_BLIND_MEDIA_BOUNDED_MEDIA_QUEUE_H_
#define RK3588_BLIND_MEDIA_BOUNDED_MEDIA_QUEUE_H_

#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <queue>
#include <utility>

namespace rk3588_blind {

// 录像和网络属于非安全关键旁路：容量耗尽时必须丢弃新帧，禁止反压摄像头和 AI。
template <typename T>
class BoundedMediaQueue {
public:
    explicit BoundedMediaQueue(size_t capacity) : capacity_(capacity) {}

    BoundedMediaQueue(const BoundedMediaQueue &) = delete;
    BoundedMediaQueue &operator=(const BoundedMediaQueue &) = delete;

    bool TryPush(T value)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopped_ || capacity_ == 0U || queue_.size() >= capacity_) return false;
        queue_.push(std::move(value));
        if (queue_.size() > high_watermark_) high_watermark_ = queue_.size();
        condition_.notify_one();
        return true;
    }

    bool WaitPop(T *value)
    {
        if (value == nullptr) return false;
        std::unique_lock<std::mutex> lock(mutex_);
        condition_.wait(lock, [this] { return stopped_ || !queue_.empty(); });
        if (queue_.empty()) return false;
        *value = std::move(queue_.front());
        queue_.pop();
        return true;
    }

    void Stop()
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopped_ = true;
        }
        condition_.notify_all();
    }

    size_t Size() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return queue_.size();
    }

    size_t HighWatermark() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return high_watermark_;
    }

private:
    const size_t capacity_;
    mutable std::mutex mutex_;
    std::condition_variable condition_;
    std::queue<T> queue_;
    size_t high_watermark_ = 0U;
    bool stopped_ = false;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_MEDIA_BOUNDED_MEDIA_QUEUE_H_
