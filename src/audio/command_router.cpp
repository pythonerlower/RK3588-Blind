#include "audio/command_router.h"

#include <array>

namespace rk3588_blind {
namespace {

bool ContainsAny(const std::string &text, const std::initializer_list<const char *> &patterns)
{
    for (const char *pattern : patterns) {
        if (pattern != nullptr && text.find(pattern) != std::string::npos) {
            return true;
        }
    }
    return false;
}

}  // namespace

VoiceCommand ClassifyVoiceCommand(const std::string &text)
{
    if (text.empty()) {
        return VoiceCommand::kUnknown;
    }
    // “停止”优先，避免“停止播报，重复一下”被错误归入重复命令。
    if (ContainsAny(text, {"停止播报", "停止播放", "别说了", "停下"})) {
        return VoiceCommand::kStopPlayback;
    }
    if (ContainsAny(text, {"重复一下", "再说一遍", "再播一遍"})) {
        return VoiceCommand::kRepeat;
    }
    if (ContainsAny(text, {"红绿灯是什么", "什么灯", "红灯还是绿灯", "交通灯"})) {
        return VoiceCommand::kTrafficLight;
    }
    if (ContainsAny(text, {"有没有车", "有车吗", "车辆"})) {
        return VoiceCommand::kCheckVehicle;
    }
    if (ContainsAny(text, {"脚下有什么", "近处有什么", "脚下前方有什么"})) {
        return VoiceCommand::kDescribeNear;
    }
    if (ContainsAny(text, {"周围安全吗", "周围安全不安全", "四周安全吗"})) {
        return VoiceCommand::kCheckSurroundings;
    }
    if (ContainsAny(text, {"前面有什么", "前方有什么", "前面是啥", "有什么"})) {
        return VoiceCommand::kDescribeAhead;
    }
    return VoiceCommand::kUnknown;
}

const char *VoiceCommandName(VoiceCommand command)
{
    switch (command) {
    case VoiceCommand::kDescribeAhead:
        return "describe_ahead";
    case VoiceCommand::kDescribeNear:
        return "describe_near";
    case VoiceCommand::kCheckSurroundings:
        return "check_surroundings";
    case VoiceCommand::kCheckVehicle:
        return "check_vehicle";
    case VoiceCommand::kTrafficLight:
        return "traffic_light";
    case VoiceCommand::kRepeat:
        return "repeat";
    case VoiceCommand::kStopPlayback:
        return "stop_playback";
    case VoiceCommand::kUnknown:
    default:
        return "unknown";
    }
}

}  // namespace rk3588_blind
