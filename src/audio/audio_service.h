#ifndef RK3588_BLIND_AUDIO_AUDIO_SERVICE_H
#define RK3588_BLIND_AUDIO_AUDIO_SERVICE_H

#include <functional>
#include <memory>
#include <string>

#include "audio/asr_result.h"
#include "audio/audio_arbitrator.h"
#include "audio/audio_capture.h"
#include "audio/audio_message.h"
#include "audio/audio_playback.h"
#include "audio/audio_runtime_config.h"
#include "audio/vad_asr_worker.h"

namespace rk3588_blind {

struct AudioServiceStats {
    AudioCaptureStats capture;
    VadAsrStats vad_asr;
    AudioPlaybackStats playback;
    AudioArbitratorStats arbitration;
    uint64_t self_asr_false_triggers = 0U;
    size_t pcm_queue_depth = 0U;
    size_t pcm_queue_high_watermark = 0U;
};

class AudioService {
public:
    using ResultCallback = std::function<void(const AsrResult &)>;

    explicit AudioService(AudioServiceConfig config);
    ~AudioService();
    AudioService(const AudioService &) = delete;
    AudioService &operator=(const AudioService &) = delete;

    /* Start/Stop 由编排线程串行调用；Speak 可由视觉 callback 并发调用。 */
    bool Start(ResultCallback callback, std::string *error);
    bool Speak(std::string text, int32_t priority = kAudioPriorityNormal);
    bool Speak(std::string text, int32_t priority,
               std::chrono::steady_clock::time_point source_timestamp);
    bool RepeatLast();
    void CancelNoncritical();
    void StopPlayback();
    void Stop();
    bool IsRunning() const;
    AudioServiceStats GetStats() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_AUDIO_AUDIO_SERVICE_H
