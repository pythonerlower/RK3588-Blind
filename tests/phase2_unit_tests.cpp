#include "runtime/io_mode.h"

#include <iostream>
#include <string>

namespace {

bool Expect(bool condition, const char *message)
{
    if (!condition) std::cerr << "[FAIL] " << message << std::endl;
    return condition;
}

}  // namespace

int main()
{
    rk3588_blind::RknnIoMode mode = rk3588_blind::RknnIoMode::kZeroCopy;
    bool ok = true;
    ok &= Expect(rk3588_blind::ParseRknnIoMode("copy", &mode),
                 "应接受 copy 模式");
    ok &= Expect(mode == rk3588_blind::RknnIoMode::kCopy,
                 "copy 应映射到 kCopy");
    ok &= Expect(rk3588_blind::ParseRknnIoMode("zero-copy", &mode),
                 "应接受 zero-copy 模式");
    ok &= Expect(mode == rk3588_blind::RknnIoMode::kZeroCopy,
                 "zero-copy 应映射到 kZeroCopy");
    ok &= Expect(!rk3588_blind::ParseRknnIoMode("dma", &mode),
                 "必须拒绝未定义模式");
    ok &= Expect(!rk3588_blind::ParseRknnIoMode("copy", nullptr),
                 "必须拒绝空输出指针");
    ok &= Expect(std::string(rk3588_blind::RknnIoModeName(
                     rk3588_blind::RknnIoMode::kZeroCopy)) == "zero-copy",
                 "模式名称必须稳定供日志和 benchmark 解析");
    return ok ? 0 : 1;
}
