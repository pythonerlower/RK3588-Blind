#include "runtime/phase9_config.h"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <set>
#include <sstream>

namespace rk3588_blind {
namespace {

constexpr size_t kMaximumKeyClasses = 32U;
constexpr size_t kMaximumClassNameBytes = 64U;

void SetError(std::string *error, const char *message)
{
    if (error != nullptr) *error = message;
}

bool IsSafeClassName(const std::string &name)
{
    if (name.empty() || name.size() > kMaximumClassNameBytes) return false;
    for (const char character : name) {
        if (!((character >= 'a' && character <= 'z') || character == ' ' ||
              character == '-' || character == '_')) {
            return false;
        }
    }
    return true;
}

}  // namespace

bool ParseFloatInRange(const std::string &text, float minimum, float maximum,
                       float *value, std::string *error)
{
    if (value == nullptr || text.empty() || !std::isfinite(minimum) ||
        !std::isfinite(maximum) || minimum > maximum) {
        SetError(error, "invalid float parser contract");
        return false;
    }
    errno = 0;
    char *end = nullptr;
    const float parsed = std::strtof(text.c_str(), &end);
    if (errno != 0 || end == text.c_str() || *end != '\0' || !std::isfinite(parsed) ||
        parsed < minimum || parsed > maximum) {
        SetError(error, "value is not a finite number in the allowed range");
        return false;
    }
    *value = parsed;
    return true;
}

bool ParseSafetyRoi(const std::string &text, SafetyRoiConfig *roi, std::string *error)
{
    if (roi == nullptr) {
        SetError(error, "Safety ROI output is null");
        return false;
    }
    std::istringstream stream(text);
    std::string fields[3];
    for (size_t index = 0U; index < 3U; ++index) {
        if (!std::getline(stream, fields[index], ',')) {
            SetError(error, "ROI must be LEFT,TOP,RIGHT");
            return false;
        }
    }
    std::string extra;
    if (std::getline(stream, extra, ',')) {
        SetError(error, "ROI contains too many fields");
        return false;
    }
    SafetyRoiConfig parsed;
    if (!ParseFloatInRange(fields[0], 0.0F, 1.0F, &parsed.left, error) ||
        !ParseFloatInRange(fields[1], 0.0F, 1.0F, &parsed.top, error) ||
        !ParseFloatInRange(fields[2], 0.0F, 1.0F, &parsed.right, error) ||
        parsed.left >= parsed.right) {
        SetError(error, "ROI requires 0 <= LEFT < RIGHT <= 1 and 0 <= TOP <= 1");
        return false;
    }
    *roi = parsed;
    return true;
}

bool ParseKeyClasses(const std::string &text, std::vector<std::string> *classes,
                     std::string *error)
{
    if (classes == nullptr || text.empty()) {
        SetError(error, "key class list/output is empty");
        return false;
    }
    std::vector<std::string> parsed;
    std::set<std::string> unique;
    std::istringstream stream(text);
    std::string label;
    while (std::getline(stream, label, ',')) {
        if (!IsSafeClassName(label)) {
            SetError(error, "key class contains an invalid or oversized label");
            return false;
        }
        if (!unique.insert(label).second) {
            SetError(error, "key class list contains duplicates");
            return false;
        }
        parsed.push_back(label);
        if (parsed.size() > kMaximumKeyClasses) {
            SetError(error, "too many key classes");
            return false;
        }
    }
    if (parsed.empty()) {
        SetError(error, "key class list is empty");
        return false;
    }
    *classes = std::move(parsed);
    return true;
}

bool ParseMicGainMode(const std::string &text, MicGainMode *mode, std::string *error)
{
    if (mode == nullptr) {
        SetError(error, "mic gain mode output is null");
        return false;
    }
    if (text == "keep") {
        *mode = MicGainMode::kKeep;
        return true;
    }
    if (text == "max") {
        *mode = MicGainMode::kMax;
        return true;
    }
    SetError(error, "mic gain mode must be keep or max");
    return false;
}

const char *MicGainModeName(MicGainMode mode)
{
    switch (mode) {
    case MicGainMode::kKeep: return "keep";
    case MicGainMode::kMax: return "max";
    default: return "unknown";
    }
}

}  // namespace rk3588_blind
