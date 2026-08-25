# Project State

## Current Goal

Phase5 已完成并收口；balanced 只启用三轮 ELF2 A/B 证实有效的 A76 affinity 与
高延迟 CPUIdle 调整，所有系统状态均可恢复。

## Acceptance Criteria

- 读取实际 CPU topology、cpufreq、NPU/DMC devfreq、CPUIdle 与 iowait boost 节点。
- 修正基于 CPU 编号猜测的 worker affinity，默认不绑核且显式设置必须回读。
- 单变量比较 governor、affinity、DDR、CPUIdle 和 iowait，至少三轮验证候选。
- 提供 stock/balanced/benchmark profile，任何路径退出后恢复真实 stock。
- 最终默认仅保留可重复收益，记录 P50/P95、频率、温度和恢复证据。

## Current Status

Phase5 判定为 **PERF_PASS**。三轮候选和最终 stock/balanced/benchmark 均 PASS，
每轮 `stock_restore_exit=0`。

## Completed

- CPU0–3 识别为 A55，CPU4–7 识别为 A76；iowait boost 当前 BSP 不支持。
- A76 affinity + CPUIdle 组合三轮 E2E P95 改善 7.708%/7.660%/7.577%。
- 最终 balanced：Inference P95 26.254→22.403 ms，E2E P95 61.463→56.698 ms。
- 最终 balanced：Frame Age P95 28.204→23.379 ms，温升 1.846 ℃。
- CPU/NPU governor 与 DDR performance 无明确增益，未进入 balanced。
- 宿主机与 ELF2 均 7/7 测试通过；真实摄像头默认/显式 affinity smoke 通过。

## Decisions

- balanced 只调整 latency≥100 μs CPUIdle state，并通过 CLI 把 worker 绑定到动态探测的 A76。
- benchmark 可全 CPU/NPU/DMC 锁频，但不作为产品默认。
- stock 是本轮启动前实际节点快照，不假定其他 RK3588 BSP 的默认值。
- systemd 只提供模板，不在路径和安装策略未确认时写入系统目录或自动 enable。

## Known Limitations

- 7×24 小时温升、功耗和 thermal throttling 尚未验证。
- systemd unit 尚未安装/开机启用。
- balanced 的 affinity 由应用 CLI 实施，后续启动编排必须同时调用 profile 与传入 CPU 列表。

## Next Step

按当前计划进入 Phase6 的 Audio I/O、VAD 与 SenseVoice ASR；视觉 worker 使用 Phase5
balanced，A76 资源需与后续 ASR 做新的协同 A/B，不能直接假定无竞争。
