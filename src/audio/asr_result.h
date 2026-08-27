#ifndef RK3588_BLIND_AUDIO_ASR_RESULT_H
#define RK3588_BLIND_AUDIO_ASR_RESULT_H

#include <chrono>
#include <cstdint>
#include <string>

namespace rk3588_blind {

enum class VoiceCommand {
    kUnknown = 0,
    kDescribeAhead,
    kDescribeNear,
    kCheckSurroundings,
    kCheckVehicle,
    kTrafficLight,
    kRepeat,
    kStopPlayback,
};

const char *VoiceCommandName(VoiceCommand command);

struct AsrResult {
    std::string text;
    VoiceCommand command = VoiceCommand::kUnknown;
    std::chrono::steady_clock::time_point speech_end_at{};
    std::chrono::steady_clock::time_point completed_at{};
    uint64_t segment_samples = 0U;
    double decode_ms = 0.0;
    double real_time_factor = 0.0;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_AUDIO_ASR_RESULT_H
