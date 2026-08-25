# 关于RK3588的开源项目
# 可以大范围参考这个作者的项目（https://github.com/johnjiamzhong-project/）

> 本文用于当前 ELF2 / RK3588“多模态盲人道路安全检测系统”的开发参考。
>
> 执行优先级：
> - **P0：核心复现**。直接影响当前主线，优先移植并做 ELF2 实机 benchmark。
> - **P1：重点参考**。用于模型、音频、官方 API 或性能验证，主线完成后继续。
> - **P2：补充参考**。适合查实现细节或后续增强，不阻塞当前 MVP。
> - **P3：后续扩展**。秋招主线完成后再做。
>
> 注意：各仓库 README 中的 FPS、latency、RTF 等数字只代表其作者的硬件、BSP、驱动、模型和测试条件，不能直接作为 ELF2 的项目成绩。当前项目必须在 ELF2 上重新测量。

## 1.  https://github.com/Tang-JingWei

- **项目地址**：https://github.com/Tang-JingWei
- **项目介绍**：RK3588 / RKNN 相关开发者主页，可作为补充项目检索入口。当前来源文档仅记录了作者主页，并未指定必须复现其中某一个仓库。
- **需要复现/参考的亮点**：
  - 检索 RK3588、RKNN、RGA、视频推理、多线程等实现。
  - 用于与下列明确项目交叉验证实现思路。
  - 不建议在没有确认具体仓库功能前直接把作者主页当作项目成果来源。
- **执行优先级**：**P2**

## 2.  https://github.com/johnjiamzhong-project/EdgeSightAssistant

- **项目地址**：https://github.com/johnjiamzhong-project/EdgeSightAssistant
- **项目介绍**：面向 RK3588S 的边缘视觉与语音助手架构，设计目标包括摄像头、离线 ASR、视觉问答、TTS 和视频推流。其核心思想是“视频链路实时运行，AI/语音链路事件驱动”，并使用 Latest Frame 避免处理已经过期的视频帧。
- **需要复现/参考的亮点**：
  - `VideoCaptureThread / AudioCaptureThread / ASRWorker / TTSWorker / AudioPlaybackThread` 的模块化拆分。
  - 有界队列、`Latest Frame Buffer`、条件变量、RAII 等并发设计。
  - 用户询问时读取“当前最新画面”，而不是让 AI 排队处理旧帧。
  - 视频采集/推流不能被 ASR、TTS 或视觉问答阻塞。
  - 参考“语音触发 → 获取最新场景状态 → TTS 回答”的多模态交互方式。
  - **当前项目不需要优先复现 Qwen3-VL**；先用 YOLO SceneState 完成按问询播报。
- **执行优先级**：**P1（架构参考）；Qwen3-VL 为 P3**

## 3.  https://github.com/johnjiamzhong-project/AlertGateway

- **项目地址**：https://github.com/johnjiamzhong-project/AlertGateway
- **项目介绍**：基于 RK3588S 的 C++ 边缘视觉网关，包含 V4L2/流媒体输入、RKNN YOLOv8s、RGA、MPP、推流、消息上报和多路调度。项目已经形成比较完整的“采集—推理—编码”流水线，并有较详细的性能调优记录。
- **需要复现/参考的亮点**：
  - **Latest Frame / 可丢帧推理队列**：AI 推理慢时丢旧帧，始终优先处理新帧。
  - **采集、推理、编码解耦**：推理速度不决定视频源实际帧率。
  - **RGA + NPU DMA Zero-Copy**：YUYV/NV12 经 RGA 直接写入 NPU 输入缓冲。
  - 后处理顺序内存访问和 L1/L2 cache 命中优化。
  - ROI、目标追踪、事件上报结构可改造成当前项目的 `SafetyEventEngine`。
  - 精度方面参考“真实场景抽帧→标注→微调→INT8 校准”，不要把量化校准误认为精度训练。
  - 参考配置化、线程安全共享检测结果、异常恢复和运行日志。
