#ifndef RK3588_BLIND_SAFETY_MULTI_CAMERA_EVENT_FUSION_H
#define RK3588_BLIND_SAFETY_MULTI_CAMERA_EVENT_FUSION_H

#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>

#include "safety/safety_types.h"

namespace rk3588_blind {

struct MultiCameraFusionConfig {
    std::chrono::milliseconds fusion_window{150};
    std::chrono::milliseconds cooldown{5000};
};

struct MultiCameraFusionStats {
    uint64_t candidates = 0U;
    uint64_t emitted = 0U;
    uint64_t fused = 0U;
    uint64_t duplicate_suppressed = 0U;
    double last_fusion_latency_ms = 0.0;
};

struct MultiCameraFusionResult {
    bool emitted = false;
    SafetyEvent event;
};

/* 任一路事件可立即输出；窗口内另一视角到达时生成升级后的融合事件。 */
class MultiCameraEventFusion {
public:
    explicit MultiCameraEventFusion(MultiCameraFusionConfig config = {});

    bool Submit(const SafetyEvent &candidate, MultiCameraFusionResult *result,
                std::string *error);
    std::string LatestSummary(const SceneSnapshot &front,
                              const SceneSnapshot &near) const;
    MultiCameraFusionStats GetStats() const;

private:
    static bool IsValid(const SafetyEvent &event);
    static std::string DedupKey(const SafetyEvent &event);
    static std::string FusedAnnouncement(SafetyLevel level);

    MultiCameraFusionConfig config_;
    mutable std::mutex mutex_;
    SafetyEvent latest_by_role_[kCameraRoleCount];
    bool has_latest_[kCameraRoleCount] = {false, false};
    std::map<std::string, std::chrono::steady_clock::time_point> last_emitted_;
    uint64_t next_sequence_ = 1U;
    MultiCameraFusionStats stats_;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_SAFETY_MULTI_CAMERA_EVENT_FUSION_H
