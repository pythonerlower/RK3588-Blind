#ifndef RK3588_BLIND_RUNTIME_PHASE9_CONFIG_H
#define RK3588_BLIND_RUNTIME_PHASE9_CONFIG_H

#include <string>
#include <vector>

namespace rk3588_blind {

enum class MicGainMode {
    kKeep = 0,
    kMax,
};

struct SafetyRoiConfig {
    float left = 0.25F;
    float top = 0.45F;
    float right = 0.75F;
};

/*
 * 以下解析函数只处理不可信 CLI 文本，不访问硬件且可重入。
 * 失败时不修改输出对象，error 可为空。
 */
bool ParseFloatInRange(const std::string &text, float minimum, float maximum,
                       float *value, std::string *error);
bool ParseSafetyRoi(const std::string &text, SafetyRoiConfig *roi, std::string *error);
bool ParseKeyClasses(const std::string &text, std::vector<std::string> *classes,
                     std::string *error);
bool ParseMicGainMode(const std::string &text, MicGainMode *mode, std::string *error);
const char *MicGainModeName(MicGainMode mode);

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_RUNTIME_PHASE9_CONFIG_H
