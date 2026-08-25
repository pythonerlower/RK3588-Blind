#ifndef RK3588_BLIND_AUDIO_AUDIO_MESSAGE_H
#define RK3588_BLIND_AUDIO_AUDIO_MESSAGE_H

#include <chrono>
#include <cstdint>
#include <string>

namespace rk3588_blind {

struct AudioMessage {
    std::string text;
    int32_t priority = 0;
    std::chrono::steady_clock::time_point timestamp{};
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_AUDIO_AUDIO_MESSAGE_H
