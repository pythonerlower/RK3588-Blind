# RK3588 Blind — 面向视障人士的道路安全端侧多模态感知系统

基于 Rockchip RK3588 / ELF 2 开发板实现的端侧多模态道路安全感知系统，为视障人士提供实时的障碍物检测、环境语音播报和远程监控能力。

## 主要特性

- **端侧推理**：利用 RKNN SDK 在 RK3588 NPU 上运行 YOLOv5s 目标检测
- **多模态融合**：集成摄像头检测、语音交互（VAD + ASR + TTS）和视频流媒体
- **多核并行**：支持 1/2/3 worker 的 NPU 负载均衡，可根据场景自动选择最优配置
- **双摄像头支持**：远场（OV13855 FRONT）+ 近场（Microdia USB UVC NEAR）视场覆盖
- **安全事件引擎**：场景状态管理与优先级语音播报，支持 P0 紧急事件抢占
- **媒体输出**：本地 H.264 录像录制与 RTP 网络流媒体传输
- **零拷贝架构**：RGA 硬件预处理 + RKNN DMA 直接输入，最小化数据拷贝开销

## 系统架构

```text
摄像头输入（NV12/YUV）
       │
       ▼
  RGA 硬件预处理 ──────► NPU Core Pool（1/2/3 核）
       │                   │
       ▼                   ▼
  YOLOv5s 目标检测    SafetyEventEngine
                            │
           ┌────────────────┼────────────────┐
           ▼                ▼                ▼
      语音播报(TTS)    场景状态融合      媒体输出
         │                                   │
         ▼                                   ▼
      ASR/VAD/TTS                       H.264/RTP
```

## 快速开始

### 环境要求

- Rockchip RK3588 / ELF 2 开发板
- Ubuntu 22.04 aarch64
- OpenCV 4.5.4+
- librga 2.1.0+
- RKNN Runtime SDK

### 构建

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DBUILD_RUNTIME=ON -DBUILD_TESTING=ON
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

### 运行

```bash
sudo -v && ./scripts/start.sh

./build/yolov5_main \
  /path/to/yolov5s.rknn 1 \
  --preprocess rga --io zero-copy --queue latest \
  --headless --no-video-output --duration 15
```

## 命令行参数

| 参数 | 说明 | 默认值 |
|------|------|--------|
| `--preprocess opencv\|rga` | 预处理后端 | `rga` |
| `--io copy\|zero-copy` | 数据传输模式 | `zero-copy` |
| `--queue fifo\|latest` | 帧调度策略 | `latest` |
| `--workers 1\|2\|3` | NPU worker 数量 | `3` |
| `--worker-cpus CPU_IDS` | Worker CPU 亲和性 | - |
| `--headless` | 无显示模式 | - |
| `--duration SECONDS` | 运行时长 | - |
| `--mic-gain keep\|max` | 麦克风增益 | `keep` |
| `--tts-volume 0-200` | TTS 音量 | `150` |

## 完整参数说明

### 核心推理参数

- `--preprocess opencv|rga`：选择 OpenCV 或 RGA 硬件进行图像预处理。RGA 路径直接接收 NV12 格式，效率更高。
- `--io copy|zero-copy`：copy 模式为基线实现；zero-copy 模式通过 RKNN DMA 直接传输数据。
- `--queue fifo|latest`：FIFO 模式按顺序处理帧；Latest Frame 模式始终处理最新帧。

### 多核调度

- `--workers 1|2|3`：NPU worker 数量。单路/低负载场景用 1 核即可；双路突发建议 2 核；双路接近 30+30 FPS 且关注 P95 新鲜度时使用 3 核。
- `--worker-cpus CPU_IDS`：显式指定 worker 绑定的 CPU ID，格式如 `2,3,4`。

### 音频参数

- `--audio-capture`：启用音频采集
- `--audio-input DEVICE`：音频输入设备，如 `plughw:CARD=rockchipnau8822,DEV=0`
- `--audio-output TYPE`：音频输出类型，支持 `pulse`、`alsa`
- `--vad-model PATH`：Silero VAD 模型路径
- `--asr-model PATH`：SenseVoice ASR 模型路径
- `--mic-gain keep|max`：麦克风增益模式，`keep` 保持当前配置，`max` 设为最大
- `--tts-volume 0-200`：TTS 音量，建议 150 避免削波

### 媒体参数

- `--record`：启用 H.264 本地录像
- `--stream`：启用 RTP 网络流媒体
- `--stream-addr IP:PORT`：RTP 流目标地址

## 项目结构

