#ifndef RK3588_BLIND_WORKER_SCHEDULER_H
#define RK3588_BLIND_WORKER_SCHEDULER_H

#include <cstddef>
#include <cstdint>
#include <string>

namespace rk3588_blind {

enum class QueuePolicy : uint8_t { kFifo = 0, kLatest = 1 };

const char *QueuePolicyName(QueuePolicy policy);
bool ParseQueuePolicy(const std::string &value, QueuePolicy *policy);

/*
 * 根据“正在执行 + 已排队”的任务数选择最空闲 worker。
 * tie_start 仅用于轮换同负载 worker，避免长期偏向低编号核心。
 * 返回 workers.size() 表示输入为空，调用方不得据此访问数组。
 */
size_t SelectLeastLoadedWorker(const uint64_t *pending_tasks,
                               size_t worker_count, size_t tie_start);

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_WORKER_SCHEDULER_H
