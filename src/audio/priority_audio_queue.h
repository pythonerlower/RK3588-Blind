#ifndef RK3588_BLIND_AUDIO_PRIORITY_AUDIO_QUEUE_H
#define RK3588_BLIND_AUDIO_PRIORITY_AUDIO_QUEUE_H

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>

#include "audio/audio_message.h"

namespace rk3588_blind {

enum class PriorityQueuePushResult {
    kPushed = 0,
    kDroppedLowerPriority,
    kDroppedIncoming,
    kClosed,
};

/* 固定容量、同优先级 FIFO；高优先级可淘汰队尾低优先级，但生产者永不阻塞。 */
class PriorityAudioQueue {
public:
    explicit PriorityAudioQueue(size_t capacity);
    PriorityAudioQueue(const PriorityAudioQueue &) = delete;
    PriorityAudioQueue &operator=(const PriorityAudioQueue &) = delete;

    bool IsValid() const;
    PriorityQueuePushResult Push(AudioMessage message);
    bool WaitPop(AudioMessage *message);
    size_t ClearBelow(int32_t minimum_priority);
    size_t Clear();
    void Close();
    size_t Size() const;
    size_t HighWatermark() const;
    int32_t HighestPriority() const;

private:
    const size_t capacity_;
    mutable std::mutex mutex_;
    std::condition_variable condition_;
    std::deque<AudioMessage> queue_;
    size_t high_watermark_ = 0U;
    bool closed_ = false;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_AUDIO_PRIORITY_AUDIO_QUEUE_H
