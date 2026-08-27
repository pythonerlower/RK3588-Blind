#ifndef RK3588_BLIND_SAFETY_COMMAND_ROUTER_H
#define RK3588_BLIND_SAFETY_COMMAND_ROUTER_H

#include <cstdint>
#include <string>

#include "audio/asr_result.h"
#include "safety/scene_state.h"
#include "safety/multi_camera_event_fusion.h"

namespace rk3588_blind {

enum class SafetyCommandAction : int32_t {
    kNone = 0,
    kSpeak,
    kRepeatLast,
    kCancelNoncritical,
};

struct SafetyCommandResponse {
    bool handled = false;
    SafetyCommandAction action = SafetyCommandAction::kNone;
    std::string text;
};

SafetyCommandResponse RouteSafetyCommand(VoiceCommand command, const SceneState &scene_state);

SafetyCommandResponse RouteMultiCameraSafetyCommand(
    VoiceCommand command, const SceneState &front_scene, const SceneState &near_scene,
    const MultiCameraEventFusion &fusion);

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_SAFETY_COMMAND_ROUTER_H
