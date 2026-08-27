#include "video/frame_pair_synchronizer.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rk3588_blind {
namespace {
constexpr size_t kMaximumSyncQueueCapacity = 64U;
constexpr uint64_t kMaximumPairWindowNs = 1000000000ULL;
constexpr size_t kMaximumRetainedDeltas = 4096U;
}  // namespace

const char *PairStateName(PairState state)
{
    switch (state) {
    case PairState::kWait: return "WAIT";
    case PairState::kMatch: return "MATCH";
    case PairState::kDropFront: return "DROP_FRONT";
    case PairState::kDropNear: return "DROP_NEAR";
    }
    return "UNKNOWN";
}

FramePairSynchronizer::FramePairSynchronizer(size_t queue_capacity,
                                             uint64_t pair_window_ns)
    : queue_capacity_(queue_capacity), pair_window_ns_(pair_window_ns)
{
}

uint64_t FramePairSynchronizer::AbsoluteDelta(uint64_t lhs, uint64_t rhs)
{
    return lhs >= rhs ? lhs - rhs : rhs - lhs;
}

bool FramePairSynchronizer::Push(const FrameMetadata &frame, std::string *error)
{
    if (queue_capacity_ == 0U || queue_capacity_ > kMaximumSyncQueueCapacity ||
        pair_window_ns_ == 0U || pair_window_ns_ > kMaximumPairWindowNs) {
        if (error != nullptr) *error = "invalid frame synchronizer configuration";
        return false;
    }
    if (frame.host_pts_ns == 0U || frame.camera_id >= kCameraRoleCount ||
        CameraRoleIndex(frame.camera_role) != static_cast<size_t>(frame.camera_id)) {
        if (error != nullptr) *error = "invalid frame metadata";
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    std::deque<FrameMetadata> &queue = frame.camera_role == CameraRole::kFront
                                           ? front_ : near_;
    if (!queue.empty() && frame.host_pts_ns <= queue.back().host_pts_ns) {
        if (error != nullptr) *error = "frame timestamp is not strictly increasing";
        return false;
    }
    queue.push_back(frame);
    if (frame.camera_role == CameraRole::kFront) {
        ++stats_.pushed_front;
    } else {
        ++stats_.pushed_near;
    }
    if (queue.size() > queue_capacity_) {
        if (frame.camera_role == CameraRole::kFront) DropFrontLocked();
        else DropNearLocked();
    }
    return true;
}

void FramePairSynchronizer::DropFrontLocked()
{
    if (!front_.empty()) front_.pop_front();
    ++stats_.drop_front;
    stats_.last_state = PairState::kDropFront;
}

void FramePairSynchronizer::DropNearLocked()
{
    if (!near_.empty()) near_.pop_front();
    ++stats_.drop_near;
    stats_.last_state = PairState::kDropNear;
}

bool FramePairSynchronizer::TryPopPair(FramePair *pair)
{
    if (pair == nullptr) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    while (!front_.empty() && !near_.empty()) {
        const FrameMetadata &front = front_.front();
        const FrameMetadata &near = near_.front();
        // 使用有序减法而不是时间戳加窗口，避免 uint64_t 临界值溢出。
        if (front.host_pts_ns < near.host_pts_ns &&
            near.host_pts_ns - front.host_pts_ns > pair_window_ns_) {
            DropFrontLocked();
            continue;
        }
        if (near.host_pts_ns < front.host_pts_ns &&
            front.host_pts_ns - near.host_pts_ns > pair_window_ns_) {
            DropNearLocked();
            continue;
        }

        size_t best_near = 0U;
        uint64_t best_delta = AbsoluteDelta(front.host_pts_ns, near.host_pts_ns);
        for (size_t index = 1U; index < near_.size(); ++index) {
            const uint64_t delta = AbsoluteDelta(front.host_pts_ns,
                                                 near_[index].host_pts_ns);
            if (delta >= best_delta) break;
            best_delta = delta;
            best_near = index;
        }
        if (best_delta > pair_window_ns_) {
            stats_.last_state = PairState::kWait;
            return false;
        }
        for (size_t index = 0U; index < best_near; ++index) DropNearLocked();
        pair->front = front_.front();
        pair->near = near_.front();
        pair->delta_ns = best_delta;
        pair->pair_pts_ns = std::max(pair->front.host_pts_ns, pair->near.host_pts_ns);
        front_.pop_front();
        near_.pop_front();
        ++stats_.matched;
        stats_.last_state = PairState::kMatch;
        stats_.last_delta_ms = static_cast<double>(best_delta) / 1000000.0;
        if (matched_deltas_ns_.size() >= kMaximumRetainedDeltas) {
            matched_deltas_ns_.erase(matched_deltas_ns_.begin(),
                                     matched_deltas_ns_.begin() +
                                         static_cast<std::ptrdiff_t>(kMaximumRetainedDeltas / 2U));
        }
        matched_deltas_ns_.push_back(best_delta);
        return true;
    }
    stats_.last_state = PairState::kWait;
    return false;
}

double FramePairSynchronizer::PercentileMs(const std::vector<uint64_t> &values,
                                           double percentile)
{
    if (values.empty()) return 0.0;
    std::vector<uint64_t> sorted(values);
    std::sort(sorted.begin(), sorted.end());
    const double rank = percentile * static_cast<double>(sorted.size() - 1U);
    const size_t index = static_cast<size_t>(std::ceil(rank));
    return static_cast<double>(sorted[index]) / 1000000.0;
}

FramePairStats FramePairSynchronizer::GetStats() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    FramePairStats result = stats_;
    const uint64_t eligible = result.matched + result.drop_front + result.drop_near;
    result.match_rate = eligible == 0U
                            ? 0.0
                            : static_cast<double>(result.matched) /
                                  static_cast<double>(eligible);
    result.delta_p50_ms = PercentileMs(matched_deltas_ns_, 0.50);
    result.delta_p95_ms = PercentileMs(matched_deltas_ns_, 0.95);
    result.delta_p99_ms = PercentileMs(matched_deltas_ns_, 0.99);
    if (!matched_deltas_ns_.empty()) {
        result.max_delta_ms = static_cast<double>(
            *std::max_element(matched_deltas_ns_.begin(), matched_deltas_ns_.end())) /
            1000000.0;
    }
    return result;
}

}  // namespace rk3588_blind
