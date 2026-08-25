# Project State

## Current Goal

进入 Phase 2 前保留 Phase 1 的可恢复双后端和验收证据。

## Acceptance Criteria

- OpenCV 与 RGA 双后端可选；RGA 主路径直接处理 NV12。
- 640×480 输入保持宽高比，bbox 正确扣除 padding 后映射回原图。
- Latest Frame 队列水位不超过 1，无死锁或历史帧持续增长。
- benchmark 默认 headless，生成 summary、metrics、raw log 和 telemetry。
- ELF2 构建、摄像头/NPU 核心路径和 A/B benchmark 有新鲜验证证据。

## Current Status

Phase 1 已收口，判定为 **WARN / FUNCTION_PASS**。功能、错误路径、RGA 隔离测试、
真实摄像头/NPU 链路和三轮 A/B 均已验证；RGA CPU 占用稳定下降，但局部预处理与
Frame Age 有小幅退化，因此不声明 `PERF_PASS`。

## Completed

- Phase 0 基线保持在 `reference/`，未修改。
- letterbox 参数计算与 bbox 逆映射。
- OpenCV/RGA 双后端与 Latest/FIFO 双队列。
- 结构化逐帧指标和系统遥测工具。
- 宿主机及 ELF2 纯逻辑测试：1/1 通过。
- ELF2 首轮完整构建：成功（修复 librga 宏与严格告警冲突后）。
- 合成 NV12 RGA smoke 连续 8 次通过，OpenCV/RGA 像素差满足阈值。
- 真实 RGA+Latest 路径 81/81 帧完成，推理失败 0，队列水位 0。
- OpenCV/RGA 快照颜色正常，`knife` bbox 在相同区域的位置与尺寸接近。
- 三轮 A/B 全部退出 0；1 次 PASS、2 次 WARN，综合按 WARN 交付。
- 非法 preprocess/camera 参数退出码 1；`--help` 退出码 0。
- `DISPLAY=:0 --display` 运行 3 秒并正常退出，80/80 帧完成。

详细开发与调试历史统一记录在 `logs/phase1/phase1_development_log.md`。

## Decisions

- 不降低 `-Werror`；改用 librga 官方显式 `_t` API 避免零长度数组宏。
- 不对 RGA 失败静默回退 OpenCV；失败必须带状态和上下文退出。
- headless RGA 路径不生成 BGR 原图，防止 Debug/辅助链路污染 benchmark。
- Phase 1 不越界实现 persistent DMA；该优化留给 Phase 2 的 Zero-Copy 契约。

## Next Step

按计划进入 Phase 2：persistent DMA / RKNN Zero-Copy，并以 Phase 1 双后端和
`logs/phase1/phase1_verification.md` 作为回归基线。
