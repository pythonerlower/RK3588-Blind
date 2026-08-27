# Open Source Adoption — RK3588 Blind

> Phase 12 收口后的最终开源采用说明。所有上游项目仅复用其API契约、
> 工程原则或模型，本项目不复用任何第三方源码。

## 1. 总体原则

- 仓库不保存任何第三方源码副本；外部依赖统一通过 ELF2 系统包或预编译
  runtime 安装。
- 任何新增外部依赖必须登记：上游项目、commit / version、License、与本
  项目的对接层、ELF2 适配点。
- 性能数字不得直接引用上游；所有结论必须重新在 ELF2 上测量。
- 模型（YOLOv5、SenseVoice、Silero VAD）不进入仓库；部署在
  `/home/elf/rk3588_blind_deps/` 下。

## 2. 模块化采用表

| 本项目模块 | 上游项目 | Commit / Version | License | 复用方式 | 本项目适配 |
|-----------|---------|------------------|---------|----------|-----------|
| `src/video/rga_preprocess.{h,cpp}` | `airockchip/librga` `samples/resize_demo/src/rga_resize_rect_demo.cpp` | `2b32edcb97b601b25683e2941d888c8515da6d55` | Apache-2.0 | IM2D API 调用生命周期 | NV12 输入、RGB 输出、OpenCV Mat 包装、错误传播 |
| `src/video/rga_preprocess.{h,cpp}` | `Aerial_Detection_with_RK3588/src/preprocess.cc` | `96a4cee9cb4cb4465476c18e25db5836a83671ac` | Apache-2.0 | RGA buffer import/release、BGR→RGB resize | 保留 NV12/letterbox 扩展，不复制其 zero-copy |
| `src/video/latest_frame.h` | `AlertGateway/src/common/BlockingQueue.hpp::push_latest` + `NpuInferenceScheduler` | `39a08d478231ee4c52680382e534b4590727e783` | MIT | 容量 1、覆盖旧值、记录 replaced、关闭唤醒 | 适配三 RKNN worker，未引入其 MQTT/MPP/多通道调度 |
| `src/runtime/rknn_io_buffer.{h,cpp}` | `external/rknpu2/examples/rknn_api_demo/src/rknn_create_mem_with_rga_demo.cpp` | 官方 demo（tag 与 runtime 同步） | Apache-2.0 | RKNN persistent input memory API 契约 | 多 context 独占、RAII 清理、Latest Frame 调度、错误计数 |
| `reference/threadcamera_end/src/postprocess.cpp` | Rockchip 官方 threadcamera_end | 与 `librknn_api` 同 tag | Apache-2.0 | YOLOv5 decode + postprocess | 完全沿用文件头；本项目不修改 anchor/量化参数/bbox 逻辑 |
| `src/audio/{audio_capture,audio_playback,audio_service,vad_asr_worker}.cpp` | `k2-fsa/sherpa-onnx` | `v1.12.23`（`7e227a529be6c383134a358c5744d0eb1cb5ae1f`） | Apache-2.0 | Silero VAD + SenseVoice C API runtime | 适配层，不复制 decoder/ONNX Runtime 源码 |
| `src/audio/vad_asr_worker.cpp` | ONNX Runtime（sherpa-onnx 间接依赖） | 由 sherpa-onnx v1.12.23 固定 | MIT | CPU provider，线程参数透传 | 仅消费其 C API，不直接调用；ELF2 ARM64 动态库部署在 deps 目录 |
| `src/audio/audio_playback.cpp` | `espeak-ng` | ELF2 系统包 `libespeak-ng-dev` | GPL-3.0-or-later | 文字 → PCM | persistent handle 直连 ALSA，不通过 `system`/`aplay`；对外分发前必须完成 GPL 合规审查 |
| 音频架构原则 | `VoiceEdgeMonitor` | `c7db316756fd8786e9cd211e6e92814f2276ef08` | 未明确 License | ALSA + 有界队列 + 线程解耦 | 仅复用工程原则，未复制源码 |
| `src/media/{file_sink,media_service,mpp_encoder,stream_sink}.cpp` | Rockchip MPP | `1.3.9`（与 BSP 同步） | Apache-2.0 | H.264 硬编码 C API | 固定容量媒体队列、FileSink、UDP/RTP StreamSink |
| `src/media/stream_sink.cpp` | GStreamer `gstreamer-app-1.0` | ELF2 系统包 | LGPL-2.1-or-later | H.264 parse/RTP/UDP | 仅链接系统动态库；不引入 plugin 自定义源 |
| Phase 4 模型（ReLU） | YOLOv5s（Ultralytics）官方权重 | `yolov5s_relu.rknn` 由 RKNN Toolkit 转换 | GPL-3.0（YOLOv5 主项目） | 推理基线 | 不复制训练脚本；ELF2 直接跑 RKNN 转换后模型 |
| Phase 6 ASR 模型 | sherpa-onnx SenseVoice INT8 包 | `sherpa-onnx-sense-voice-zh-en-ja-ko-yue-int8-2024-07-17` | 模型自带 LICENSE（Apache-2.0） | ASR | 不把模型二进制纳入仓库；保留模型 LICENSE |
| Phase 6 VAD 模型 | Silero VAD | `silero_vad.onnx` | MIT | VAD | 同上 |
| `src/video/camera_types.*` / UVC adapter | GStreamer `v4l2src/jpegdec/videoconvert/appsink` | ELF2 1.20.1 | LGPL-2.1-or-later | 系统插件 API | Microdia by-id、MJPEG 1280×720、NV12 appsink、失败降级 |
| `FramePairSynchronizer` | ROS ApproximateTime / livekit window matching 思想 | 调研见 `reference/multi_camera_sync.md` | 思想参考，未复制源码 | 最近时间窗与 DROP/WAIT/MATCH 状态 | C++14 固定容量元数据实现、CLOCK_MONOTONIC、统计分位数 |
| 双路 Latest / channel role | AlertGateway multi-channel 设计 | `39a08d478231ee4c52680382e534b4590727e783` | MIT | channel_id 与独立状态思想 | Shared RKNN pool、FRONT/NEAR 事件融合；未复制 MQTT/管线源码 |

