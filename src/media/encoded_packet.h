#ifndef RK3588_BLIND_MEDIA_ENCODED_PACKET_H_
#define RK3588_BLIND_MEDIA_ENCODED_PACKET_H_

#include <cstdint>
#include <vector>

namespace rk3588_blind {

struct EncodedPacket {
    std::vector<uint8_t> bytes;
    uint64_t frame_id = 0U;
    bool codec_header = false;
    bool key_frame = false;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_MEDIA_ENCODED_PACKET_H_
