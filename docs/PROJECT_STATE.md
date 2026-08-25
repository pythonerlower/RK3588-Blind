# Project State

## Current Goal

Phase3 已完成并收口；三核绑定真实有效，但单路 30 FPS 默认选择 1 worker。

## Acceptance Criteria

- worker0/1/2 必须分别固定绑定 NPU Core0/1/2，绑定失败不得降级 AUTO。
- 每帧可追踪实际 worker/core，退出时输出任务数、平均推理和 pending 水位。
- Latest 使用空闲 worker 竞争单槽；FIFO 使用最短 pending worker 优先。
- `./tools/bench.sh --phase 3 --duration 15` 可复现 1/2/3 worker 与真实 NPU 负载。
- 区分 single-context latency 与 aggregate throughput，并自动选择默认 worker 数。
- 无同帧 batch duplicate、推理/预处理失败、队列越界或未排空 worker。

## Current Status

Phase3 判定为 **PERF_PASS**。三轮和最终 1/2/3 worker benchmark 均为 PASS，
均选择 `best_worker_count=1`；默认实时配置已改为 1 worker。

## Completed

- 固定核绑定由软告警升级为强契约；W3 三核 debugfs 负载和 47/47/46 任务分布通过。
- `METRIC` 增加 worker/core；`WORKER_SUMMARY` 增加绑定、任务、pending 和平均推理。
- FIFO 改为 availability-aware，调度锁内完成最短负载选择与预占；Latest 保持共享单槽。
- 新增 Phase3 C++ 调度测试、Python 汇总器测试及 1/2/3 worker 自动 benchmark。
- 宿主机和 ELF2 均 4/4 测试通过；帮助、非法 worker、默认真实运行路径通过。
- 三轮中位聚合 FPS 约 27.978/28.048/28.045；1 worker inference/E2E P95 最低。

## Decisions

- 单路 30 FPS 摄像头下吞吐已由 1 worker 满足；2/3 context 仅增加竞争和尾延迟。
- 聚合吞吐距最优 2% 内优先更少 worker，避免把短时噪声当作扩 context 的收益。
- 本 Phase 不混入 `rknn_dup_context`、模型、CPU/NPU governor、DDR 或算子融合。
- root-only debugfs 缺失时必须 WARN/UNVERIFIED，不能以 API success 代替真实负载。

## Known Limitations

- 结论只适用于当前 OV13855、YOLOv5s、Runtime 1.5.1 / driver 0.9.6 和未锁频环境。
- 三核仍适用于离线高吞吐输入或后续实验；当前默认 1 不表示三核功能无效。
- `rknn_dup_context` 的共享权重/RSS 收益仍未验证。

## Next Step

按计划优先级进入 Phase6 的 CPU/NPU/DDR/CPUIdle 单变量实验；Phase4 算子 profile 与
Phase5 模型优化可继续保持解耦，不阻塞多模态主线。
