# Phase 1 开源采用说明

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
