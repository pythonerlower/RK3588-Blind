#include "safety/safety_event_engine.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <utility>

namespace rk3588_blind {
namespace {

bool IsFiniteBox(const SafetyDetection &detection)
{
    return !detection.label.empty() && std::isfinite(detection.confidence) &&
           std::isfinite(detection.left) && std::isfinite(detection.top) &&
           std::isfinite(detection.right) && std::isfinite(detection.bottom) &&
           detection.confidence >= 0.0F && detection.confidence <= 1.0F &&
           detection.left >= 0.0F && detection.top >= 0.0F &&
           detection.right <= 1.0F && detection.bottom <= 1.0F &&
           detection.right > detection.left && detection.bottom > detection.top;
}

std::string ChineseRiskLabel(const std::string &label)
{
    if (label == "person") return "行人";
    if (label == "bicycle") return "自行车";
    if (label == "motorcycle") return "摩托车";
    if (label == "car") return "汽车";
    if (label == "bus") return "公交车";
    if (label == "truck") return "卡车";
    return "障碍物";
}

}  // namespace

SafetyEventEngine::SafetyEventEngine(SceneState *scene_state, SafetyEngineConfig config)
    : scene_state_(scene_state), config_(std::move(config)) {}

bool SafetyEventEngine::ValidateConfig(std::string *error) const
{
    const bool key_classes_valid = !config_.key_classes.empty() &&
        std::all_of(config_.key_classes.begin(), config_.key_classes.end(),
                    [](const std::string &label) { return !label.empty(); });
    const bool valid = scene_state_ != nullptr && config_.roi_left >= 0.0F &&
        config_.roi_left < config_.roi_right && config_.roi_right <= 1.0F &&
        config_.roi_top >= 0.0F && config_.roi_top <= 1.0F &&
        config_.caution_area_exit > 0.0F &&
        config_.caution_area_exit < config_.caution_area_enter &&
        config_.caution_area_enter < config_.danger_area_exit &&
        config_.danger_area_exit < config_.danger_area_enter &&
        config_.danger_area_enter <= 1.0F && config_.caution_growth_ratio > 1.0F &&
        config_.danger_growth_ratio > config_.caution_growth_ratio &&
        config_.enter_persistence_frames > 0U && config_.exit_persistence_frames > 0U &&
        config_.cooldown.count() >= 0 && key_classes_valid;
    if (!valid && error != nullptr) *error = "invalid SafetyEngine configuration";
    return valid;
}

bool SafetyEventEngine::IsKeyClass(const std::string &label) const
{
    return std::find(config_.key_classes.begin(), config_.key_classes.end(), label) !=
           config_.key_classes.end();
}

bool SafetyEventEngine::IsVehicleClass(const std::string &label)
{
    return label == "bicycle" || label == "motorcycle" || label == "car" ||
           label == "bus" || label == "truck";
}

SafetyLevel SafetyEventEngine::CandidateLevel(float area, float growth,
                                               SafetyLevel current) const
{
    const float danger_threshold = current == SafetyLevel::kDanger
                                       ? config_.danger_area_exit
                                       : config_.danger_area_enter;
    const float caution_threshold = current != SafetyLevel::kNormal
                                        ? config_.caution_area_exit
                                        : config_.caution_area_enter;
    if (area >= danger_threshold ||
        (area >= config_.caution_area_exit && growth >= config_.danger_growth_ratio)) {
        return SafetyLevel::kDanger;
    }
    if (area >= caution_threshold || growth >= config_.caution_growth_ratio) {
        return SafetyLevel::kCaution;
    }
    return SafetyLevel::kNormal;
}

SafetyLevel SafetyEventEngine::UpdateTrack(TrackState *state, SafetyLevel candidate, float area)
{
    if (state == nullptr) return SafetyLevel::kNormal;
    if (candidate == state->level) {
        state->pending_level = candidate;
        state->pending_frames = 0U;
    } else {
        if (state->pending_level != candidate) {
            state->pending_level = candidate;
            state->pending_frames = 1U;
        } else if (state->pending_frames < std::numeric_limits<uint32_t>::max()) {
            ++state->pending_frames;
        }
        const uint32_t required = candidate > state->level
                                      ? config_.enter_persistence_frames
                                      : config_.exit_persistence_frames;
        if (state->pending_frames >= required) {
            state->level = candidate;
            state->pending_frames = 0U;
        }
    }
    state->previous_area = area;
    return state->level;
}

TrafficLightState SafetyEventEngine::DetectTrafficLight(
    const std::vector<SafetyDetection> &detections)
{
    for (const SafetyDetection &detection : detections) {
        if (detection.label == "red light") return TrafficLightState::kRed;
        if (detection.label == "green light") return TrafficLightState::kGreen;
    }
    return TrafficLightState::kUnknown;
}

std::string SafetyEventEngine::BuildAnnouncement(const std::string &label,
                                                 SafetyLevel level) const
{
    const std::string object = ChineseRiskLabel(label);
    const std::string direction = config_.camera_role == CameraRole::kNear
                                      ? "近处" : "前方";
    return level == SafetyLevel::kDanger ? "危险，" + direction + object + "距离很近"
                                         : "注意，" + direction + "有" + object;
}

bool SafetyEventEngine::Evaluate(const std::vector<SafetyDetection> &detections,
                                 std::chrono::steady_clock::time_point timestamp,
                                 SafetyEvaluation *evaluation,
                                 std::string *error)
{
    const auto started = std::chrono::steady_clock::now();
    if (evaluation == nullptr || timestamp == std::chrono::steady_clock::time_point{} ||
        !ValidateConfig(error)) {
        if (evaluation == nullptr && error != nullptr) *error = "SafetyEvaluation is null";
        return false;
    }
    *evaluation = SafetyEvaluation{};
    ++stats_.frames;

    std::vector<SafetyDetection> valid;
    std::map<std::string, float> maximum_area;
    valid.reserve(detections.size());
    for (const SafetyDetection &detection : detections) {
        if (!IsFiniteBox(detection)) {
            ++stats_.invalid_detections;
            continue;
        }
        valid.push_back(detection);
        if (!IsKeyClass(detection.label)) continue;
        const float center_x = (detection.left + detection.right) * 0.5F;
        const bool in_roi = center_x >= config_.roi_left && center_x <= config_.roi_right &&
                            detection.bottom >= config_.roi_top;
        if (!in_roi) continue;
        const float area = (detection.right - detection.left) *
                           (detection.bottom - detection.top);
        maximum_area[detection.label] = std::max(maximum_area[detection.label], area);
    }

    SafetyLevel scene_level = SafetyLevel::kNormal;
    std::string event_label;
    for (auto &entry : tracks_) {
        if (maximum_area.find(entry.first) == maximum_area.end()) {
            UpdateTrack(&entry.second, SafetyLevel::kNormal, 0.0F);
        }
        scene_level = std::max(scene_level, entry.second.level);
    }
    for (const auto &entry : maximum_area) {
        TrackState &track = tracks_[entry.first];
        const float growth = track.previous_area > 0.0F
                                 ? entry.second / track.previous_area
                                 : 1.0F;
        const SafetyLevel previous_level = track.level;
        const SafetyLevel level = UpdateTrack(
            &track, CandidateLevel(entry.second, growth, track.level), entry.second);
        scene_level = std::max(scene_level, level);
        if (level == SafetyLevel::kNormal) continue;
        ++stats_.event_candidates;
        const bool level_increased = level > previous_level;
        const bool cooldown_expired = track.last_event_at ==
                                          std::chrono::steady_clock::time_point{} ||
            timestamp - track.last_event_at >= config_.cooldown;
        if (level_increased || cooldown_expired) {
            if (!evaluation->event_emitted || level > evaluation->event.level) {
                event_label = entry.first;
                evaluation->event_emitted = true;
                evaluation->event.label = entry.first;
                evaluation->event.level = level;
            }
        } else {
            ++stats_.events_suppressed;
        }
    }

    if (evaluation->event_emitted) {
        TrackState &track = tracks_[event_label];
        track.last_event_at = timestamp;
        evaluation->event.sequence = next_event_sequence_++;
        evaluation->event.detected_at = timestamp;
        evaluation->event.announcement =
            BuildAnnouncement(evaluation->event.label, evaluation->event.level);
        ++stats_.events_emitted;
    }
    evaluation->level = scene_level;
    const SafetyEvent *event = evaluation->event_emitted ? &evaluation->event : nullptr;
    if (evaluation->event_emitted) {
        evaluation->event.source_camera = config_.camera_role;
    }
    const TrafficLightState light = config_.camera_role == CameraRole::kFront
                                        ? DetectTrafficLight(detections)
                                        : TrafficLightState::kUnknown;
    if (!scene_state_->Update(timestamp, std::move(valid), scene_level, light, event, error)) {
        return false;
    }
    stats_.last_evaluation_ms = std::chrono::duration<double, std::milli>(
                                    std::chrono::steady_clock::now() - started).count();
    return true;
}

SafetyEngineStats SafetyEventEngine::GetStats() const
{
    return stats_;
}

}  // namespace rk3588_blind
