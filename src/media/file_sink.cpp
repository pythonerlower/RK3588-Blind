#include "media/file_sink.h"

#include <limits>

namespace rk3588_blind {

bool FileSink::Open(const std::string &path, std::string *error)
{
    if (path.empty() || stream_.is_open()) {
        if (error != nullptr) *error = "录像路径为空或 FileSink 已打开";
        return false;
    }
    stream_.open(path, std::ios::binary | std::ios::trunc);
    if (!stream_) {
        if (error != nullptr) *error = "无法创建 H.264 文件: " + path;
        return false;
    }
    return true;
}

bool FileSink::Write(const EncodedPacket &packet, std::string *error)
{
    if (!stream_.is_open() || packet.bytes.empty() ||
        packet.bytes.size() > static_cast<size_t>(std::numeric_limits<std::streamsize>::max())) {
        if (error != nullptr) *error = "FileSink 未打开或 packet 大小无效";
        return false;
    }
    stream_.write(reinterpret_cast<const char *>(packet.bytes.data()),
                  static_cast<std::streamsize>(packet.bytes.size()));
    if (!stream_) {
        if (error != nullptr) *error = "写入 H.264 文件失败";
        return false;
    }
    return true;
}

bool FileSink::Close(std::string *error)
{
    if (!stream_.is_open()) return true;
    stream_.flush();
    const bool flushed = stream_.good();
    stream_.close();
    if (!flushed || stream_.fail()) {
        if (error != nullptr) *error = "刷新或关闭 H.264 文件失败";
        return false;
    }
    return true;
}

}  // namespace rk3588_blind

