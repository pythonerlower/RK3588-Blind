# Project State

## Current Goal

Phase12 已在 Phase11 异构双摄最终系统上完成 FPS×NPU 核心数矩阵，确定最终配置为
3 worker、FRONT/NEAR 均 30 FPS。当前目标是完成代码收口、云端保存与提交。

## Acceptance Criteria

- Phase12 矩阵 15-case + 6 边界复测全部通过，无推理失败，worker 正确排空。
- 双路 AI 的 FRONT E2E P95 相对 SINGLE_FINAL 回退不超过 15%。
- 核心数决策同时依据吞吐、queue wait、Frame Age P95、NPU load 和 RSS。
- 两路独立采集，任何一路不反压另一条链路；USB 使用稳定 by-id。
- FRONT/NEAR 均有真实 NPU task，Latest Frame 有界且无长期 starvation。
- CLOCK_MONOTONIC、pair delta/match/drop 可观察，不宣称曝光同步。
- FRONT-only、NEAR-only、融合、cooldown 和三类语音问询有确定性验证。
- USB 缺失时退化为 Phase 10 FRONT 单摄，进程继续成功运行。

## Current Status

`PHASE12_PASS=1`。Phase12 完成 15 个矩阵 case 和 6 个边界复测，全部运行门通过。
宿主机与 ELF2 均为 17/17 CTest；最终配置共享 3 个独立 RKNN context 并绑定 Core0/1/2。
代码已完成收口，准备提交云端。

## Completed

- CameraConfig、FrameMetadata、CLOCK_MONOTONIC 时间戳和安全 by-id 校验。
- 双路独立 GStreamer capture；USB MJPEG→jpegdec→NV12。
- 两路各一格 Latest Frame、round-robin、共享 3-context RKNN pool。
- 固定容量 FramePairSynchronizer 与 P50/P95/P99/drop 指标。
- Per-Channel SceneState/SafetyEventEngine、150 ms Event Fusion 与 cooldown。
- "前面有什么 / 近处有什么 / 周围安全吗"路由；真实 TTS 播放 smoke 通过。
- 单摄、双采集、双 AI、USB 缺失四模式 benchmark 与中文日志收口。
- Phase12 矩阵脚本、自动汇总器、原始 NPU load/telemetry 和原因分析已收口。
- VNC 双画面已在 1024×600 桌面人工确认，并调整为 960×360 完整可见。
- 扬声器无声确认是 P19 连接器压力敏感型间歇接触故障，不修改播放代码。
- **Phase12 FPS×NPU核心矩阵完成，1/2/3核适用区间已确定。**
- **代码收口完成，空目录(debug/lib)和冗余PDF已清理。**

## Decisions

- 软同步仅是软件到达时间匹配；`driver_pts_ns=0` 时明确表示当前后端未提供可靠值。
- NEAR 未标定时不输出米数；当前模型不声明台阶、坑洞、路沿识别能力。
- 3 worker 是 Phase11 双摄配置；Phase10 单摄回退 benchmark 保持 1 worker。
- `pair_match_rate` 受异构采集率影响，不作为硬门；SafetyEvent 不等待 frame pair。
- NPU 核心数按负载选择：低负载 1 核、双路突发 2 核、双路 30+30 且关注 P95 时 3 核。
- 不重复提交同一帧制造 NPU 利用率；多 context 提升帧间并行，不缩短单帧推理。

## Known Limitations

- USB UVC 当前可接近 30 FPS；更换设备或 USB 拓扑后仍需重新确认协商帧率。
- 自动危险 TTS 在持续 DANGER 场景会使 half-duplex 长期抑制 ASR；人工语音演示当前使用
  `--no-detection-audio`，后续需要设计播报合并/限频策略。
- 真实道路双风险摆拍的可重复场景仍需进一步整理；事件融合已有确定性测试和现场日志。
- 自动热插拔重连未实现；当前支持启动/运行期失败后的 FRONT 降级。
- Phase10 已知的长稳、掉电文件尾部和 GPL 分发审查仍未完成。

## Next Step

1. 设计自动危险播报合并/限频，避免 half-duplex 使 ASR 饥饿。
2. 若产品要求热插拔，再增加有上限退避的 UVC 重连状态机。
3. 完成 30 分钟以上长稳、掉电媒体尾部和 GPL 分发审查。
