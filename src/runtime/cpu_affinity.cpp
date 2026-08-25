#include "runtime/cpu_affinity.h"

#include <cerrno>
#include <cstdlib>
#include <limits>
#include <set>
#include <sstream>

#include <sched.h>

namespace rk3588_blind {

bool ParseCpuList(const std::string &text, std::vector<int32_t> *cpu_ids,
                  std::string *error)
{
    if (cpu_ids == nullptr || error == nullptr) return false;
    cpu_ids->clear();
    error->clear();
    if (text == "none") return true;
    if (text.empty()) {
        *error = "CPU 列表为空；不绑核请使用 none";
        return false;
    }

    std::set<int32_t> unique_ids;
    size_t begin = 0U;
    while (begin <= text.size()) {
        const size_t comma = text.find(',', begin);
        const std::string token = text.substr(
            begin, comma == std::string::npos ? std::string::npos : comma - begin);
        if (token.empty()) {
            *error = "CPU 列表包含空项";
            cpu_ids->clear();
            return false;
        }
        errno = 0;
        char *end = nullptr;
        const long parsed = std::strtol(token.c_str(), &end, 10);
        if (errno != 0 || end == token.c_str() || *end != '\0' || parsed < 0 ||
            parsed >= CPU_SETSIZE || parsed > std::numeric_limits<int32_t>::max()) {
            *error = "CPU ID 非法: " + token;
            cpu_ids->clear();
            return false;
        }
        const int32_t cpu_id = static_cast<int32_t>(parsed);
        if (!unique_ids.insert(cpu_id).second) {
            *error = "CPU ID 重复: " + token;
            cpu_ids->clear();
            return false;
        }
        cpu_ids->push_back(cpu_id);
        if (comma == std::string::npos) break;
        begin = comma + 1U;
    }
    return true;
}

std::string FormatCpuList(const std::vector<int32_t> &cpu_ids)
{
    if (cpu_ids.empty()) return "none";
    std::ostringstream stream;
    for (size_t index = 0U; index < cpu_ids.size(); ++index) {
        if (index != 0U) stream << ',';
        stream << cpu_ids[index];
    }
    return stream.str();
}

}  // namespace rk3588_blind
