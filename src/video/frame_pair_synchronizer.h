#ifndef RK3588_BLIND_VIDEO_FRAME_PAIR_SYNCHRONIZER_H
#define RK3588_BLIND_VIDEO_FRAME_PAIR_SYNCHRONIZER_H

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "video/camera_types.h"

namespace rk3588_blind {

enum class PairState : uint8_t {
    kWait = 0U,
    kMatch,
    kDropFront,
    kDropNear,
};

const char *PairStateName(PairState state);

struct FramePair {
    FrameMetadata front;
    FrameMetadata near;
    uint64_t pair_pts_ns = 0U;
    uint64_t delta_ns = 0U;
};

struct FramePairStats {
    uint64_t pushed_front = 0U;
    uint64_t pushed_near = 0U;
    uint64_t matched = 0U;
    uint64_t drop_front = 0U;
    uint64_t drop_near = 0U;
    double match_rate = 0.0;
    double delta_p50_ms = 0.0;
    double delta_p95_ms = 0.0;
    double delta_p99_ms = 0.0;
    double max_delta_ms = 0.0;
    double last_delta_ms = 0.0;
    PairState last_state = PairState::kWait;
};

/*
 * 该类只消费轻量元数据，不持有图像，因而绝不会反压采集或推理主链路。
 * Push 可由两条采集线程并发调用；TryPopPair 与 GetStats 也可并发调用。
 */
class FramePairSynchronizer {
public:
    explicit FramePairSynchronizer(size_t queue_capacity = 4U,
                                   uint64_t pair_window_ns = 33000000ULL);
    FramePairSynchronizer(const FramePairSynchronizer &) = delete;
    FramePairSynchronizer &operator=(const FramePairSynchronizer &) = delete;

    bool Push(const FrameMetadata &frame, std::string *error);
    bool TryPopPair(FramePair *pair);
    FramePairStats GetStats() const;

private:
    static uint64_t AbsoluteDelta(uint64_t lhs, uint64_t rhs);
    static double PercentileMs(const std::vector<uint64_t> &values, double percentile);
    void DropFrontLocked();
    void DropNearLocked();

    const size_t queue_capacity_;
    const uint64_t pair_window_ns_;
    mutable std::mutex mutex_;
    std::deque<FrameMetadata> front_;
    std::deque<FrameMetadata> near_;
    std::vector<uint64_t> matched_deltas_ns_;
    FramePairStats stats_;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_VIDEO_FRAME_PAIR_SYNCHRONIZER_H