- **执行优先级**：**P0**

## 4.  https://github.com/johnjiamzhong-project/VoiceEdgeMonitor

- **项目地址**：https://github.com/johnjiamzhong-project/VoiceEdgeMonitor
- **项目介绍**：RK3588 边缘语音监控原型，主链路为 `ALSA → PCM → 音频缓冲 → VAD → ASR → 识别结果`，依赖 sherpa-onnx / SenseVoice，强调离线、本地运行和线程解耦。
- **需要复现/参考的亮点**：
  - ELF2 P20 咪头对应的 ALSA 采集链路可直接按此架构适配。
  - 音频采集、VAD、ASR、网络/上层逻辑相互解耦，禁止 ASR 阻塞采集线程。
  - 使用有界音频队列，允许记录队列丢弃、设备状态、识别耗时。
  - VAD 判断开始说话 / 正在说话 / 结束说话，减少无意义 ASR 计算。
  - SenseVoice 离线中文 ASR，优先放在 A76 CPU，持续视觉推理继续占用 NPU。
  - 异常恢复、Ctrl+C 正常退出、设备释放等嵌入式工程细节。
- **执行优先级**：**P0**

## 5.  https://github.com/wzxzhuxi/rknn-3588-npu-yolo-accelerate-saturated

- **项目地址**：https://github.com/wzxzhuxi/rknn-3588-npu-yolo-accelerate-saturated
- **项目介绍**：从 RK3588 YOLOv5 多线程项目继续做性能重构，重点围绕三核 NPU、线程池、DDR、CPU、后处理、memcpy 和整条视频推理链路做极限性能分析。
- **需要复现/参考的亮点**：
  - 以 `npu_only_bench` 和端到端 pipeline 分开测量，区分“裸 NPU latency”和“完整系统 latency”。
  - 三核 NPU 利用率、worker/context 数量与吞吐量实验方法。
  - CPU / NPU / DDR 锁频和单变量 benchmark。
  - 检查后处理、调度、memcpy 是否成为 NPU 满载后的剩余瓶颈。
  - RKNN 模型转换中的 per-tensor / per-channel INT8 对比。
  - 对 sigmoid head、输入 dtype、`pass_through` 等正确性问题的排查思路。
  - **不能照抄其 175 FPS 作为当前项目目标**；OV13855 实时输入约 30 FPS 时，应重点测端到端延迟、Frame Age、CPU 占用和 P95/P99 抖动。
- **执行优先级**：**P0**

## 6.  https://github.com/Aba114514/Aerial_Detection_with_RK3588

- **项目地址**：https://github.com/Aba114514/Aerial_Detection_with_RK3588
- **项目介绍**：基于 RK3588/RK3588S 的高性能 C++ YOLO 检测项目，重点实现 GStreamer、RGA、DMA Zero-Copy、RKNN 多线程以及 MPP 硬件编解码。
- **需要复现/参考的亮点**：
  - `GStreamer/V4L2 → RGA → DMA → RKNN` 的硬件化图像链路。
  - RGA 同时完成 resize / letterbox / color convert，替换当前 CPU `cv::resize + cv::cvtColor`。
  - RGA 直接写入预分配 DMA 连续内存，NPU 直接读取，减少 CPU memcpy。
  - 三核 NPU 多 context / 线程池调度。
  - 对桌面显示、KMS、RTSP 等不同输出方式做解耦，当前项目可保留 Debug/Headless 两种运行模式。
  - `performance.sh` 的定频和性能复现方式。
- **执行优先级**：**P0**

## 7.  https://github.com/airockchip/rknn_model_zoo

