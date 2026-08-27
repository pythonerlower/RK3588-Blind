# Architecture — RK3588 Blind Multimodal System

> Phase 12 收口后的最终架构说明。所有结论必须对应到 `logs/phaseN/` 的实测证据。
>
> **Phase 12 已完成，FPS×NPU核心矩阵已验证，空目录和冗余文件已清理。**

## 1. 设计目标

- 在 RK3588 / ELF2 板上以单进程形式完成视觉检测 + 语音交互 + 风险播报 + 媒体输出的多模态系统。
- 每个能力（视觉 / 音频 / 安全 / 媒体）都封装在独立的静态库中，互不直接持有对方状态。
- 任何对硬件的修改都必须可恢复，且与 runtime profile 解耦。
- 项目不重复实现 RKNN/RGA/MPP 的官方逻辑；只写适配层与状态机。

## 2. 模块拓扑

```text
+------------------------------------------------------------+
|                       main_thread_camera                   |
|  (CLI 解析、摄像头捕获、worker 调度、音频/媒体编排)         |
+------+----------------+----------------+------------------+
       |                |                |
       v                v                v
+-----------------+ +----------------+ +------------------+
|   video 模块    | |  runtime 模块  | |   外部子进程      |
| letterbox       | | cpu_affinity   | | (无；统一单进程)  |
| rga_preprocess  | | io_mode        | |                  |
| latest_frame    | | rknn_io_buffer | |                  |
|                 | | worker_sched.  | |                  |
|                 | | phase9_config  | |                  |
+-----------------+ +----------------+------------------+
        |                  |                 |
        v                  v                 v
+------------------------------------------------------------+
|                     yolov5model / model_engine             |
|           (RKNN context + zero-copy 输入 + postprocess)    |
+------------------------------------------------------------+
        |
        v
+------------------------------------------------------------+
|                       安全 / 音频 / 媒体                    |
| safety:   scene_state + safety_event_engine + command_router|
| audio:    phase6_audio_runtime / phase6_audio_core          |
| media:    phase8_media_runtime / phase8_media_core          |
+------------------------------------------------------------+
```

## 3. 数据流

```text
OV13855 / FRONT ─→ CaptureThread ─→ LatestTask[FRONT] ─┐
                                                       ├→ CameraAwareScheduler
USB UVC / NEAR ─→ CaptureThread ─→ LatestTask[NEAR] ──┘      │
                                                             v
                                            worker0/1/2 → NPU Core0/1/2
   │
   ├─ video::letterbox (硬件无关的 letterbox + bbox 逆映射)
   ├─ video::rga_preprocess (NV12 → RGB 写入 RKNN 输入 buffer；RGA 路径不经 CPU)
   ├─ runtime::rknn_io_buffer (zero-copy: RGA 输出 → RKNN input attr)
   ├─ yolov5model::forward (3 个 RKNN context 独占；本项目多 context 不共享输入 buffer)
   └─ safety::safety_event_engine (ROI + 风险状态机 + persistence/hysteresis/cooldown)
            │
            ├─ audio::priority_audio_queue (P0 DANGER 抢占 P1；重复去重)
            │      └─ audio::persistent_alsa_playback (差分立体声，P19 兼容)
            └─ media::media_service (固定容量队列；过载允许丢帧；不反压 AI)
                  ├─ media::file_sink   (本地裸 H.264，写盘 /tmp/*.h264)
                  └─ media::stream_sink (RTP/UDP → 192.168.137.100:5004)
```

## 4. 模块依赖与构建产物

