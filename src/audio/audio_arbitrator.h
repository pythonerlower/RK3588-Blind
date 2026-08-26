#ifndef RK3588_BLIND_AUDIO_AUDIO_ARBITRATOR_H
#define RK3588_BLIND_AUDIO_AUDIO_ARBITRATOR_H

#include <atomic>
#include <chrono>
#include <cstdint>

namespace rk3588_blind {

struct AudioArbitratorStats {
    uint64_t playback_starts = 0U;
    uint64_t playback_ends = 0U;
    uint64_t suppressed_checks = 0U;
};

/*
 * half-duplex 门控：播放时立即屏蔽 ASR，播放结束后继续保护一小段时间，
 * 让 ALSA/Pulse 中尚未播完的缓冲耗尽。这里只控制识别，不停止硬件采集。
 */
class AudioArbitrator {
public:
    explicit AudioArbitrator(std::chrono::milliseconds guard_interval);

    bool IsValid() const;
    void OnPlaybackState(bool playing,
                         std::chrono::steady_clock::time_point now =
                             std::chrono::steady_clock::now());
    bool ShouldSuppressAsr();
    bool ShouldSuppressAsrAt(std::chrono::steady_clock::time_point now) const;
    AudioArbitratorStats GetStats() const;

private:
    static int64_t ToNanoseconds(std::chrono::steady_clock::time_point time);

    const std::chrono::milliseconds guard_interval_;
    std::atomic<bool> playing_{false};
    std::atomic<int64_t> mute_until_ns_{0};
    std::atomic<uint64_t> playback_starts_{0U};
    std::atomic<uint64_t> playback_ends_{0U};
    std::atomic<uint64_t> suppressed_checks_{0U};
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_AUDIO_AUDIO_ARBITRATOR_H
