# Project State

## Current Goal

Phase6 已完成并收口：ELF2 上形成 ALSA MIC、Silero VAD、SenseVoice、固定命令结构与
persistent eSpeak/ALSA playback，同时保持 Phase5 视觉链路非阻塞。

## Acceptance Criteria

- MIC 使用稳定 ALSA CARD 名和 16 kHz/mono/S16_LE，非全静音且可重复打开/关闭。
- PCM 队列有界，ASR 慢时不反压 capture；丢弃、XRUN、水位和错误均可观察。
- 复用 sherpa-onnx Silero VAD 与 SenseVoice，不自研 VAD/decoder，不占 NPU。
- `AudioMessage` 包含 text/priority/timestamp；TTS 长期持有 playback handle。
- 5 条固定命令至少大部分可归类，视觉并发无明显卡顿。

## Current Status

Phase6 判定为 **FUNCTION_PASS**。宿主机与 ELF2 均 9/9 测试通过；三轮重复和最终
`bench.sh --phase 6 --duration 15` 均 PASS。

## Completed

- 稳定 MIC：`plughw:CARD=rockchipnau8822,DEV=0`；共享 playback：`pulse`。
- sherpa-onnx v1.12.23 + Silero VAD + SenseVoice INT8 CPU 路径已在 ELF2 验证。
- 四轮均采集 241,152 个非静音样本，overrun/PCM drop/playback underrun 全为 0。
- 预置 WAV 固定命令 3/5；ASR RTF P95 0.091；首音频 0.703～1.151 ms。
- 视觉 E2E P95 60.729～60.987 ms，相对同环境无音频基线回退约 0.24%～0.67%。
- 调试根因与证据已写入 `logs/phase6` 和 `doc/study.md`。

## Decisions

- Phase5 可执行保持可恢复；Phase6 使用独立 `yolov5_phase6` 目标。
- eSpeak 使用 `cmn` 库 voice，禁止每句 `system | aplay`；PulseAudio 管理 playback。
- 真实扬声器回采验证设备链路，预置 WAV 验证命令归类，不混用证据。
- ASR 使用 CPU provider；不在未完成资源 A/B 前强制猜测 ONNX 内部线程 affinity。

## Known Limitations

- 真人现场 5 条命令准确率尚未验证；当前可重复集合为 3/5。
- 无 AEC，自播语音可能被 ASR 回采；优先级、抢占与自激抑制属于 Phase7。
- ONNX Runtime 内部线程未强制绑 A76；与 Phase5 balanced 的资源竞争仍需单变量 A/B。
- 30 分钟以上稳定性、功耗和长期 thermal throttling 未验证。
- eSpeak-ng 对外分发的 GPL 合规尚未进入最终发布审查。

## Next Step

进入 Phase7：SceneState、SafetyEventEngine、ASR CommandRouter 与 Priority TTS。先解决
自播回采/停止播报，再接入“前面有什么、有没有车、红绿灯是什么、重复一下”的场景响应。
