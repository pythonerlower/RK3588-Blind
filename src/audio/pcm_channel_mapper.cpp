#include "audio/pcm_channel_mapper.h"

#include <limits>

namespace rk3588_blind {

bool MonoToDifferentialStereo(const int16_t *input, size_t frames,
                              std::vector<int16_t> *output)
{
    if (output == nullptr || (input == nullptr && frames != 0U) ||
        frames > output->max_size() / 2U) {
        return false;
    }
    output->resize(frames * 2U);
    for (size_t index = 0U; index < frames; ++index) {
        const int16_t sample = input[index];
        // -INT16_MIN 无法由 int16_t 表示；钳制到 INT16_MAX，避免有符号溢出。
        const int16_t inverted = sample == std::numeric_limits<int16_t>::min()
                                     ? std::numeric_limits<int16_t>::max()
                                     : static_cast<int16_t>(-sample);
        (*output)[index * 2U] = sample;
        (*output)[index * 2U + 1U] = inverted;
    }
    return true;
}

}  // namespace rk3588_blind