## 3. ELF2 适配要点

- **RGA**：必须先 `importbuffer_fd` 统一为 handle；ELF2 上 librga 1.10.0
  与 driver 1.3.3 的实测组合要求源/目标都走 handle，不能直接用虚拟地址。
- **RKNN persistent input**：多 context 各自独占输入 buffer；Latest Frame
  只暴露给“一个”空闲 worker，避免同一 frame 被两个 context 同时处理。
- **ALSA**：NAU8822 实际为 card 1；card 名→编号必须通过 ALSA control API
  解析，禁止 `atoi("rockchipnau8822")=0` 的猜测。
- **eSpeak amplitude**：默认 150 接近 0 dBFS；盲目调到 200 会增加削波，
  不能用于补偿硬件音量。
- **P19 差分负载**：ELF2 V1.2 原理图 P19 两端分别是 LSPKOUT/RSPKOUT，
  必须使用差分立体声（`L=S, R=-S`），不能用 `L=R` 复制 mono。
- **MPP**：1.3.9 header backing-buffer 的崩溃根因记录在
  `logs/phase8` 与 `doc/study.md`；后续升级 MPP 必须先复现最小用例。

## 4. License 与分发说明

- 本仓库源代码采用 `Apache-2.0`。
- `eSpeak-ng` 与 `YOLOv5` 主项目为 GPL-3.0；若随本仓库对外发布二进制或
  镜像，必须在发布前完成 GPL 合规审查、提供对应源码义务，并保留
  `eSpeak-ng`、`YOLOv5` 原始 License。
- `sherpa-onnx`、`librga`、`Rockchip MPP`、`ONNX Runtime` 为 Apache-2.0
  / MIT；通过 ELF2 系统包或 sherpa-onnx 预编译 runtime 间接依赖，按上游
  License 保留声明即可，不需要在本仓库中复制源码。
- 模型二进制（SenseVoice INT8、Silero VAD、YOLOv5s ReLU）部署在
  仓库外部 `/home/elf/rk3588_blind_deps/`，随仓库分发时必须连同各自
  LICENSE 一起打包；本仓库不直接打包模型二进制。

## 5. 引用规则

- 上游项目的 commit 必须可复现：固定 tag / commit hash + 仓库路径。
- 任何性能数字必须明确标注：测试硬件、kernel、BSP、RKNN runtime 版本、
  RGA 版本、sherpa-onnx 版本、模型版本。
- 在 `doc/study.md` 与本文件中保留所有“问题 → 调试过程 → 根因”摘要，
  避免在未来的 issue 排查中重复同样的猜测。

## 6. Phase12性能研究参考

- Rockchip RKNPU用户指南：多核适用于大计算量网络，小网络可能因CPU介入的核心切换退化。
- Rockchip `rknn_api.h` / `rknn_benchmark`：core mask契约与受控benchmark方法。
- `go-rknnlite` runtime pool：多context利用三核、内存成本和饱和后的收益递减。
- `rk3588-yolo-demo`：多线程推理池与结果乱序风险。

这些项目只提供机制和实验设计参考；Phase12全部性能数字均在ELF2重新测量，未采用上游数字。
