#include "video/camera_types.h"

#include <cerrno>
#include <ctime>
#include <limits>

namespace rk3588_blind {
namespace {

void SetError(std::string *error, const char *message)
{
    if (error != nullptr) *error = message;
}

bool IsSafeDevicePath(const std::string &path)
{
    if (path.empty() || path.size() > 255U || path.compare(0U, 5U, "/dev/") != 0) {
        return false;
    }
    for (const char character : path) {
        const bool safe = (character >= 'a' && character <= 'z') ||
                          (character >= 'A' && character <= 'Z') ||
                          (character >= '0' && character <= '9') ||
                          character == '/' || character == '-' || character == '_' ||
                          character == '.';
        if (!safe) return false;
    }
    return path.find("..") == std::string::npos;
}

}  // namespace

const char *CameraRoleName(CameraRole role)
{
    switch (role) {
    case CameraRole::kFront: return "FRONT";
    case CameraRole::kNear: return "NEAR";
    }
    return "UNKNOWN";
}

const char *CameraBackendName(CameraBackend backend)
{
    switch (backend) {
    case CameraBackend::kV4l2: return "v4l2";
    case CameraBackend::kGstreamer: return "gstreamer";
    }
    return "unknown";
}

bool ParseCameraRole(const std::string &text, CameraRole *role)
{
    if (role == nullptr) return false;
    if (text == "front") {
        *role = CameraRole::kFront;
        return true;
    }
    if (text == "near") {
        *role = CameraRole::kNear;
        return true;
    }
    return false;
}

bool ParseCameraBackend(const std::string &text, CameraBackend *backend)
{
    if (backend == nullptr) return false;
    if (text == "v4l2") {
        *backend = CameraBackend::kV4l2;
        return true;
    }
    if (text == "gstreamer") {
        *backend = CameraBackend::kGstreamer;
        return true;
    }
    return false;
}

size_t CameraRoleIndex(CameraRole role)
{
    return role == CameraRole::kNear ? 1U : 0U;
}

bool ValidateCameraConfig(const CameraConfig &config, std::string *error)
{
    if (config.camera_id >= kCameraRoleCount) {
        SetError(error, "camera_id is outside the supported two-camera range");
        return false;
    }
    if (CameraRoleIndex(config.role) != static_cast<size_t>(config.camera_id)) {
        SetError(error, "camera_id and camera role are inconsistent");
        return false;
    }
    if (config.name.empty() || config.name.size() > 64U ||
        !IsSafeDevicePath(config.device)) {
        SetError(error, "camera name or device path is invalid");
        return false;
    }
    constexpr int32_t kMaximumDimension = 8192;
    constexpr int32_t kMaximumFps = 240;
    if (config.width <= 0 || config.width > kMaximumDimension ||
        config.height <= 0 || config.height > kMaximumDimension ||
        config.fps <= 0 || config.fps > kMaximumFps ||
        config.infer_fps <= 0 || config.infer_fps > config.fps) {
        SetError(error, "camera dimensions, capture FPS, or inference FPS are invalid");
        return false;
    }
    if (config.pixel_format != "NV12" && config.pixel_format != "MJPEG") {
        SetError(error, "camera pixel format must be NV12 or MJPEG");
        return false;
    }
    return true;
}

bool MonotonicNowNs(uint64_t *timestamp_ns, std::string *error)
{
    if (timestamp_ns == nullptr) {
        SetError(error, "timestamp output is null");
        return false;
    }
    struct timespec timestamp = {};
    if (clock_gettime(CLOCK_MONOTONIC, &timestamp) != 0) {
        SetError(error, "clock_gettime(CLOCK_MONOTONIC) failed");
        return false;
    }
    if (timestamp.tv_sec < 0 || timestamp.tv_nsec < 0 ||
        timestamp.tv_nsec >= 1000000000L ||
        static_cast<uint64_t>(timestamp.tv_sec) >
            (std::numeric_limits<uint64_t>::max() -
             static_cast<uint64_t>(timestamp.tv_nsec)) / 1000000000ULL) {
        SetError(error, "CLOCK_MONOTONIC value is outside uint64 nanosecond range");
        return false;
    }
    *timestamp_ns = static_cast<uint64_t>(timestamp.tv_sec) * 1000000000ULL +
                    static_cast<uint64_t>(timestamp.tv_nsec);
    return true;
}

}  // namespace rk3588_blind
