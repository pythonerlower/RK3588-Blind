# Project State

## Current Goal

Phase4 已完成并收口；ReLU 候选性能收益可重复，但固定样例检测差异明显，保留为实验候选。

## Acceptance Criteria

- 保存 baseline/ReLU 模型元数据和官方 RKNN operator profile。
- 自动导出 Top Hot Ops，并分析 ConvExSwish/ConvRelu/MacUsage/NPU Cycles。
- `./tools/bench.sh --phase 4 --duration 15` 使用同一批固定输入完成 A/B。
- 记录 inference P50/P95、processed FPS、NPU load 和 fixed-sample agreement。
- 候选模型不得在没有精度证据时自动替换生产 baseline。

## Current Status

Phase4 判定为 **PERF_PASS（实验候选）**。三轮和最终 benchmark 均 PASS，
自动决策均为 `KEEP_RELU_AS_EXPERIMENT`。

## Completed

- 新增固定视频 `phase4_model_probe`，profile 与正常计时 context 严格隔离。
- Runtime 1.5.1 profile 自动解析 93 个 baseline 和 86 个 ReLU 算子行。
- 三轮 ReLU P50 改善 31.57%~31.76%，processed FPS 约 54.3 vs 37.2。
- 固定 20 帧 Jaccard 0.508、exact ratio 0.300，明确禁止写成精度无损。
- baseline/ReLU 真实摄像头 RGA/Zero-Copy 链路均退出 0、worker 排空。
- 宿主机和 ELF2 均 5/5 测试通过；非法帧数和缺失视频错误路径通过。

## Decisions

- ReLU 性能收益只称 candidate-level comparison，不能全部归因于单一激活函数。
- 缺少完整标注验证集和原始训练/转换工程时，生产默认继续使用 SiLU baseline。
- profile 只用于诊断，不在生产 context 开启 `RKNN_FLAG_COLLECT_PERF_MASK`。
- 本 Phase 不修改 Cin/Cout、backbone、channel width 或 network topology。

## Known Limitations

- 固定样例只覆盖到 person；其他道路核心类别和完整 mAP 均未验证。
- Runtime 1.5.1 profile 未提供 MappingEfficiency 原始字段。
- 两个预编译模型的精确上游 commit 和原始 convert/build 控制台日志未找到。

## Next Step

按当前计划进入 Phase5 的 CPU/NPU/DDR/CPUIdle 单变量实验；生产模型保持 baseline，
ReLU 仅在后续获得标注集精度证据时重新评估。
