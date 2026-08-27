# Phase 11 日志索引

本目录保存异构双摄 Phase 11 的开发、故障调试与 ELF2 实机验收证据。

- `phase11_development_log.md`：设计决策、调试过程和根因记录。
- `single_final_raw.log`：FRONT 单摄 Phase 10 回退基线。
- `dual_capture_raw.log`：双路采集、仅 FRONT 进入 AI。
- `dual_ai_5fps_raw.log`：历史 2-worker/NEAR 5 FPS 中间实验。
- `npu_3core_balance_analysis.md`：最终三核均衡与重复性能结论。
- `fallback_missing_usb.log`：USB 路径不可用时的单摄降级验证。
- `phase11_verification.md`：最终验收矩阵与未验证项。

原始日志中的 `host_pts_ns` 是 `CLOCK_MONOTONIC` 软件时间，不代表 Sensor
曝光开始时间；`SYNC_PAIR` 仅用于帧到达时间窗诊断。
