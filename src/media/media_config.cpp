#include "media/media_config.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cstdlib>
#include <limits>

namespace rk3588_blind {

namespace {

void SetError(std::string *error, const std::string &message)
{
    if (error != nullptr) *error = message;
}

}  // namespace

bool ParseStreamEndpoint(const std::string &text, StreamEndpoint *endpoint,
                         std::string *error)
{
    if (endpoint == nullptr) {
        SetError(error, "stream endpoint 输出参数为空");
        return false;
    }
    const size_t separator = text.rfind(':');
    if (separator == std::string::npos || separator == 0U || separator + 1U >= text.size()) {
        SetError(error, "stream 必须使用 IPv4:PORT 格式");
        return false;
    }
    const std::string host = text.substr(0U, separator);
    const std::string port_text = text.substr(separator + 1U);
    in_addr address = {};
    if (inet_pton(AF_INET, host.c_str(), &address) != 1) {
        SetError(error, "stream 地址不是合法 IPv4");
        return false;
    }
    errno = 0;
    char *end = nullptr;
    const unsigned long port = std::strtoul(port_text.c_str(), &end, 10);
    if (errno != 0 || end == port_text.c_str() || *end != '\0' || port == 0UL ||
        port > static_cast<unsigned long>(std::numeric_limits<uint16_t>::max())) {
        SetError(error, "stream 端口必须是 1..65535");
        return false;
    }
    endpoint->host = host;
    endpoint->port = static_cast<uint16_t>(port);
    return true;
}

bool ValidateMediaConfig(const MediaConfig &config, std::string *error)
{
    if (config.width <= 0 || config.height <= 0 || (config.width & 1) != 0 ||
        (config.height & 1) != 0) {
        SetError(error, "NV12 编码尺寸必须是正偶数");
        return false;
    }
    if (config.fps <= 0 || config.fps > 120) {
        SetError(error, "编码 FPS 必须是 1..120");
        return false;
    }
    if (config.bitrate < 64000 || config.bitrate > 100000000) {
        SetError(error, "编码码率必须是 64000..100000000 bps");
        return false;
    }
    if (config.gop <= 0 || config.gop > config.fps * 10) {
        SetError(error, "GOP 必须大于 0 且不超过 10 秒帧数");
        return false;
    }
    if (config.queue_capacity == 0U || config.queue_capacity > 32U) {
        SetError(error, "编码队列容量必须是 1..32");
        return false;
    }
    if (config.record_path.empty() && !config.stream_enabled) {
        SetError(error, "record 和 stream 不能同时关闭");
        return false;
    }
    if (config.stream_enabled && (config.stream.host.empty() || config.stream.port == 0U)) {
        SetError(error, "stream 已启用但 endpoint 无效");
        return false;
    }
    return true;
}

}  // namespace rk3588_blind