- **项目地址**：https://github.com/airockchip/rknn_model_zoo
- **项目介绍**：Rockchip 官方 RKNN 模型示例仓库，覆盖 RK3588 等平台，包含 YOLO 系列模型转换、C/C++ 推理、后处理和量化参考。
- **需要复现/参考的亮点**：
  - 作为当前 YOLO 后处理和 RKNN 输入输出格式的 correctness baseline。
  - 对比官方 YOLOv5 / YOLOv8 / YOLO11 RKNN 示例。
  - 复用官方后处理思路，避免自己维护的 anchor / output layout 与实际模型不一致。
  - 建立 YOLOv5 baseline 与 YOLO11 候选的同输入 A/B 测试。
  - 模型部署时以官方 target platform、输入 dtype、output layout 和量化流程为基准。
- **执行优先级**：**P1**

## 8.  https://github.com/airockchip/rknn-toolkit2

- **项目地址**：https://github.com/airockchip/rknn-toolkit2
- **项目介绍**：Rockchip 当前 RKNN 软件栈主仓库，包含 RKNN-Toolkit2、Lite2、Runtime/rknpu2 等组件，支持 RK3588 模型转换、推理和性能分析。
- **需要复现/参考的亮点**：
  - RKNN 模型转换和性能分析的官方基线。
  - RKNN Runtime C/C++ API、Zero-Copy、multi-core、内部内存复用等能力。
  - 使用 RKNN profile / log 查看算子 `NPUTime`、MAC 利用率、带宽和 MappingEfficiency。
  - 结合《RJ3588优化心得和效果.md》验证算子融合、SiLU/Swish、Sigmoid、通道对齐等问题。
  - 混合 INT8/FP16、自动混合精度、权重压缩/共享等后续选项。
- **执行优先级**：**P1**

## 9.  https://github.com/airockchip/librga

- **项目地址**：https://github.com/airockchip/librga
- **项目介绍**：Rockchip 官方 RGA 用户态库，用于 2D 图像硬件加速，包括 resize、crop、format conversion、blit 等。
- **需要复现/参考的亮点**：
  - 替换 OpenCV CPU resize / color convert。
  - NV12 → RGB、letterbox、crop 等预处理硬件化。
  - 与 DMA-BUF / RKNN Zero-Copy 组合，建立固定复用的输入 buffer。
  - 记录 RGA latency、CPU 占用、内存拷贝次数，与原 OpenCV 路径做 A/B。
- **执行优先级**：**P0**

## 10.  https://github.com/rockchip-linux/mpp

- **项目地址**：https://github.com/rockchip-linux/mpp
- **项目介绍**：Rockchip Media Process Platform，提供视频硬件编解码接口。
- **需要复现/参考的亮点**：
  - 当前单摄像头主检测链路不需要为了“炫技术”强行加入解码；OV13855 是实时 V4L2/MIPI 输入。
  - 如果需要录像、RTSP/RTMP 输出或远程演示，使用 MPP 硬编码，避免 CPU 软件编码拖慢视觉和 ASR。
  - 推流/录像必须与视觉推理解耦，不能反向阻塞采集和 NPU。
  - 参考《RJ3588优化心得和效果.md》中多路视频瓶颈分析方法，但当前项目只做单路，不复现 4 路 4K 压力场景。
- **执行优先级**：**P1**

## 11.  https://github.com/k2-fsa/sherpa-onnx

- **项目地址**：https://github.com/k2-fsa/sherpa-onnx
- **项目介绍**：支持完全离线 STT、TTS、VAD 等能力的跨平台推理框架，支持 ARM64 和嵌入式系统，可用于 SenseVoice ASR。
- **需要复现/参考的亮点**：
  - C/C++ API 直接集成到现有工程，避免单独 Python 服务。
  - SenseVoice + VAD 的离线中文 ASR。
  - 以 A76 CPU 运行 ASR，NPU 专注 YOLO，形成 RK3588 异构资源分工。
  - 后续可评估 sherpa-onnx TTS，替换 eSpeak；但当前优先解决音频链路和调度，不把换音色当主线。
- **执行优先级**：**P0**

## 12.  https://github.com/leafqycc/rknn-cpp-Multithreading

