#ifndef RK3588_BLIND_AUDIO_AUDIO_CAPTURE_H
#define RK3588_BLIND_AUDIO_AUDIO_CAPTURE_H

#include <cstdint>
#include <memory>
#include <string>

#include "audio/audio_runtime_config.h"
#include "audio/bounded_queue.h"

namespace rk3588_blind {

struct AudioCaptureStats {
    uint64_t captured_frames = 0U;
    uint64_t captured_samples = 0U;
    uint64_t queue_drops = 0U;
    uint64_t overruns = 0U;
    uint64_t recoveries = 0U;
    uint64_t read_errors = 0U;
    uint64_t nonzero_samples = 0U;
    int32_t last_peak = 0;
};

/*
 * ALSA capture 的唯一所有者。Start/Stop 不可并发调用；采集线程只访问 queue，
 * 不调用 VAD/ASR，因此慢推理无法阻塞硬件读取。
 */
class AudioCapture {
public:
    explicit AudioCapture(AudioCaptureConfig config);
    ~AudioCapture();
    AudioCapture(const AudioCapture &) = delete;
    AudioCapture &operator=(const AudioCapture &) = delete;

    bool Start(DropOldestQueue<PcmFrame> *queue, std::string *error);
    void Stop();
    bool IsRunning() const;
    AudioCaptureStats GetStats() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_AUDIO_AUDIO_CAPTURE_H
