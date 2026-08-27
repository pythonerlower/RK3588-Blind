#ifndef RK3588_BLIND_RUNTIME_CAMERA_SCHEDULER_H
#define RK3588_BLIND_RUNTIME_CAMERA_SCHEDULER_H

#include <array>
#include <cstddef>
#include <cstdint>

#include "video/camera_types.h"

namespace rk3588_blind {

struct CameraSchedulerStats {
    std::array<uint64_t, kCameraRoleCount> selected{{0U, 0U}};
    std::array<uint64_t, kCameraRoleCount> cadence_skipped{{0U, 0U}};
    std::array<uint64_t, kCameraRoleCount> starvation_count{{0U, 0U}};
};

/*
 * 只负责两路 ready-camera 的 round-robin 与 cadence 判断，不拥有图像或 worker。
 * 调用方必须在同一调度锁内调用 Select，避免多个提交线程破坏轮转顺序。
 */
class CameraAwareScheduler {
public:
    CameraAwareScheduler();

    size_t Select(const std::array<bool, kCameraRoleCount> &ready,
                  const std::array<uint64_t, kCameraRoleCount> &host_pts_ns,
                  const std::array<uint64_t, kCameraRoleCount> &minimum_interval_ns);
    CameraSchedulerStats GetStats() const;

private:
    size_t next_role_ = 0U;
    std::array<uint64_t, kCameraRoleCount> last_selected_pts_ns_{{0U, 0U}};
    std::array<uint64_t, kCameraRoleCount> consecutive_misses_{{0U, 0U}};
    CameraSchedulerStats stats_;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_RUNTIME_CAMERA_SCHEDULER_H
