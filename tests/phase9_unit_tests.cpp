#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "runtime/phase9_config.h"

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
    float value = -1.0F;
    std::string error;
    Expect(rk3588_blind::ParseFloatInRange("0.25", 0.0F, 1.0F, &value, &error) &&
               std::fabs(value - 0.25F) < 0.0001F,
           "合法阈值必须解析");
    Expect(!rk3588_blind::ParseFloatInRange("nan", 0.0F, 1.0F, &value, &error),
           "NaN 不得绕过阈值边界检查");

    rk3588_blind::SafetyRoiConfig roi;
    Expect(rk3588_blind::ParseSafetyRoi("0.2,0.4,0.8", &roi, &error) &&
               roi.left == 0.2F && roi.top == 0.4F && roi.right == 0.8F,
           "合法道路 ROI 必须解析");
    Expect(!rk3588_blind::ParseSafetyRoi("0.8,0.4,0.2", &roi, &error),
           "左右反转的 ROI 必须拒绝");
    Expect(!rk3588_blind::ParseSafetyRoi("0.2,0.4,0.8,1", &roi, &error),
           "多余 ROI 字段必须拒绝");

    std::vector<std::string> classes;
    Expect(rk3588_blind::ParseKeyClasses("person,traffic light", &classes, &error) &&
               classes.size() == 2U && classes[1] == "traffic light",
           "合法关键类别列表必须保持顺序");
    Expect(!rk3588_blind::ParseKeyClasses("car,car", &classes, &error),
           "重复关键类别必须拒绝，避免配置歧义");
    Expect(!rk3588_blind::ParseKeyClasses("person,$bad", &classes, &error),
           "包含控制外字符的类别必须拒绝");

    rk3588_blind::MicGainMode gain_mode = rk3588_blind::MicGainMode::kMax;
    Expect(rk3588_blind::ParseMicGainMode("keep", &gain_mode, &error) &&
               gain_mode == rk3588_blind::MicGainMode::kKeep,
           "keep 麦克风增益模式必须解析");
    Expect(rk3588_blind::ParseMicGainMode("max", &gain_mode, &error) &&
               gain_mode == rk3588_blind::MicGainMode::kMax,
           "max 麦克风增益模式必须解析");
    Expect(!rk3588_blind::ParseMicGainMode("auto", &gain_mode, &error),
           "未知麦克风增益模式必须拒绝");

    if (failures != 0) return EXIT_FAILURE;
    std::cout << "Phase9 runtime configuration tests passed" << std::endl;
    return EXIT_SUCCESS;
}
