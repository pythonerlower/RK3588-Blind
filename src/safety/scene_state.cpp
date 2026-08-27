#include "safety/scene_state.h"

#include <algorithm>
#include <map>
#include <sstream>
#include <utility>

namespace rk3588_blind {
namespace {

std::string ChineseLabel(const std::string &label)
{
    static const std::map<std::string, std::string> translations = {
        {"person", "人"},       {"bicycle", "自行车"}, {"motorcycle", "摩托车"},
        {"car", "汽车"},        {"bus", "公交车"},    {"truck", "卡车"},
        {"traffic light", "红绿灯"}, {"red light", "红灯"},
        {"green light", "绿灯"},
    };
    const auto iterator = translations.find(label);
    return iterator == translations.end() ? label : iterator->second;
}

}  // namespace

const char *SafetyLevelName(SafetyLevel level)
{
    switch (level) {
    case SafetyLevel::kCaution:
        return "CAUTION";
    case SafetyLevel::kDanger:
        return "DANGER";
    case SafetyLevel::kNormal:
    default:
        return "NORMAL";
    }
}

const char *TrafficLightStateName(TrafficLightState state)
{
    switch (state) {
    case TrafficLightState::kRed:
        return "RED";
    case TrafficLightState::kGreen:
        return "GREEN";
    case TrafficLightState::kUnknown:
    default:
        return "UNKNOWN";
    }
}

SceneState::SceneState(size_t event_history_capacity, CameraRole camera_role)
    : event_history_capacity_(event_history_capacity), camera_role_(camera_role)
{
    snapshot_.camera_role = camera_role_;
}

bool SceneState::Update(std::chrono::steady_clock::time_point timestamp,
                        std::vector<SafetyDetection> detections,
                        SafetyLevel level,
                        TrafficLightState traffic_light,
                        const SafetyEvent *event,
                        std::string *error)
{
    if (timestamp == std::chrono::steady_clock::time_point{} ||
        event_history_capacity_ == 0U) {
        if (error != nullptr) *error = "invalid SceneState timestamp or history capacity";
        return false;
    }
    const std::string summary = BuildSummary(detections);
    std::lock_guard<std::mutex> lock(mutex_);
    if (snapshot_.timestamp != std::chrono::steady_clock::time_point{} &&
        timestamp < snapshot_.timestamp) {
        if (error != nullptr) *error = "SceneState rejected out-of-order timestamp";
        return false;
    }
    ++snapshot_.generation;
    snapshot_.timestamp = timestamp;
    snapshot_.detections = std::move(detections);
    snapshot_.safety_level = level;
    snapshot_.traffic_light = traffic_light;
    snapshot_.latest_summary = summary;
    if (event != nullptr) {
        snapshot_.recent_events.push_back(*event);
        if (snapshot_.recent_events.size() > event_history_capacity_) {
            snapshot_.recent_events.erase(snapshot_.recent_events.begin());
        }
    }
    return true;
}

void SceneState::RecordAnnouncement(const std::string &text)
{
    if (text.empty()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    snapshot_.last_announcement = text;
}

SceneSnapshot SceneState::Snapshot() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return snapshot_;
}

std::string SceneState::BuildSummary(const std::vector<SafetyDetection> &detections) const
{
    std::map<std::string, uint32_t> counts;
    for (const SafetyDetection &detection : detections) {
        if (!detection.label.empty()) ++counts[detection.label];
    }
    const char *prefix = camera_role_ == CameraRole::kNear ? "近处" : "前方";
    if (counts.empty()) return std::string(prefix) + "暂未检测到目标";

    std::ostringstream stream;
    stream << prefix << "有";
    bool first = true;
    size_t emitted = 0U;
    constexpr size_t kMaximumSummaryClasses = 5U;
    for (const auto &entry : counts) {
        if (emitted >= kMaximumSummaryClasses) break;
        if (!first) stream << "，";
        stream << entry.second << "个" << ChineseLabel(entry.first);
        first = false;
        ++emitted;
    }
    return stream.str();
}

}  // namespace rk3588_blind
