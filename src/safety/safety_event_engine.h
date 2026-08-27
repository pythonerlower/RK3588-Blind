#ifndef RK3588_BLIND_SAFETY_SAFETY_EVENT_ENGINE_H
#define RK3588_BLIND_SAFETY_SAFETY_EVENT_ENGINE_H

#include <chrono>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "safety/scene_state.h"

namespace rk3588_blind {

struct SafetyEngineConfig {
    CameraRole camera_role = CameraRole::kFront;
    float roi_left = 0.25F;
    float roi_right = 0.75F;
    float roi_top = 0.45F;
    float caution_area_enter = 0.045F;
    float caution_area_exit = 0.030F;
    float danger_area_enter = 0.140F;
    float danger_area_exit = 0.100F;
    float caution_growth_ratio = 1.20F;
    float danger_growth_ratio = 1.55F;
    uint32_t enter_persistence_frames = 3U;
    uint32_t exit_persistence_frames = 4U;
    std::chrono::milliseconds cooldown{5000};
    // 关键类别属于产品策略，Phase9 允许由 CLI 配置；默认值保持 Phase7 行为兼容。
    std::vector<std::string> key_classes{
        "person", "bicycle", "motorcycle", "car", "bus", "truck"};
};

struct SafetyEngineStats {
    uint64_t frames = 0U;
    uint64_t invalid_detections = 0U;
    uint64_t event_candidates = 0U;
    uint64_t events_emitted = 0U;
    uint64_t events_suppressed = 0U;
    double last_evaluation_ms = 0.0;
};

struct SafetyEvaluation {
    SafetyLevel level = SafetyLevel::kNormal;
    bool event_emitted = false;
    SafetyEvent event;
};

class SafetyEventEngine {
public:
    SafetyEventEngine(SceneState *scene_state, SafetyEngineConfig config = {});
    SafetyEventEngine(const SafetyEventEngine &) = delete;
    SafetyEventEngine &operator=(const SafetyEventEngine &) = delete;

    bool Evaluate(const std::vector<SafetyDetection> &detections,
                  std::chrono::steady_clock::time_point timestamp,
                  SafetyEvaluation *evaluation,
                  std::string *error);
    SafetyEngineStats GetStats() const;

private:
    struct TrackState {
        SafetyLevel level = SafetyLevel::kNormal;
        SafetyLevel pending_level = SafetyLevel::kNormal;
        uint32_t pending_frames = 0U;
        float previous_area = 0.0F;
        std::chrono::steady_clock::time_point last_event_at{};
    };

    bool ValidateConfig(std::string *error) const;
    bool IsKeyClass(const std::string &label) const;
    static bool IsVehicleClass(const std::string &label);
    SafetyLevel CandidateLevel(float area, float growth, SafetyLevel current) const;
    SafetyLevel UpdateTrack(TrackState *state, SafetyLevel candidate, float area);
    static TrafficLightState DetectTrafficLight(const std::vector<SafetyDetection> &detections);
    std::string BuildAnnouncement(const std::string &label, SafetyLevel level) const;

    SceneState *scene_state_ = nullptr;
    SafetyEngineConfig config_;
    std::map<std::string, TrackState> tracks_;
    SafetyEngineStats stats_;
    uint64_t next_event_sequence_ = 1U;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_SAFETY_SAFETY_EVENT_ENGINE_H
