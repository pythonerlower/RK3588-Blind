#ifndef RK3588_BLIND_SAFETY_SAFETY_TYPES_H
#define RK3588_BLIND_SAFETY_SAFETY_TYPES_H

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

#include "video/camera_types.h"

namespace rk3588_blind {

enum class SafetyLevel : int32_t {
    kNormal = 0,
    kCaution = 1,
    kDanger = 2,
};

const char *SafetyLevelName(SafetyLevel level);

enum class TrafficLightState : int32_t {
    kUnknown = 0,
    kRed,
    kGreen,
};

const char *TrafficLightStateName(TrafficLightState state);

/*
 * 检测框使用 [0, 1] 归一化源图坐标，隔离 OpenCV/RKNN 类型并避免 SceneState
 * 依赖硬件后处理。调用方必须先完成 letterbox 逆映射。
 */
struct SafetyDetection {
    std::string label;
    float confidence = 0.0F;
    float left = 0.0F;
    float top = 0.0F;
    float right = 0.0F;
    float bottom = 0.0F;
};

struct SafetyEvent {
    uint64_t sequence = 0U;
    std::string label;
    SafetyLevel level = SafetyLevel::kNormal;
    std::string announcement;
    std::chrono::steady_clock::time_point detected_at{};
    CameraRole source_camera = CameraRole::kFront;
    bool fused = false;
    float confidence = 0.0F;
};

struct SceneSnapshot {
    CameraRole camera_role = CameraRole::kFront;
    uint64_t generation = 0U;
    std::chrono::steady_clock::time_point timestamp{};
    std::vector<SafetyDetection> detections;
    SafetyLevel safety_level = SafetyLevel::kNormal;
    TrafficLightState traffic_light = TrafficLightState::kUnknown;
    std::vector<SafetyEvent> recent_events;
    std::string latest_summary;
    std::string last_announcement;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_SAFETY_SAFETY_TYPES_H
