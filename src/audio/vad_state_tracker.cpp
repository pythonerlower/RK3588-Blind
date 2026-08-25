#include "audio/vad_state_tracker.h"

namespace rk3588_blind {

VadState VadStateTracker::Update(bool detected, bool segment_ready)
{
    if (segment_ready) {
        state_ = VadState::kSpeechEnd;
    } else if (detected) {
        state_ = (state_ == VadState::kSilence || state_ == VadState::kSpeechEnd)
                     ? VadState::kSpeechBegin
                     : VadState::kSpeaking;
    } else {
        state_ = VadState::kSilence;
    }
    return state_;
}

void VadStateTracker::Reset()
{
    state_ = VadState::kSilence;
}

const char *VadStateName(VadState state)
{
    switch (state) {
    case VadState::kSpeechBegin:
        return "SPEECH_BEGIN";
    case VadState::kSpeaking:
        return "SPEECHING";
    case VadState::kSpeechEnd:
        return "SPEECH_END";
    case VadState::kSilence:
    default:
        return "SILENCE";
    }
}

}  // namespace rk3588_blind
