#ifndef RK3588_BLIND_AUDIO_AUDIO_PLAYBACK_H
#define RK3588_BLIND_AUDIO_AUDIO_PLAYBACK_H

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "audio/audio_message.h"
#include "audio/audio_runtime_config.h"

namespace rk3588_blind {

struct AudioPlaybackStats {
    uint64_t enqueued = 0U;
    uint64_t queue_drops = 0U;
    uint64_t synthesized = 0U;
    uint64_t synthesis_failures = 0U;
    uint64_t underruns = 0U;
    uint64_t recoveries = 0U;
    uint64_t write_errors = 0U;
    uint64_t interrupted = 0U;
    uint64_t priority_preemptions = 0U;
    uint64_t noncritical_canceled = 0U;
    uint64_t written_samples = 0U;
    size_t queue_depth = 0U;
    size_t queue_high_watermark = 0U;
    double last_first_audio_ms = 0.0;
};

/*
 * 单一 playback worker 长期持有 eSpeak 与 ALSA handle。Enqueue 可并发调用；
 * Start/Stop 不可并发调用。文本直接走库 API，不拼接 shell 命令。
 */
class AudioPlayback {
public:
    using StateCallback = std::function<void(bool)>;
    explicit AudioPlayback(AudioPlaybackConfig config);
    ~AudioPlayback();
    AudioPlayback(const AudioPlayback &) = delete;
    AudioPlayback &operator=(const AudioPlayback &) = delete;

    bool Start(StateCallback state_callback, std::string *error);
    bool Enqueue(AudioMessage message);
    void Interrupt();
    void CancelBelow(int32_t minimum_priority);
    void Stop();
    bool IsRunning() const;
    AudioPlaybackStats GetStats() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_AUDIO_AUDIO_PLAYBACK_H