| 模块 | 头文件 | 实现 | 构建目标 | 职责边界 |
|------|--------|------|----------|----------|
| phase1_letterbox | src/video/letterbox.h | src/video/letterbox.cpp | static | 硬件无关的 letterbox 数学 |
| phase1_preprocess | src/video/rga_preprocess.h | src/video/rga_preprocess.cpp | static | NV12→RGB；RGA 与 OpenCV 双后端 |
| phase2_io_mode | src/runtime/io_mode.h | src/runtime/io_mode.cpp | static | `--io` copy / zero-copy CLI 契约 |
| phase2_rknn_io | src/runtime/rknn_io_buffer.h | src/runtime/rknn_io_buffer.cpp | static | RKNN input attr 与 RGA handle 的 RAII |
| phase3_worker_scheduler | src/runtime/worker_scheduler.h | src/runtime/worker_scheduler.cpp | static | FIFO / Latest 调度与最短 pending 选择 |
| phase5_cpu_affinity | src/runtime/cpu_affinity.h | src/runtime/cpu_affinity.cpp | static | 显式 CPU 列表契约，不做猜测 |
| phase6_audio_core | src/audio/*.h | src/audio/{audio_arbitrator,command_router,pcm_channel_mapper,priority_audio_queue,vad_state_tracker}.cpp | static | 音频纯逻辑与单测可覆盖层 |
| phase6_audio_runtime | src/audio/audio_capture.h 等 | src/audio/{audio_capture,audio_playback,audio_service,vad_asr_worker}.cpp | static (ALSA + sherpa-onnx + eSpeak) | 实时音频 I/O、VAD、ASR、persistent TTS |
| phase7_safety_core | src/safety/*.h | src/safety/{scene_state,safety_event_engine,command_router}.cpp | static | 风险状态机与命令路由 |
| phase8_media_core | src/media/media_config.h | src/media/media_config.cpp | static | 媒体队列容量、码率默认值 |
| phase8_media_runtime | src/media/*.h | src/media/{file_sink,media_service,mpp_encoder,stream_sink}.cpp | static (MPP + GStreamer) | H.264 编码、文件、UDP/RTP |
| phase9_runtime_config | src/runtime/phase9_config.h | src/runtime/phase9_config.cpp | static | `--safety-roi/--key-classes/--mic-gain/--tts-volume` 解析契约 |
| model_engine | src/yolov5model.h | src/yolov5model.cpp + reference/threadcamera_end/src/postprocess.cpp | shared | RKNN 多 context、zero-copy、postprocess |
| yolov5_phase9 | src/main_thread_camera.cpp |  | executable | CLI、编排、退出排空 |
| phase11_multi_camera_core | src/video/camera_types.* 等 | camera/sync/scheduler | static | 双摄元数据、窗口配对与公平选择 |
| yolov5_phase11 | src/main_thread_camera.cpp |  | executable | 双采集、分路状态、事件融合与降级编排 |

## 5. 关键状态机

### 5.1 SafetyEventEngine（`src/safety/safety_event_engine.{h,cpp}`）

```text
NORMAL
   │  ROI 内 relative_area 上升或连续帧判定为 DANGER 候选
   ▼
RISING
   │  persistence 计时内仍满足阈值
   ▼
DANGER (P0)
   │  cooldown 结束且仍满足阈值
   ▼
RISING
   │  hysteresis 阈值以下
   ▼
NORMAL
```

- persistence：候选到确认 DANGER 的最小帧数。
- hysteresis：NORMAL 与 RISING 的阈值差，避免抖动。
- cooldown：同一事件的最短抑制时间。
- DANGER → priority_audio_queue 中以 P0 抢占普通播报；同事件可重播最后消息。

### 5.2 Phase 5/Phase 6/Phase 8/Phase 9 编译宏

| 宏 | 作用 | 依赖 |
|----|------|------|
| `RK3588_BLIND_PHASE5` | 启用性能核 affinity 与 CPUIdle 调整 | sysfs profile |
| `RK3588_BLIND_PHASE6_AUDIO` | 启用 ALSA capture + sherpa-onnx VAD/ASR + eSpeak TTS | Phase 6 runtime 库 |
| `RK3588_BLIND_PHASE7_SAFETY` | 启用 SceneState + SafetyEventEngine | Phase 7 库 |
| `RK3588_BLIND_PHASE8_MEDIA` | 启用 MPP H.264 + FileSink + StreamSink | MPP + GStreamer |
| `RK3588_BLIND_PHASE9_FINAL` | 启用 Phase 9 集成入口（同一进程同时打开以上子模块） | CMake 组合宏 |
| `RK3588_BLIND_PHASE11_MULTI_CAMERA` | 启用 NEAR UVC、双路 Latest、软同步和事件融合 | Phase11 core |

### 5.3 Phase 11 双摄时序

两路 CaptureThread 从不互等。`FramePairSynchronizer` 只复制元数据并使用固定容量 4；
SafetyEvent 不等待 MATCH。共享 NPU pool 含三个context，每路只有一个可覆盖槽；最终cadence
为 FRONT 30 / NEAR 30，三个 worker 分别绑定 NPU Core0/1/2。详见
`docs/multi_camera_phase11.md`。

### 5.4 Phase 12 NPU核心选择

每个worker独占一个RKNN context和Core mask。Phase12证明核心数由到达率和瞬时并发决定：

```text
低负载/单路 → 1 worker
双路突发但未高负载 → 2 workers
双路接近30+30 FPS且关注P95 → 3 workers
```

增加context不会缩短单帧26–28 ms推理，只提高帧间并行；超过所需并行度后只增加RSS。

## 6. 资源分配

| 硬件 | 用途 |
|------|------|
| NPU Core0/1/2 | YOLOv5 三 context 并行推理 |
| RGA | NV12 resize / letterbox / color convert |
| A76 核 | RKNN submit / postprocess / ASR / TTS 主路径 |
| A55 核 | 后台日志、媒体线程、遥测写盘 |
| MPP | H.264 硬编码 + 文件 + UDP/RTP |
| ALSA NAU8822 | 16 kHz / 1 channel / S16_LE capture |
| PulseAudio `pulse` sink | 默认 playback；物理 A/B 时切 `plughw` |

## 7. 配置契约

`config/default.yaml` 是所有外部脚本与运行入口的唯一事实源：

- 字段重命名或新增必须同步更新 `scripts/start.sh`、`docs/architecture.md`、`README.md`。
- 任何 CLI 默认值必须能在该文件中找到对应字段；临时硬编码需在 PR 中标注 TODO。

## 8. 可恢复性

- `scripts/perf_profile.sh` 在首次写节点前原子保存 stock 快照到
  `/run/rk3588_blind/perf_profile.state`。
- `scripts/start.sh` 通过 `trap restore_profile EXIT INT TERM` 无条件恢复。
- `tools/bench.sh --phase 9` 在跑完任意子用例后恢复 stock，再继续下一用例。
- Phase 1–12纯逻辑/汇总测试不访问硬件；真实采集与NPU矩阵必须在ELF2验证。

## 9. 与上游参考工程的关系

详见 `docs/open_source_adoption.md`。本项目不复用开源项目源码，只复用其工程原则
与 API 契约；任何新增外部依赖必须在该文档登记并固定 commit / version。
