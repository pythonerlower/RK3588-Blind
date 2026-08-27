#ifndef RK3588_BLIND_SAFETY_SCENE_STATE_H
#define RK3588_BLIND_SAFETY_SCENE_STATE_H

#include <cstddef>
#include <mutex>
#include <string>
#include <vector>

#include "safety/safety_types.h"

namespace rk3588_blind {

/* 单一写入者为 SafetyEventEngine；ASR 线程可并发读取快照和记录最终播报。 */
class SceneState {
public:
    explicit SceneState(size_t event_history_capacity = 16U,
                        CameraRole camera_role = CameraRole::kFront);
    SceneState(const SceneState &) = delete;
    SceneState &operator=(const SceneState &) = delete;

    bool Update(std::chrono::steady_clock::time_point timestamp,
                std::vector<SafetyDetection> detections,
                SafetyLevel level,
                TrafficLightState traffic_light,
                const SafetyEvent *event,
                std::string *error);
    void RecordAnnouncement(const std::string &text);
    SceneSnapshot Snapshot() const;

private:
    std::string BuildSummary(const std::vector<SafetyDetection> &detections) const;

    const size_t event_history_capacity_;
    const CameraRole camera_role_;
    mutable std::mutex mutex_;
    SceneSnapshot snapshot_;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_SAFETY_SCENE_STATE_H
