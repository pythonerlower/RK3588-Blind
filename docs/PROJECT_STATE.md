# Project State

## Current Goal

Phase 9 已完成并收口：Phase 1–8 中实测有效的功能已组合成完整的多模态盲人道路安全系统。
Phase 6 板端 ALSA + VAD + ASR、Phase 7 SceneState + SafetyEventEngine + 优先级 TTS、Phase 8
MPP H.264 录像 + RTP/UDP PC 推流、Phase 5 balanced sysfs profile 全部在 15 s 最终集成测试中
共存；ELF2 板端 ctest 15/15 通过。Phase 9 的代码、配置与单元测试全部进入 `phase9` 分支，
证据保留在 `logs/phase9/phase9_development_log.md`、`logs/phase9/phase9_verification.md`、
`docs/PHASE9_NOTES.md`。

## Acceptance Criteria

- Phase 9 单元测试、宿主机纯逻辑测试与 ELF2 ctest 全部通过。
- 最终 15 s 集成运行：视觉 441 帧 0 失败、音频 241,152 样本 0 错误、
  Safety 在 FINAL 段至少触发一次 DANGER、媒体链路 441 段 H.264 编码 + PC RTP 接收。
- Phase 5 balanced sysfs profile 在运行结束时恢复 stock 且 `PROFILE_RESTORE_PASS=1`。
- 不阻塞摄像头和 AI 主链路；`CURRENT → FINAL` Vision E2E P95 回退不超过 15%。
- 新增运行时配置契约 (`--safety-roi`、`--key-classes`、`--mic-gain`、`--tts-volume`)
  有覆盖合法/非法边界的单元测试。

## Current Status

Phase 9 判定为 **FINAL_PASS**。ELF2 三轮：Vision/Inference/Frame Age P95 均稳定
在 ~60 ms；Media 30.017 fps / 1.984 Mbps；Safety/Audio 错误计数全部为 0；
half-duplex 抑制 233–353 帧；自激 ASR 0；PROFILE_RESTORE=0。

## Completed

- 新增独立 `yolov5_phase9`，组合 Phase 6/7/8/9 运行时库。
- 新增 `phase9_runtime_config` 与运行时配置契约解析单元测试。
- 新增 `pcm_channel_mapper`：mono→差分立体声，关闭 P19 同相抵消问题。
- `--mic-gain keep|max`、`--tts-volume 0..200` 与加固后的 `setup_mic_gain.sh`。
- `tools/summarize_phase9.py` 同时判定 CORE/PERF/MULTIMODAL/MEDIA/PROFILE_RESTORE/
  FINAL_PASS 并提供 `tests/test_summarize_phase9.py` 回归用例。

## Decisions

- Phase 9 不引入新模型与新依赖；只把 Phase 1–8 已验证功能按“同一进程 + 同一摄像头”组装。
- 默认 `--mic-gain keep`，避免现场误触发最大增益。
- `--tts-volume 150` 默认不制造 eSpeak 削波，但允许 A/B 拉满。
- Phase 9 单 commit 即视为整阶段集成，但 Phase 10 起恢复一次提交只对应一个逻辑变化。
- 媒体默认关闭、显式 `--record`/`--stream` 启用；旁路固定容量且允许丢弃。

## Known Limitations

- 当前输出裸 H.264/RTP；MP4、RTSP、检测框 OSD 未实现，均不是 Phase 9 第一完成门。
- 宿主机缺少 H.264 parser/decoder 插件，GUI 播放未验证；文件 ffprobe 与 RTP 协议已验证。
- eSpeak-ng 对外分发的 GPL 合规尚未进入最终发布审查。
- 无 AEC；half-duplex 已抑制自播，但播放期间不能同时接受用户命令。
- P19 差分立体声以“听见即视为闭环”为标准；客观响度指标未量化。

## Next Step

进入 Phase 10 最终工程整理：

- 输出 `config/default.yaml` 与 `scripts/start.sh` 统一启动入口。
- 输出 `docs/architecture.md`、`docs/benchmark.md`、`docs/open_source_adoption.md`。
- 更新 `README.md`，把项目最终形态对接到面试主线。
