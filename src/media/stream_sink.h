#ifndef RK3588_BLIND_MEDIA_STREAM_SINK_H_
#define RK3588_BLIND_MEDIA_STREAM_SINK_H_

#include <memory>
#include <string>

#include "media/encoded_packet.h"
#include "media/media_config.h"

namespace rk3588_blind {

class StreamSink {
public:
    StreamSink();
    ~StreamSink();

    StreamSink(const StreamSink &) = delete;
    StreamSink &operator=(const StreamSink &) = delete;

    bool Open(const MediaConfig &config, std::string *error);
    bool Write(const EncodedPacket &packet, std::string *error);
    bool Close(std::string *error);
    bool IsOpen() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_MEDIA_STREAM_SINK_H_
