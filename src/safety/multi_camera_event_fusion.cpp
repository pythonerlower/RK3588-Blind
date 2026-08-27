#include "safety/multi_camera_event_fusion.h"

#include <algorithm>
#include <cmath>

namespace rk3588_blind {
namespace {
constexpr auto kSceneFreshness = std::chrono::seconds(2);

bool IsFresh(const SceneSnapshot &snapshot, std::chrono::steady_clock::time_point now)
{
    return snapshot.generation > 0U && snapshot.timestamp !=
        std::chrono::steady_clock::time_point{} && snapshot.timestamp <= now &&
        now - snapshot.timestamp <= kSceneFreshness;
}
}  // namespace

MultiCameraEventFusion::MultiCameraEventFusion(MultiCameraFusionConfig config)
    : config_(config)
{
}

bool MultiCameraEventFusion::IsValid(const SafetyEvent &event)
{
    return !event.label.empty() && event.level != SafetyLevel::kNormal &&
           event.detected_at != std::chrono::steady_clock::time_point{} &&
           std::isfinite(event.confidence) && event.confidence >= 0.0F &&
           event.confidence <= 1.0F;
}

std::string MultiCameraEventFusion::DedupKey(const SafetyEvent &event)
{
    return std::string(event.fused ? "FUSED:" : CameraRoleName(event.source_camera)) +
           ":" + event.label + ":" + SafetyLevelName(event.level);
}

std::string MultiCameraEventFusion::FusedAnnouncement(SafetyLevel level)
{
    return level == SafetyLevel::kDanger
               ? "危险，前方和近处均有障碍，请立即停下"
               : "注意，前方和近处均有障碍";
}

bool MultiCameraEventFusion::Submit(const SafetyEvent &candidate,
                                    MultiCameraFusionResult *result,
                                    std::string *error)
{
    if (result == nullptr || config_.fusion_window.count() < 0 ||
        config_.fusion_window > std::chrono::seconds(1) ||
        config_.cooldown.count() < 0 || !IsValid(candidate)) {
        if (error != nullptr) *error = "invalid multi-camera fusion input or configuration";
        return false;
    }
    *result = MultiCameraFusionResult{};
    std::lock_guard<std::mutex> lock(mutex_);
    ++stats_.candidates;

    SafetyEvent output = candidate;
    const size_t role = CameraRoleIndex(candidate.source_camera);
    const size_t other = (role + 1U) % kCameraRoleCount;
    latest_by_role_[role] = candidate;
    has_latest_[role] = true;
    if (has_latest_[other]) {
        const SafetyEvent &peer = latest_by_role_[other];
        const auto delta = candidate.detected_at >= peer.detected_at
                               ? candidate.detected_at - peer.detected_at
                               : peer.detected_at - candidate.detected_at;
        if (delta <= config_.fusion_window) {
            output.fused = true;
            output.source_camera = CameraRole::kFront;
            output.label = "multi_camera_obstacle";
            output.level = std::max(candidate.level, peer.level);
            output.confidence = std::max(candidate.confidence, peer.confidence);
            output.detected_at = std::max(candidate.detected_at, peer.detected_at);
            output.announcement = FusedAnnouncement(output.level);
            ++stats_.fused;
            stats_.last_fusion_latency_ms =
                std::chrono::duration<double, std::milli>(delta).count();
        }
    }

    const std::string key = DedupKey(output);
    const auto previous = last_emitted_.find(key);
    if (previous != last_emitted_.end() &&
        output.detected_at >= previous->second &&
        output.detected_at - previous->second < config_.cooldown) {
        ++stats_.duplicate_suppressed;
        return true;
    }
    output.sequence = next_sequence_++;
    last_emitted_[key] = output.detected_at;
    ++stats_.emitted;
    result->emitted = true;
    result->event = std::move(output);
    return true;
}

std::string MultiCameraEventFusion::LatestSummary(const SceneSnapshot &front,
                                                  const SceneSnapshot &near) const
{
    const auto now = std::chrono::steady_clock::now();
    const bool front_fresh = IsFresh(front, now);
    const bool near_fresh = IsFresh(near, now);
    if (!front_fresh && !near_fresh) return "双摄道路状态尚未就绪";
    if ((front_fresh && front.safety_level == SafetyLevel::kDanger) ||
        (near_fresh && near.safety_level == SafetyLevel::kDanger)) {
        return "当前周围存在高风险障碍，请立即停下";
    }
    if ((front_fresh && front.safety_level == SafetyLevel::kCaution) ||
        (near_fresh && near.safety_level == SafetyLevel::kCaution)) {
        return "当前周围存在需要注意的障碍";
    }
    if (!near_fresh) return "前方状态正常，近场摄像头状态不可用";
    if (!front_fresh) return "近处未发现明显风险，前向摄像头状态不可用";
    return "当前前方和近处未发现明显风险";
}

MultiCameraFusionStats MultiCameraEventFusion::GetStats() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return stats_;
}

}  // namespace rk3588_blind
