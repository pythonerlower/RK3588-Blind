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

}  // namespace rk3588_blind
