#ifndef RK3588_BLIND_AUDIO_VAD_STATE_TRACKER_H
#define RK3588_BLIND_AUDIO_VAD_STATE_TRACKER_H

#include "audio/audio_types.h"

namespace rk3588_blind {

/* 将 sherpa 的 detected/segment-ready 信号转换为计划要求的四态可观测状态。 */
class VadStateTracker {
public:
    VadState Update(bool detected, bool segment_ready);
    void Reset();
    VadState State() const { return state_; }

private:
    VadState state_ = VadState::kSilence;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_AUDIO_VAD_STATE_TRACKER_H
