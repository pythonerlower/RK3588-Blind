#include "audio/priority_audio_queue.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace rk3588_blind {

PriorityAudioQueue::PriorityAudioQueue(size_t capacity) : capacity_(capacity) {}

bool PriorityAudioQueue::IsValid() const
{
    return capacity_ != 0U;
}

PriorityQueuePushResult PriorityAudioQueue::Push(AudioMessage message)
{
    PriorityQueuePushResult result = PriorityQueuePushResult::kPushed;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (closed_ || capacity_ == 0U) return PriorityQueuePushResult::kClosed;
        if (queue_.size() == capacity_) {
            if (message.priority <= queue_.back().priority) {
                return PriorityQueuePushResult::kDroppedIncoming;
            }
            queue_.pop_back();
            result = PriorityQueuePushResult::kDroppedLowerPriority;
        }
        const auto position = std::find_if(
            queue_.begin(), queue_.end(), [&message](const AudioMessage &queued) {
                return queued.priority < message.priority;
            });
        queue_.insert(position, std::move(message));
        high_watermark_ = std::max(high_watermark_, queue_.size());
    }
    condition_.notify_one();
    return result;
}

bool PriorityAudioQueue::WaitPop(AudioMessage *message)
{
    if (message == nullptr) return false;
    std::unique_lock<std::mutex> lock(mutex_);
    condition_.wait(lock, [this] { return closed_ || !queue_.empty(); });
    if (queue_.empty()) return false;
    *message = std::move(queue_.front());
    queue_.pop_front();
    return true;
}

size_t PriorityAudioQueue::ClearBelow(int32_t minimum_priority)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const size_t before = queue_.size();
    queue_.erase(std::remove_if(queue_.begin(), queue_.end(),
                                [minimum_priority](const AudioMessage &message) {
                                    return message.priority < minimum_priority;
                                }),
                 queue_.end());
    return before - queue_.size();
}

size_t PriorityAudioQueue::Clear()
{
    std::lock_guard<std::mutex> lock(mutex_);
    const size_t removed = queue_.size();
    queue_.clear();
    return removed;
}

void PriorityAudioQueue::Close()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        closed_ = true;
    }
    condition_.notify_all();
}

size_t PriorityAudioQueue::Size() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.size();
}

size_t PriorityAudioQueue::HighWatermark() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return high_watermark_;
}

int32_t PriorityAudioQueue::HighestPriority() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.empty() ? std::numeric_limits<int32_t>::min()
                          : queue_.front().priority;
}

}  // namespace rk3588_blind
