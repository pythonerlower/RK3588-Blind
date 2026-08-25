#ifndef RK3588_BLIND_AUDIO_AUDIO_TYPES_H
#define RK3588_BLIND_AUDIO_AUDIO_TYPES_H

#include <chrono>
#include <cstdint>
#include <vector>

namespace rk3588_blind {

constexpr uint32_t kAudioSampleRateHz = 16000U;
constexpr uint32_t kAudioChannels = 1U;
constexpr uint32_t kAudioVadWindowSamples = 512U;

struct PcmFrame {
    uint64_t sequence = 0U;
    std::chrono::steady_clock::time_point captured_at{};
    std::vector<int16_t> samples;
};

enum class VadState {
    kSilence = 0,
    kSpeechBegin,
    kSpeaking,
    kSpeechEnd,
};

const char *VadStateName(VadState state);

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_AUDIO_AUDIO_TYPES_H
