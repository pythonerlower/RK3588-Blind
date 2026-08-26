#ifndef RK3588_BLIND_MEDIA_MEDIA_CONFIG_H_
#define RK3588_BLIND_MEDIA_MEDIA_CONFIG_H_

#include <cstdint>
#include <string>

namespace rk3588_blind {

constexpr int32_t kMediaWidth = 640;
constexpr int32_t kMediaHeight = 480;
constexpr int32_t kMediaFps = 30;
constexpr int32_t kMediaDefaultBitrate = 2000000;
constexpr int32_t kMediaDefaultGop = 30;
constexpr size_t kMediaDefaultQueueCapacity = 4U;

struct StreamEndpoint {
    std::string host;
    uint16_t port = 0U;
};

struct MediaConfig {
    int32_t width = kMediaWidth;
    int32_t height = kMediaHeight;
    int32_t fps = kMediaFps;
    int32_t bitrate = kMediaDefaultBitrate;
    int32_t gop = kMediaDefaultGop;
    size_t queue_capacity = kMediaDefaultQueueCapacity;
    std::string record_path;
    bool stream_enabled = false;
    StreamEndpoint stream;
};

// 仅接受明确的 IPv4:PORT，避免把未校验字符串拼入 GStreamer pipeline。
bool ParseStreamEndpoint(const std::string &text, StreamEndpoint *endpoint,
                         std::string *error);
bool ValidateMediaConfig(const MediaConfig &config, std::string *error);

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_MEDIA_MEDIA_CONFIG_H_
