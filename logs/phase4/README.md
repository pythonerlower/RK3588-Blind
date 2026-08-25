# Phase4 日志索引

- `phase4_development_log.md`：设计、实现和调试闭环。
- `phase4_verification.md`：验收矩阵、三轮结果、算子解释和最终决策。
- `phase4_bench_run{1,2,3}_{raw,metrics,telemetry,summary}.*`：三轮独立 A/B。
- `phase4_final_*`：最后代码状态下的 fresh A/B、profile 和遥测。
- `baseline_runtime_smoke.log` / `relu_runtime_smoke.log`：真实
  OV13855→RGA→Zero-Copy→RKNN 实时链路回归。
- `invalid_frames.log` / `invalid_video.log`：非法外部输入错误路径。
- `telemetry_sudo_failure.log`：非交互 SSH sudo 凭据问题的失败证据摘录。
- 算子原始表与模型元数据位于 `models/build_logs/`。

所有性能数字仅适用于 ELF2 当前 BSP、RKNN API 1.5.1b22 / driver 0.9.6、
现有两个预编译 RKNN 模型和固定 `output.avi` 前 20 帧。
