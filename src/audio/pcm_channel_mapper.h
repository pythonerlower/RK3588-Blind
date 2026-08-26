#ifndef RK3588_BLIND_AUDIO_PCM_CHANNEL_MAPPER_H
#define RK3588_BLIND_AUDIO_PCM_CHANNEL_MAPPER_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace rk3588_blind {

/*
 * ELF2 P19 跨接在 LSPKOUT/RSPKOUT 之间，扬声器电压为 L-R。
 * 将单声道映射为 L=S、R=-S，避免普通 L=R 复制导致差分抵消。
 * 该函数不持有共享状态；output 不能与 input 指向同一存储区。
 */
bool MonoToDifferentialStereo(const int16_t *input, size_t frames,
                              std::vector<int16_t> *output);

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_AUDIO_PCM_CHANNEL_MAPPER_H