- **项目地址**：https://github.com/leafqycc/rknn-cpp-Multithreading
- **项目介绍**：RK3588/RK3588S 上的 C++ YOLOv5 多线程 RKNN Demo，是多个后续性能项目的上游参考。
- **需要复现/参考的亮点**：
  - 对照当前 `Yolov5ThreadPool / Yolov5Model` 的历史结构。
  - 梳理 context pool、worker pool、回调和后处理的最小实现。
  - 用于说明当前项目如何从“多线程 Demo”进一步演化成“RGA/DMA/Latest-Frame/音频协同”的系统。
  - 不建议重新从该仓库开始开发，当前代码已经在它的思路上继续前进。
- **执行优先级**：**P2**

## 13.  https://github.com/felipedbene/rk3588-npu-lab

- **项目地址**：https://github.com/felipedbene/rk3588-npu-lab
- **项目介绍**：按 Stage 拆解 RK3588 NPU 实验，包括 NPU C API、FP16/INT8、YOLO、RGA letterbox、Zero-Copy DMA、MPP 和三核 NPU 完整流水线。
- **需要复现/参考的亮点**：
  - 很适合学习“单变量实验 → 组合优化”的 benchmark 方法。
  - `RGA letterbox vs CPU letterbox` 的独立测量方法。
  - FP16 vs INT8 的 fidelity / latency 对比。
  - NPU 单核 vs 多核、实时 telemetry、full pipeline 分层验证。
  - 与《RJ3588优化心得和效果.md》的“先拆链路、再找瓶颈”方法高度一致。
- **执行优先级**：**P1**

## 14.  https://github.com/suharvest/rkvoice-stream

- **项目地址**：https://github.com/suharvest/rkvoice-stream
- **项目介绍**：面向 RK3576/RK3588 的流式 ASR + TTS 项目，包含 ONNX/RKNN 混合后端和板端性能测试。
- **需要复现/参考的亮点**：
  - 作为后续 ASR/TTS 性能优化参考，尤其是 RTF、首音频延迟、混合 CPU/NPU pipeline。
  - 秋招主线第一版不建议让 ASR/TTS 与 YOLO 争抢 NPU。
  - 等 CPU SenseVoice + eSpeak/sherpa TTS 主链路稳定后，再评估 RKNN ASR/TTS。
- **执行优先级**：**P3**

---

# 当前项目的推荐参考组合

## 视觉主线（必须优先）

```text
当前可运行 YOLOv5 工程
    ↓
rknn-cpp-Multithreading（历史结构对照）
    ↓
Aerial_Detection_with_RK3588（RGA + DMA Zero-Copy）
    +
AlertGateway（Latest Frame + Pipeline 解耦）
    +
rknn-3588-npu-yolo-accelerate-saturated（性能 benchmark 方法）
    ↓
airockchip/rknn_model_zoo + rknn-toolkit2（官方 correctness / profile）
```

## 音频主线（必须优先）

```text
ELF2 P20 MIC
    ↓
VoiceEdgeMonitor
    ↓
ALSA + bounded queue + VAD
    ↓
sherpa-onnx / SenseVoice
    ↓
ASR Command Router
    ↓
SafetyEventEngine / SceneState
    ↓
Priority TTS
    ↓
ELF2 P19 Speaker
```

## 性能优化主线

完整执行《RJ3588优化心得和效果.md》的方法论：

```text
Baseline
  ↓
拆分 capture / preprocess / infer / postprocess / display / audio
  ↓
RGA + DMA Zero-Copy
  ↓
NPU multi-core / operator profile
  ↓
fusion / SiLU-ReLU / MappingEfficiency 实验
  ↓
INT8 calibration / mixed precision
  ↓
A76/A55 affinity + CPU/NPU governor
  ↓
DDR/DMC + CPUIdle
  ↓
P50/P95/P99 + temperature + stability
```

其中，模型结构类优化（如 SiLU → ReLU、通道重构）必须以精度回归为准；**全部纳入实验，不代表最终生产配置必须全部启用**。
