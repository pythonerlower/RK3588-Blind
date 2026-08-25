#include "runtime/worker_scheduler.h"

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
    using rk3588_blind::QueuePolicy;
    bool ok = true;

    QueuePolicy policy = QueuePolicy::kLatest;
    ok &= Expect(rk3588_blind::ParseQueuePolicy("fifo", &policy),
                 "应接受 fifo 队列策略");
    ok &= Expect(policy == QueuePolicy::kFifo, "fifo 应映射到 kFifo");
    ok &= Expect(rk3588_blind::ParseQueuePolicy("latest", &policy),
                 "应接受 latest 队列策略");
    ok &= Expect(policy == QueuePolicy::kLatest, "latest 应映射到 kLatest");
    ok &= Expect(!rk3588_blind::ParseQueuePolicy("round-robin", &policy),
                 "必须拒绝未定义的调度策略");
    ok &= Expect(!rk3588_blind::ParseQueuePolicy("fifo", nullptr),
                 "必须拒绝空输出指针");
    ok &= Expect(std::string(rk3588_blind::QueuePolicyName(QueuePolicy::kLatest)) ==
                     "latest",
                 "策略名称必须稳定供 CLI 和 benchmark 解析");

    ok &= Expect(rk3588_blind::SelectLeastLoadedWorker(nullptr, 0U, 0U) == 0U,
                 "空 worker 集合必须返回不可访问的 size 0 哨兵");
    const uint64_t uneven[] = {3U, 1U, 2U};
    ok &= Expect(rk3588_blind::SelectLeastLoadedWorker(uneven, 3U, 0U) == 1U,
                 "应选择 pending 最少的 worker");
    const uint64_t equal[] = {1U, 1U, 1U};
    ok &= Expect(rk3588_blind::SelectLeastLoadedWorker(equal, 3U, 2U) == 2U,
                 "同负载时应从 tie_start 轮换，避免长期偏向 worker0");
    const uint64_t rotated[] = {0U, 2U, 0U};
    ok &= Expect(rk3588_blind::SelectLeastLoadedWorker(rotated, 3U, 1U) == 2U,
                 "轮换扫描应选择遇到的第一个最小负载 worker");
    const uint64_t no_skipped_worker[] = {0U, 0U, 3U};
    ok &= Expect(rk3588_blind::SelectLeastLoadedWorker(
                     no_skipped_worker, 3U, 2U) == 0U,
                 "扫描基准不得随 selected 改变而跳过真正的最小负载 worker");

    return ok ? 0 : 1;
}
