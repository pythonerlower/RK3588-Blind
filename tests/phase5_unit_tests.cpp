#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "runtime/cpu_affinity.h"

namespace {

int failures = 0;

void Expect(bool condition, const char *message)
{
    if (!condition) {
        std::cerr << "[FAIL] " << message << std::endl;
        ++failures;
    }
}

}  // namespace

int main()
{
    std::vector<int32_t> cpus;
    std::string error;
    Expect(rk3588_blind::ParseCpuList("none", &cpus, &error) && cpus.empty(),
           "none 应明确表示不设置 CPU 亲和性");
    Expect(rk3588_blind::ParseCpuList("4,5,6,7", &cpus, &error),
           "A76 CPU 列表应可解析");
    Expect(cpus == std::vector<int32_t>({4, 5, 6, 7}), "CPU 顺序必须保持");
    Expect(rk3588_blind::FormatCpuList(cpus) == "4,5,6,7", "CPU 列表格式化错误");
    Expect(!rk3588_blind::ParseCpuList("4,4", &cpus, &error), "必须拒绝重复 CPU");
    Expect(!rk3588_blind::ParseCpuList("4,,6", &cpus, &error), "必须拒绝空 CPU 项");
    Expect(!rk3588_blind::ParseCpuList("-1", &cpus, &error), "必须拒绝负 CPU ID");
    Expect(!rk3588_blind::ParseCpuList("4x", &cpus, &error), "必须拒绝非数字后缀");

    if (failures != 0) return EXIT_FAILURE;
    std::cout << "Phase5 CPU affinity tests passed" << std::endl;
    return EXIT_SUCCESS;
}
