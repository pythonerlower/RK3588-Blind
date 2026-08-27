#ifndef RK3588_BLIND_VIDEO_CAMERA_TYPES_H
#define RK3588_BLIND_VIDEO_CAMERA_TYPES_H

#include <atomic>
#include <cstdint>
#include <string>

namespace rk3588_blind {

enum class CameraRole : uint8_t {
    kFront = 0U,
    kNear = 1U,
};

enum class CameraBackend : uint8_t {
    kV4l2 = 0U,
    kGstreamer = 1U,
};

constexpr size_t kCameraRoleCount = 2U;

/* C++14 不支持可靠地用列表初始化 atomic 数组，具名成员避免复制构造陷阱。 */
struct CameraAtomicCounters {
    std::atomic<uint64_t> front{0U};
    std::atomic<uint64_t> near{0U};

    std::atomic<uint64_t> &operator[](size_t index)
    {
        return index == 1U ? near : front;
    }
    const std::atomic<uint64_t> &operator[](size_t index) const
    {
        return index == 1U ? near : front;
    }
};

const char *CameraRoleName(CameraRole role);
const char *CameraBackendName(CameraBackend backend);
bool ParseCameraRole(const std::string &text, CameraRole *role);
bool ParseCameraBackend(const std::string &text, CameraBackend *backend);
size_t CameraRoleIndex(CameraRole role);

struct CameraConfig {
    uint32_t camera_id = 0U;
    CameraRole role = CameraRole::kFront;
    std::string name = "ov13855";
    std::string device = "/dev/video11";
    CameraBackend backend = CameraBackend::kV4l2;
    int32_t width = 640;
    int32_t height = 480;
    int32_t fps = 30;
    std::string pixel_format = "NV12";
    bool enabled = true;
    int32_t infer_fps = 30;
};

/*
 * host_pts_ns 是 CLOCK_MONOTONIC 软件时间，仅用于跨采集链路的事件对齐。
 * driver_pts_ns 只保留诊断语义，绝不能当成两颗 Sensor 的共同曝光时刻。
 */
struct FrameMetadata {
    uint32_t camera_id = 0U;
    CameraRole camera_role = CameraRole::kFront;
    uint64_t frame_id = 0U;
    uint64_t host_pts_ns = 0U;
    uint64_t driver_pts_ns = 0U;
    uint64_t capture_done_ns = 0U;
    uint64_t inference_start_ns = 0U;
    uint64_t result_ns = 0U;
};

bool ValidateCameraConfig(const CameraConfig &config, std::string *error);
bool MonotonicNowNs(uint64_t *timestamp_ns, std::string *error);

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_VIDEO_CAMERA_TYPES_H
