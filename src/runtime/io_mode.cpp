#include "runtime/io_mode.h"

namespace rk3588_blind {

const char *RknnIoModeName(RknnIoMode mode)
{
    switch (mode) {
    case RknnIoMode::kCopy:
        return "copy";
    case RknnIoMode::kZeroCopy:
        return "zero-copy";
    }
    return "unknown";
}

bool ParseRknnIoMode(const std::string &value, RknnIoMode *mode)
{
    if (mode == nullptr) return false;
    if (value == "copy") {
        *mode = RknnIoMode::kCopy;
        return true;
    }
    if (value == "zero-copy") {
        *mode = RknnIoMode::kZeroCopy;
        return true;
    }
    return false;
}

}  // namespace rk3588_blind
