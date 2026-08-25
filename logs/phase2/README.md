# Phase2 日志索引

## 验收报告

- `phase2_verification.md`：最终环境、正确性、三轮性能与结论。
- `phase2_development_log.md`：设计、实现、调试和决策时间线。
- `phase2_bench_run{1,2,3}_summary.txt`：三轮独立 A/B 汇总。

## 原始性能证据

- `phase2_bench_run{1,2,3}_raw.log`：程序启动、逐帧 METRIC、SUMMARY 和 parity。
- `phase2_bench_run{1,2,3}_telemetry.csv`：CPU、频率、NPU、RSS、温度只读遥测。

## RGA / DMA 调试证据

- `phase2_zero_smoke.log`：最初 fd `COLOR_FILL` 全部失败。
- `phase2_skip_fill.log`：跳过 fill 但混用 handle/fd 仍失败。
- `phase2_both_handles.log`：两端统一 handle 后普通 RGA→RKNN DMA 路径成功。
- `phase2_fill_handles.log`：统一 handle 后 `COLOR_FILL` 仍无法选择 scheduler。
- `phase2_tile_smoke.log`：64×64→640×640 超比例 tile 实验失败。
- `phase2_parity_repeat.log`：最终禁止 CPU 中途读 DMA 后 tensor parity 连续 10 次通过。

原始失败日志用于证明根因定位过程，不代表最终代码状态。
