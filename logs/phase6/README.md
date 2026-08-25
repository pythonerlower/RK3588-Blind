# Phase 6 日志索引

- `dependency_cli_validation.log`：动态库解析、`--help` 与缺模型 fail-fast 证据。
- `persistent_playback_smoke.log`：长期 ALSA handle 下连续 TTS 与视觉并发 smoke。
- `audio_vad_asr_loopback_smoke.log`：扬声器回采 MIC、Silero VAD、SenseVoice 与视觉并发。
- `fixed_command_loopback.log`、`fixed_commands_loopback.log`：现场声学回采探索；用于说明
  eSpeak→板载扬声器→MIC 的识别限制，不作为固定命令准确率结论。
- `fixed_commands_wav.log`：5 条 16 kHz 预置 WAV 的 VAD/ASR/命令归类证据，3/5 匹配。
- `espeak_config_diagnostic.log`：`zh` voice 返回 `EE_NOT_FOUND` 的根因诊断。
- `phase6_bench_run{1,2,3}_{raw,metrics,telemetry,summary}.*`：三轮重复功能/性能验收。
- `phase6_final_{raw,metrics,telemetry,summary}.*`：最终代码 fresh 验收。
- `vision_only_baseline_{raw,telemetry}.*`：同一二进制关闭音频后的视觉基线。
- `phase6_development_log.md`：架构决策、依赖部署与调试闭环。
- `phase6_verification.md`：验收标准、重复数据与未验证项。

原始日志包含逐帧 `METRIC`。结论优先查看 summary 和 verification，再按需追踪 raw。