```
RK3588_blind/
├── CMakeLists.txt                 # 构建入口
├── config/
│   └── default.yaml               # 默认配置
├── src/
│   ├── main_thread_camera.cpp     # 主程序与摄像头编排
│   ├── yolov5model.*              # RKNN 模型封装
│   ├── yolov5threadpool.*         # NPU worker 线程池
│   ├── audio/                     # ALSA、VAD、ASR、TTS 模块
│   ├── media/                     # H.264 录像与 RTP 流媒体
│   ├── runtime/                   # CPU 亲和性、IO 模式、worker 调度
│   ├── safety/                    # 场景状态与安全事件引擎
│   └── video/                     # 摄像头、letterbox、RGA 预处理
├── tests/                         # 单元测试与集成测试
├── tools/
│   ├── bench.sh                   # 性能基准测试
│   ├── telemetry.py               # 系统遥测采集
│   └── summarize_phase*.py        # 测试结果汇总
├── scripts/
│   ├── start.sh                   # 启动脚本
│   ├── perf_profile.sh            # 性能调优脚本
│   └── phase12_npu_matrix.sh      # NPU 负载矩阵测试
├── docs/
│   ├── architecture.md            # 系统架构文档
│   ├── benchmark.md              # 性能基准文档
│   └── multi_camera_phase11.md    # 双摄系统说明
└── logs/                          # 开发日志与验证记录
```

## 音频功能（Phase 6）

构建支持音频的版本需要额外配置：

```bash
cmake -S . -B build-phase6 -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DBUILD_RUNTIME=ON -DBUILD_TESTING=ON -DBUILD_AUDIO_RUNTIME=ON \
  -DSHERPA_ONNX_ROOT=/path/to/sherpa-onnx
cmake --build build-phase6 -j4

./build-phase6/yolov5_phase6 \
  /path/to/yolov5s.rknn 1 \
  --preprocess rga --io zero-copy --queue latest \
  --headless --no-video-output \
  --audio-capture --audio-input plughw:CARD=rockchipnau8822,DEV=0 \
  --audio-output pulse \
  --vad-model /path/to/silero_vad.onnx \
  --asr-model /path/to/sensevoice/model.int8.onnx \
  --asr-tokens /path/to/sensevoice/tokens.txt
```

### 音频依赖

- libasound2-dev
- libespeak-ng-dev
- sherpa-onnx v1.12.23 (ARM64 CPU runtime)
- Silero VAD 模型
- SenseVoice INT8 模型

## 双摄像头支持（Phase 11）

Phase 11 引入了双摄像头配置：

- **FRONT**：OV13855 摄像头，负责远场视野
- **NEAR**：Microdia USB UVC 摄像头，负责近场视野

两路共享 NPU worker pool，通过 SceneState 进行事件融合，生成优先级语音播报。

> 注：这不是双目系统，不做视差、深度或像素融合。USB 摄像头不可用时自动回退到 FRONT 单摄模式。

## NPU 负载矩阵（Phase 12）

Phase 12 完成了不同 FPS 与 worker 数量的性能矩阵测试：

| 配置 | 适用场景 |
|------|----------|
| 1 worker | 单路、低负载场景 |
| 2 workers | 双路突发检测 |
| 3 workers | 双路 30+30 FPS，关注 P95 新鲜度 |

运行 NPU 矩阵测试：

```bash
sudo -v
PHASE12_DURATION=6 ./scripts/phase12_npu_matrix.sh

python3 tools/summarize_phase12.py \
  --input-dir logs/phase12/matrix \
  --csv logs/phase12/matrix_results.csv \
  --markdown logs/phase12/matrix_results.md
```

## 性能基准

### 单摄模式（Phase 9）

| 指标 | 结果 |
|------|------|
| Vision E2E P95 | ~60 ms |
| Inference P95 | ~26 ms |
| Frame Age P95 | ~27 ms |
| Audio 样本 | 241,152（0 错误） |
| Media H.264 | 30.017 fps @ 1.984 Mbps |

### 双摄模式（Phase 11）

| 指标 | FRONT | NEAR |
|------|-------|------|
| E2E P95 | 61.790 ms | - |
| 同步 delta P95 | 30.265 ms | - |
| Starvation | 0 | 0 |
| 覆盖 | 0 | 0 |

## 文档

- [系统架构](docs/architecture.md)：模块拓扑、数据流、依赖关系
- [性能基准](docs/benchmark.md)：完整测试结果与分析
- [双摄系统说明](docs/multi_camera_phase11.md)：双摄时序与融合机制
- [开源采用说明](docs/open_source_adoption.md)：上游项目采用与许可信息

## 许可

本项目基于 Apache 2.0 许可证开源。
