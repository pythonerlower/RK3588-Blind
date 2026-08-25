#include "runtime/worker_scheduler.h"

#include <limits>

namespace rk3588_blind {

const char *QueuePolicyName(QueuePolicy policy)
{
    switch (policy) {
    case QueuePolicy::kFifo: return "fifo";
    case QueuePolicy::kLatest: return "latest";
    }
    return "unknown";
}

bool ParseQueuePolicy(const std::string &value, QueuePolicy *policy)
{
    if (policy == nullptr) return false;
    if (value == "fifo") {
        *policy = QueuePolicy::kFifo;
        return true;
    }
    if (value == "latest") {
        *policy = QueuePolicy::kLatest;
        return true;
    }
    return false;
}

size_t SelectLeastLoadedWorker(const uint64_t *pending_tasks,
                               size_t worker_count, size_t tie_start)
{
    if (pending_tasks == nullptr || worker_count == 0U) return worker_count;

    const size_t start = tie_start % worker_count;
    size_t selected = start;
    uint64_t minimum = std::numeric_limits<uint64_t>::max();
    for (size_t offset = 0U; offset < worker_count; ++offset) {
        const size_t index = (start + offset) % worker_count;
        if (pending_tasks[index] < minimum) {
            minimum = pending_tasks[index];
            selected = index;
        }
    }
    return selected;
}

}  // namespace rk3588_blind
