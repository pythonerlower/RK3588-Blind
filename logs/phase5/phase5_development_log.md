# Phase 5 开发与调试记录

## 设计决策

1. 删除历史 `CPU_SET(index % 4)` 猜测；默认不绑核，实验时通过
   `--worker-cpus` 显式传入 topology 探测结果，并用 `pthread_getaffinity_np` 回读。
2. `perf_profile.sh` 首次修改前原子保存实际 stock，而不是写死其他 RK3588 板卡路径或
   所谓出厂值。每个 case 先恢复同一快照，benchmark 退出时再次恢复并删除状态文件。
3. sysfs 节点缺失打印 WARN；写入后必须回读一致。可选优化失败不会启动伪 benchmark。
4. balanced 只保留三轮证实有效的 A76 worker affinity 和 latency≥100 μs 的 CPUIdle
   state 禁用；CPU/NPU governor、DDR 和 iowait boost 不进入默认配置。

## ELF2 topology 事实

- CPU0–3：capacity 422，Cortex-A55；policy0。
- CPU4–7：capacity 1024，Cortex-A76；policy4/policy6。
- NPU：`/sys/class/devfreq/fdab0000.npu`，最高 1 GHz。
- DMC：`/sys/class/devfreq/dmc`，最高 2.112 GHz。
- CPUIdle state1：`cpu-sleep`，exit latency 220 μs。
- iowait boost：当前 BSP 未暴露节点，记录 `unsupported_by_current_BSP`。

## 问题：stock 恢复被误判失败

### 现象

首轮单变量矩阵在创建快照后全部 profile 失败，恢复报告一个失败节点：
policy0 `scaling_min_freq` 请求 408000 后仍为 1800000。

### 调试过程

1. 停止后续性能结论，读取 raw 的第一个错误节点。
2. 将当前 cpufreq/devfreq/cpuidle 与快照逐项比较，确认实际状态完全一致。
3. 确认 policy0 的 stock 本来就是 performance 且 min=max=1800000；脚本无条件预降到
   `cpuinfo_min_freq`，BSP 拒绝无意义中间态，并非最终 stock 无法恢复。
4. 改为仅在“当前 min > 快照目标 max”时预降 min；加入 min=max 回归测试。
5. ELF2 重新执行 stock，所有节点写入和回读成功，状态文件清理。

### 根因

恢复算法把“为降低 max 所需的条件性前置动作”错误实现成了无条件动作，没有考虑
performance governor 对频率约束的 BSP 行为。修复后保留严格回读，但不再制造无效状态。

## 单变量结论

- A76 affinity：三轮 E2E P95 改善 5.469%、5.434%、5.427%，稳定保留。
- 禁用 220 μs state1：三轮 E2E P95 改善 2.969%、2.689%、2.797%，稳定保留。
- 二者组合：三轮 E2E P95 改善 7.708%、7.660%、7.577%，稳定保留。
- CPU/NPU governor：当前 stock 已处于高频，改善 0.4% 以内，不保留。
- DDR performance：E2E P95 改善 0.101%，不保留动态锁频。
- iowait boost：当前 BSP 不支持，不自行修改内核调度器。
