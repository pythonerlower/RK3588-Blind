#include "runtime/camera_scheduler.h"

#include <limits>

namespace rk3588_blind {
namespace {
constexpr uint64_t kStarvationMissThreshold = 8U;
}

CameraAwareScheduler::CameraAwareScheduler() = default;

size_t CameraAwareScheduler::Select(
    const std::array<bool, kCameraRoleCount> &ready,
    const std::array<uint64_t, kCameraRoleCount> &host_pts_ns,
    const std::array<uint64_t, kCameraRoleCount> &minimum_interval_ns)
{
    for (size_t offset = 0U; offset < kCameraRoleCount; ++offset) {
        const size_t role = (next_role_ + offset) % kCameraRoleCount;
        if (!ready[role] || host_pts_ns[role] == 0U) continue;
        const uint64_t last = last_selected_pts_ns_[role];
        if (last != 0U && host_pts_ns[role] > last &&
            host_pts_ns[role] - last < minimum_interval_ns[role]) {
            ++stats_.cadence_skipped[role];
            continue;
        }
        if (last != 0U && host_pts_ns[role] <= last) {
            ++stats_.cadence_skipped[role];
            continue;
        }
        last_selected_pts_ns_[role] = host_pts_ns[role];
        ++stats_.selected[role];
        consecutive_misses_[role] = 0U;
        for (size_t other = 0U; other < kCameraRoleCount; ++other) {
            if (other == role || !ready[other]) continue;
            if (consecutive_misses_[other] < std::numeric_limits<uint64_t>::max()) {
                ++consecutive_misses_[other];
            }
            if (consecutive_misses_[other] == kStarvationMissThreshold) {
                ++stats_.starvation_count[other];
            }
        }
        next_role_ = (role + 1U) % kCameraRoleCount;
        return role;
    }
    return kCameraRoleCount;
}

CameraSchedulerStats CameraAwareScheduler::GetStats() const
{
    return stats_;
}

}  // namespace rk3588_blind
