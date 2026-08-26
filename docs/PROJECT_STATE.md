# Project State

## Current Goal

Phase7 已完成并收口：SceneState、SafetyEventEngine、ASR 问询、Priority TTS 与
half-duplex 仲裁形成业务闭环，同时保持 Phase6 音频和 Phase5 视觉基线可恢复。

## Acceptance Criteria

- 同一危险事件不能逐帧重复；DANGER 升级不受旧 CAUTION cooldown 阻塞。
- “前面有什么/有没有车/红绿灯/重复/停止”通过 SceneState 与 AudioService 路由。
- P0 DANGER 可抢占 P1，停止播报不得误停 DANGER。
- TTS 播放及 guard 内不把回采送入 ASR；错误、抑制、队列和延迟可观察。
- 视觉持续运行，无推理/预处理失败和明显 E2E 回退。

## Current Status

Phase7 判定为 **FUNCTION_PASS**。宿主机与 ELF2 均 11/11 测试通过；最终
`bench.sh --phase 7 --duration 15` 为 PASS。

## Completed

- SceneState 线程安全发布检测、风险、红绿灯、事件历史与最后播报。
- 风险状态机实现 ROI、相对面积/增长、persistence、hysteresis 和 cooldown。
- P0 DANGER 可抢占 P1；停止仅取消非关键语音；重复可重播最后消息。
- 播放期间及 250 ms guard 内丢弃 ASR 输入；最终抑制 127 帧、自激 0。
- DANGER 首音频 30.406 ms；Vision E2E P95 60.872 ms；SafetyEngine 0.028 ms。

- 稳定 MIC：`plughw:CARD=rockchipnau8822,DEV=0`；共享 playback：`pulse`。
- sherpa-onnx v1.12.23 + Silero VAD + SenseVoice INT8 CPU 路径已在 ELF2 验证。
- 四轮均采集 241,152 个非静音样本，overrun/PCM drop/playback underrun 全为 0。
- 预置 WAV 固定命令 3/5；ASR RTF P95 0.091；首音频 0.703～1.151 ms。
- 视觉 E2E P95 60.729～60.987 ms，相对同环境无音频基线回退约 0.24%～0.67%。
- 调试根因与证据已写入 `logs/phase6` 和 `doc/study.md`。

## Decisions

- Phase5/6 可执行保持可恢复；Phase7 使用独立 `yolov5_phase7` 目标。
- eSpeak 使用 `cmn` 库 voice，禁止每句 `system | aplay`；PulseAudio 管理 playback。
- 真实扬声器回采验证设备链路，预置 WAV 验证命令归类，不混用证据。
- 第一版使用两级优先级，不引入 tracker/AEC，不以实验物理距离驱动风险决策。
- ASR 使用 CPU provider；不在未完成资源 A/B 前强制猜测 ONNX 内部线程 affinity。

## Known Limitations

- 真人现场 5 条命令准确率尚未验证；当前可重复集合为 3/5。
- 无 AEC；half-duplex 已抑制自播，但播放期间不能同时接受用户命令。
- 真实道路目标进入 DANGER ROI 尚未实景验证；当前使用合成 bbox 验证状态机与抢占。
- ONNX Runtime 内部线程未强制绑 A76；与 Phase5 balanced 的资源竞争仍需单变量 A/B。
- 30 分钟以上稳定性、功耗和长期 thermal throttling 未验证。
- eSpeak-ng 对外分发的 GPL 合规尚未进入最终发布审查。

## Next Step

进入 Phase8：MPP H.264 编码、录像与 PC 推流；Phase7 后续可用真实道路录制场景补充
DANGER ROI 实景验证，暂不阻塞 Phase8。
