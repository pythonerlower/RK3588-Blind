# Phase 5 日志索引

- `topology_probe.log`：ELF2 CPU capacity、cpufreq、NPU/DMC devfreq、CPUIdle 与 iowait 节点。
- `no_affinity_smoke.log`：默认 `--worker-cpus none` 的真实摄像头运行证据。
- `a76_affinity_smoke.log`：显式 A76 绑核并回读确认的运行证据。
- `repeat_run{1,2,3}_{raw,metrics,telemetry,summary}.*`：改变顺序的三轮候选重复 A/B。
- `final_{raw,metrics,telemetry,summary}.*`：最终 stock/balanced/benchmark 验收。
- `final_stock_state.log`：最终恢复 stock 后的节点回读和状态文件清理证据。
- `interrupt_restore.log`：SIGTERM 中断时恢复 stock、清理状态文件的错误路径证据。
- `invalid_affinity.log`：重复 CPU ID 与离线 CPU ID 被显式拒绝的失败路径。
- `phase5_development_log.md`：实现决策、异常调试和保留/回退结论。
- `phase5_verification.md`：构建、测试、性能和未验证项。

原始日志可能包含大量逐帧 `METRIC`。性能结论以 summary 为入口，必要时再追踪 raw。
