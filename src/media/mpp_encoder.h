#ifndef RK3588_BLIND_MEDIA_MPP_ENCODER_H_
#define RK3588_BLIND_MEDIA_MPP_ENCODER_H_

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "media/encoded_packet.h"
#include "media/media_config.h"

namespace rk3588_blind {

struct Nv12Frame {
    std::vector<uint8_t> bytes;
    uint64_t frame_id = 0U;
};

class MppEncoder {
public:
    MppEncoder();
    ~MppEncoder();

    MppEncoder(const MppEncoder &) = delete;
    MppEncoder &operator=(const MppEncoder &) = delete;

    bool Initialize(const MediaConfig &config, EncodedPacket *codec_header,
                    std::string *error);
    bool Encode(const Nv12Frame &frame, EncodedPacket *packet, std::string *error);
    void Shutdown();

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_MEDIA_MPP_ENCODER_H_
