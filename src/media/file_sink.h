#ifndef RK3588_BLIND_MEDIA_FILE_SINK_H_
#define RK3588_BLIND_MEDIA_FILE_SINK_H_

#include <fstream>
#include <string>

#include "media/encoded_packet.h"

namespace rk3588_blind {

class FileSink {
public:
    ~FileSink() { Close(nullptr); }

    bool Open(const std::string &path, std::string *error);
    bool Write(const EncodedPacket &packet, std::string *error);
    bool Close(std::string *error);
    bool IsOpen() const { return stream_.is_open(); }

private:
    std::ofstream stream_;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_MEDIA_FILE_SINK_H_
