#ifndef RK3588_BLIND_RUNTIME_CPU_AFFINITY_H
#define RK3588_BLIND_RUNTIME_CPU_AFFINITY_H

#include <cstdint>
#include <string>
#include <vector>

namespace rk3588_blind {

/*
 * 解析显式 CPU 列表。空列表表示不设置亲和性，由 Linux 调度器决定。
 * 参数：text 支持 "none" 或逗号分隔的 CPU ID；error 返回可诊断原因。
 * 返回：true 表示语法、范围和重复项检查均通过。本函数可重入。
 */
bool ParseCpuList(const std::string &text, std::vector<int32_t> *cpu_ids,
                  std::string *error);

std::string FormatCpuList(const std::vector<int32_t> &cpu_ids);

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_RUNTIME_CPU_AFFINITY_H
