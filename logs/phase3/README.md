# Phase3 日志索引

## 验收与开发记录

- `phase3_verification.md`：ELF2 环境、三轮性能中位值、最终 fresh evidence 与判定。
- `phase3_development_log.md`：架构、实现、调试过程和默认 worker 决策。
- `phase3_bench_run{1,2,3}_summary.txt`：三轮独立 1/2/3 worker 汇总。
- `phase3_final_summary.txt`：当前最终代码状态下的验收汇总。

## 原始证据

- `phase3_bench_run{1,2,3}_{raw,metrics,telemetry}.*`：三轮逐帧指标与 NPU 三核负载。
- `phase3_final_{raw,metrics,telemetry}.*`：最终代码的逐帧和 debugfs 负载证据。
- `final_runtime_smoke.log`：不显式指定 worker 时默认 1 worker 的真实摄像头/NPU smoke。
- `fifo_availability_smoke.log`：3 worker FIFO availability-aware 入队与排空 smoke。
- `help_validation.log`：帮助路径，退出码 0。
- `invalid_workers.log`：非法 worker 数被硬件初始化前拒绝，退出码 1。

原始日志中的 OpenCV GStreamer `Cannot query video position` 是摄像头 live source 不支持
seek 的既有警告；各次核心路径均退出 0，不影响采集与推理。
