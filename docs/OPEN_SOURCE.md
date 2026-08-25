# Phase 1/2 开源采用说明

- `reference/threadcamera_end/src/postprocess.cpp` 保留 Rockchip Apache-2.0 文件头，
  Phase 1 不修改其模型解码逻辑。
- RGA 调用依据 `airockchip/librga` 官方 IM2D API 和
  `samples/resize_demo/src/rga_resize_rect_demo.cpp`（核对提交
  `2b32edcb97b601b25683e2941d888c8515da6d55`，Apache-2.0）。本地复用
  `importbuffer_virtualaddr → wrapbuffer_handle → dst_rect → improcess → release` 生命周期，
  适配点是 NV12 输入、RGB 输出、OpenCV Mat 与中文错误传播；仓库不复制 librga 源码，
  ELF2 链接系统 `librga.so`。
- Latest Frame 语义参考 `AlertGateway/src/common/BlockingQueue.hpp::push_latest`
  和 `NpuInferenceScheduler`（核对提交
  `39a08d478231ee4c52680382e534b4590727e783`，MIT）：容量 1、覆盖旧值、记录
  replaced、关闭时唤醒等待者。本地保留独立单槽模板，以适配现有三 RKNN worker，
  未引入其 MQTT/MPP/多通道调度代码。
- `Aerial_Detection_with_RK3588/src/preprocess.cc`（核对提交
  `96a4cee9cb4cb4465476c18e25db5836a83671ac`，Apache-2.0）用于交叉验证
  RGA buffer import/release 和 BGR→RGB resize；本项目保留 NV12/letterbox 扩展，
  不复制其 DMA Zero-Copy（属于 Phase 2）。
- 其他参考项目与优先级见 `reference/reference_project.md`。任何上游性能数字均未作为
  本项目成绩；所有结论必须重新在 ELF2 测量。

## Phase 2

- RKNN persistent input memory 以仓库内 Rockchip 官方
  `external/rknpu2/examples/rknn_api_demo/src/rknn_create_mem_with_rga_demo.cpp`
  为 API 基线，复用 `rknn_create_mem → rknn_set_io_mem → rknn_run` 契约；本项目增加
  多 context 独占、RAII 清理、Latest Frame worker 调度、错误计数和固定帧 parity。
- RGA 目标 fd 必须先 `importbuffer_fd` 并与源端统一为 handle，是 ELF2 上
  librga 1.10.0 / driver 1.3.3 的实测兼容适配；未复制 librga 或 rknpu2 源码。
- `reference/threadcamera_end/src/postprocess.cpp` 仍作为 YOLOv5 解码基线；Phase2 不修改
  anchor、量化参数或 bbox 逻辑，性能结论全部来自 ELF2 本地三轮 A/B。

## Phase 6

- `sherpa-onnx v1.12.23`（提交 `7e227a529be6c383134a358c5744d0eb1cb5ae1f`，
  Apache-2.0）作为 Silero VAD 与 SenseVoice C API runtime。仓库只编写适配层，不复制
  decoder/ONNX Runtime 源码；ARM64 动态库和模型部署在 ELF2 外部依赖目录。
- SenseVoice INT8 包与 `silero_vad.onnx` 来自 sherpa-onnx 官方 `asr-models` Release；
  模型包自带 LICENSE。交付模型时必须一并保留其许可证，不把模型二进制纳入本仓库。
- VoiceEdgeMonitor 提交 `c7db316756fd8786e9cd211e6e92814f2276ef08` 用于核对
  ALSA、有界队列和线程解耦架构。该仓库当前未提供明确 LICENSE，因此本项目没有复制
  其源码，仅独立实现相同工程原则。
- persistent TTS 动态链接 ELF2 系统 `libespeak-ng`（GPL-3.0-or-later）。若未来分发
  二进制或镜像，必须在发布前完成 GPL 合规审查并提供相应许可/源码义务；当前日志只证明
  本地开发板功能，不代表已完成对外发布合规。
