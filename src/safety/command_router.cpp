#include "safety/command_router.h"

#include <algorithm>

namespace rk3588_blind {
namespace {

bool IsVehicle(const std::string &label)
{
    return label == "bicycle" || label == "motorcycle" || label == "car" ||
           label == "bus" || label == "truck";
}

}  // namespace

SafetyCommandResponse RouteSafetyCommand(VoiceCommand command, const SceneState &scene_state)
{
    SafetyCommandResponse response;
    const SceneSnapshot snapshot = scene_state.Snapshot();
    switch (command) {
    case VoiceCommand::kDescribeAhead:
        response.handled = true;
        response.action = SafetyCommandAction::kSpeak;
        response.text = snapshot.latest_summary.empty() ? "道路状态尚未就绪"
                                                        : snapshot.latest_summary;
        break;
    case VoiceCommand::kDescribeNear:
    case VoiceCommand::kCheckSurroundings:
        // 单摄 Phase7 不伪造近场状态；Phase11 使用多摄重载处理。
        break;
    case VoiceCommand::kCheckVehicle: {
        response.handled = true;
        response.action = SafetyCommandAction::kSpeak;
        const bool has_vehicle = std::any_of(
            snapshot.detections.begin(), snapshot.detections.end(),
            [](const SafetyDetection &detection) { return IsVehicle(detection.label); });
        response.text = has_vehicle ? "前方检测到车辆" : "前方暂未检测到车辆";
        break;
    }
    case VoiceCommand::kTrafficLight:
        response.handled = true;
        response.action = SafetyCommandAction::kSpeak;
        if (snapshot.traffic_light == TrafficLightState::kRed) {
            response.text = "前方是红灯";
        } else if (snapshot.traffic_light == TrafficLightState::kGreen) {
            response.text = "前方是绿灯";
        } else {
            response.text = "暂未识别到明确的红绿灯状态";
        }
        break;
    case VoiceCommand::kRepeat:
        response.handled = true;
        response.action = SafetyCommandAction::kRepeatLast;
        break;
    case VoiceCommand::kStopPlayback:
        response.handled = true;
        response.action = SafetyCommandAction::kCancelNoncritical;
        break;
    case VoiceCommand::kUnknown:
    default:
        break;
    }
    return response;
}

SafetyCommandResponse RouteMultiCameraSafetyCommand(
    VoiceCommand command, const SceneState &front_scene, const SceneState &near_scene,
    const MultiCameraEventFusion &fusion)
{
    if (command != VoiceCommand::kDescribeNear &&
        command != VoiceCommand::kCheckSurroundings) {
        return RouteSafetyCommand(command, front_scene);
    }

    SafetyCommandResponse response;
    response.handled = true;
    response.action = SafetyCommandAction::kSpeak;
    const SceneSnapshot front = front_scene.Snapshot();
    const SceneSnapshot near = near_scene.Snapshot();
    if (command == VoiceCommand::kDescribeNear) {
        const auto now = std::chrono::steady_clock::now();
        constexpr auto kNearStateFreshness = std::chrono::seconds(2);
        const bool fresh = near.generation > 0U &&
                           near.timestamp != std::chrono::steady_clock::time_point{} &&
                           near.timestamp <= now && now - near.timestamp <= kNearStateFreshness;
        response.text = !fresh || near.latest_summary.empty()
                            ? "近场摄像头状态尚未就绪" : near.latest_summary;
    } else {
        response.text = fusion.LatestSummary(front, near);
    }
    return response;
}

}  // namespace rk3588_blind
