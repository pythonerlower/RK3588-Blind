# Project State

## Current Goal

Phase8 已完成并收口：OV13855 NV12 经固定容量旁路进入 MPP H.264，支持本地裸流录像
和 RTP/UDP PC 推流，同时保持 Phase7 音频与 Phase5 视觉基线可恢复。

## Acceptance Criteria

- 录像/推流使用 MPP H.264，NV12 不经 CPU RGB 往返转换。
- 编码队列固定容量；媒体过载或接收端消失不能反压摄像头与 AI。
- 裸 H.264 可解析；PC 实际收到连续 RTP，并包含 SPS/PPS/IDR。
- 视觉、编码、文件和 stream 的帧数、丢弃、失败、水位、FPS/码率均可观察。
- 三组 benchmark 无推理/预处理/媒体失败，视觉 E2E 无明显回退。

## Current Status

Phase8 判定为 **FUNCTION_PASS / PERF_PASS（共存性能门）**。宿主机与 ELF2 均
13/13 测试通过；最终 `bench.sh --phase 8 --duration 15` 为 PASS。

## Completed

- 新增独立 `yolov5_phase8`、MPP encoder、固定容量媒体队列、FileSink 和 RTP StreamSink。
- 最终 RECORD/RECORD_STREAM 编码 440/441 帧，30.016 FPS，丢帧/错误为 0，队列水位 1。
- Vision E2E P95：61.515/61.175/61.204 ms；录像+推流本轮变化 -0.506%。
- PC 收到 3,360 个 RTP 包和 441 帧，序列缺口/畸形包为 0，SPS/PPS/IDR 齐全。
- PC 接收端提前关闭后，ELF2 继续处理 140 帧并正常退出，未阻塞 AI。
- MPP 1.3.9 header backing-buffer 崩溃根因和证据已写入 `logs/phase8`、`doc/study.md`。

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

- Phase8 独立依赖 Phase5 视觉基线；Phase7 音频+Phase8 媒体完整共存由 Phase9 验收。
- MPP C API 负责编码；GStreamer 只做 H.264 parse/RTP/UDP，第一版不自研 RTSP/MP4。
- 媒体默认关闭、显式 `--record`/`--stream` 启用；旁路固定容量且允许丢弃。

- Phase5/6 可执行保持可恢复；Phase7 使用独立 `yolov5_phase7` 目标。
- eSpeak 使用 `cmn` 库 voice，禁止每句 `system | aplay`；PulseAudio 管理 playback。
- 真实扬声器回采验证设备链路，预置 WAV 验证命令归类，不混用证据。
- 第一版使用两级优先级，不引入 tracker/AEC，不以实验物理距离驱动风险决策。
- ASR 使用 CPU provider；不在未完成资源 A/B 前强制猜测 ONNX 内部线程 affinity。

## Known Limitations

- 当前输出裸 H.264/RTP；MP4、RTSP、检测框 OSD 未实现，均不是 Phase8 第一完成门。
- 宿主机缺少 H.264 parser/decoder 插件，GUI 播放未验证；文件 ffprobe 与 RTP 协议已验证。
- 30 分钟媒体稳定性、掉电文件尾部和 Phase7 音频+Phase8 媒体全量共存尚未验证。

- 真人现场 5 条命令准确率尚未验证；当前可重复集合为 3/5。
- 无 AEC；half-duplex 已抑制自播，但播放期间不能同时接受用户命令。
- 真实道路目标进入 DANGER ROI 尚未实景验证；当前使用合成 bbox 验证状态机与抢占。
- ONNX Runtime 内部线程未强制绑 A76；与 Phase5 balanced 的资源竞争仍需单变量 A/B。
- 30 分钟以上稳定性、功耗和长期 thermal throttling 未验证。
- eSpeak-ng 对外分发的 GPL 合规尚未进入最终发布审查。

## Next Step

进入 Phase9：组合 Phase4/5/7/8 的已验证配置，重点验证 MPP、ASR/TTS 与视觉安全主链路
长期共存；Phase7 真实道路 DANGER ROI 仍可作为补充实景证据。
