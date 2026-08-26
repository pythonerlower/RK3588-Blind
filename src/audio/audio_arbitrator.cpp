#include "audio/audio_arbitrator.h"

#include <limits>

namespace rk3588_blind {

AudioArbitrator::AudioArbitrator(std::chrono::milliseconds guard_interval)
    : guard_interval_(guard_interval) {}

bool AudioArbitrator::IsValid() const
{
    return guard_interval_.count() >= 0 && guard_interval_.count() <= 2000;
}

int64_t AudioArbitrator::ToNanoseconds(std::chrono::steady_clock::time_point time)
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               time.time_since_epoch()).count();
}

void AudioArbitrator::OnPlaybackState(bool playing,
                                      std::chrono::steady_clock::time_point now)
{
    playing_.store(playing, std::memory_order_release);
    if (playing) {
        playback_starts_.fetch_add(1U, std::memory_order_relaxed);
        mute_until_ns_.store(std::numeric_limits<int64_t>::max(), std::memory_order_release);
    } else {
        playback_ends_.fetch_add(1U, std::memory_order_relaxed);
        const auto until = now + guard_interval_;
        mute_until_ns_.store(ToNanoseconds(until), std::memory_order_release);
    }
}

bool AudioArbitrator::ShouldSuppressAsr()
{
    const bool suppressed = ShouldSuppressAsrAt(std::chrono::steady_clock::now());
    if (suppressed) suppressed_checks_.fetch_add(1U, std::memory_order_relaxed);
    return suppressed;
}

bool AudioArbitrator::ShouldSuppressAsrAt(std::chrono::steady_clock::time_point now) const
{
    return playing_.load(std::memory_order_acquire) ||
           ToNanoseconds(now) < mute_until_ns_.load(std::memory_order_acquire);
}

AudioArbitratorStats AudioArbitrator::GetStats() const
{
    AudioArbitratorStats stats;
    stats.playback_starts = playback_starts_.load(std::memory_order_relaxed);
    stats.playback_ends = playback_ends_.load(std::memory_order_relaxed);
    stats.suppressed_checks = suppressed_checks_.load(std::memory_order_relaxed);
    return stats;
}

}  // namespace rk3588_blind
