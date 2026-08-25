#ifndef RK3588_BLIND_RUNTIME_IO_MODE_H
#define RK3588_BLIND_RUNTIME_IO_MODE_H

#include <cstdint>
#include <string>

namespace rk3588_blind {

enum class RknnIoMode : uint8_t {
    kCopy = 0,
    kZeroCopy = 1,
};

const char *RknnIoModeName(RknnIoMode mode);
bool ParseRknnIoMode(const std::string &value, RknnIoMode *mode);

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_RUNTIME_IO_MODE_H
