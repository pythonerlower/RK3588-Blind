# Project State

## Current Goal

Phase12已在Phase11异构双摄最终系统上完成FPS×NPU核心数矩阵，确定最终配置为
3 worker、FRONT/NEAR均30 FPS。**当前目标是完成代码收口、云端保存与提交**。

## Acceptance Criteria

- Phase12矩阵15-case + 6边界复测全部通过，无推理失败，worker正确排空。
- 双路AI的FRONT E2E P95相对SINGLE_FINAL回退不超过15%。
- 核心数决策同时依据吞吐、queue wait、Frame Age P95、NPU load和RSS。
- 两路独立采集，任何一路不反压另一条链路；USB 使用稳定 by-id。
- FRONT/NEAR 均有真实 NPU task，Latest Frame 有界且无长期 starvation。
- CLOCK_MONOTONIC、pair delta/match/drop 可观察，不宣称曝光同步。
- FRONT-only、NEAR-only、融合、cooldown 和三类语音问询有确定性验证。
- USB 缺失时退化为 Phase 10 FRONT 单摄，进程继续成功运行。

## Current Status

`PHASE12_PASS=1`。Phase12完成15个矩阵case和6个边界复测，全部运行门通过。
宿主机与ELF2均为17/17 CTest；最终配置共享3个独立RKNN context并绑定Core0/1/2。
**代码已完成收口，准备提交云端。**

## Completed

- CameraConfig、FrameMetadata、CLOCK_MONOTONIC 时间戳和安全 by-id 校验。
- 双路独立 GStreamer capture；USB MJPEG→jpegdec→NV12。
- 两路各一格 Latest Frame、round-robin、共享 3-context RKNN pool。
- 固定容量 FramePairSynchronizer 与 P50/P95/P99/drop 指标。
- Per-Channel SceneState/SafetyEventEngine、150 ms Event Fusion 与 cooldown。
- "前面有什么 / 近处有什么 / 周围安全吗"路由；真实 TTS 播放 smoke 通过。
- 单摄、双采集、双 AI、USB 缺失四模式 benchmark 与中文日志收口。
- Phase12矩阵脚本、自动汇总器、原始NPU load/telemetry和原因分析已收口。
- VNC双画面已在1024×600桌面人工确认，并调整为960×360完整可见。
- 扬声器无声确认是P19连接器压力敏感型间歇接触故障，不修改播放代码。
- **Phase12 FPS×NPU核心矩阵完成，1/2/3核适用区间已确定。**
- **代码收口完成，空目录(debug/lib)和冗余PDF已清理。**

## Decisions

- 软同步仅是软件到达时间匹配；`driver_pts_ns=0` 时明确表示当前后端未提供可靠值。
- NEAR 未标定时不输出米数；当前模型不声明台阶、坑洞、路沿识别能力。
- 3 worker 是 Phase11 双摄配置；Phase10 单摄回退 benchmark 保持 1 worker。
- `pair_match_rate` 受异构采集率影响，不作为硬门；SafetyEvent 不等待 frame pair。
- NPU核心数按负载选择：低负载1核、双路突发2核、双路30+30且关注P95时3核。
- 不重复提交同一帧制造NPU利用率；多context提升帧间并行，不缩短单帧推理。

## Known Limitations

- USB UVC 当前可接近 30 FPS；更换设备或 USB 拓扑后仍需重新确认协商帧率。
- 自动危险TTS在持续DANGER场景会使half-duplex长期抑制ASR；人工语音演示当前使用
  `--no-detection-audio`，后续需要设计播报合并/限频策略。
- 真实道路双风险摆拍的可重复场景仍需进一步整理；事件融合已有确定性测试和现场日志。
- 自动热插拔重连未实现；当前支持启动/运行期失败后的 FRONT 降级。
- Phase10 已知的长稳、掉电文件尾部和 GPL 分发审查仍未完成。

## Next Step

1. 设计自动危险播报合并/限频，避免half-duplex使ASR饥饿。
2. 若产品要求热插拔，再增加有上限退避的UVC重连状态机。
3. 完成30分钟以上长稳、掉电媒体尾部和GPL分发审查。
