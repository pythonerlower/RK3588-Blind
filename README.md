# RK3588 Blind — Phase 12 最终系统与NPU负载矩阵

本仓库在 RK3588 / ELF2 上以多阶段方式实现一个面向盲人道路安全的端上多模态系统。
Phase 1–8 已经分别在宿主机和 ELF2 板上完成验收；Phase 9 把它们组合成可执行链路，
Phase 10 完成工程收口后，Phase 11 增加 OV13855 FRONT + Microdia USB UVC NEAR，
通过共享 NPU pool、分路 SceneState 与事件级软同步补充近场视野；Phase 12进一步用
FPS×核心数矩阵验证三核配置的适用边界。

```text
OV13855 NV12 → Latest Frame → 最先空闲的 worker
                                  ↓
                      worker 专属 RGA + RKNN DMA
                                  ↓
                     context0/1/2 → NPU Core0/1/2
                                  ↓
                  YOLOv5 detect → SafetyEventEngine
                          ├→ Phase 6 MIC / VAD / ASR / TTS
                          ├→ Phase 7 SceneState + Priority TTS
                          └→ Phase 8 MPP H.264 + PC RTP Stream
```

Phase 11 在该基线上增加：

```text
OV13855 / FRONT ─→ Latest[FRONT] ─┐
                                  ├→ shared 3-worker RKNN pool
USB MJPEG / NEAR ─→ Latest[NEAR] ─┘
        └→ CLOCK_MONOTONIC + 33 ms FramePairSynchronizer（仅诊断）

SceneState[FRONT/NEAR] → 150 ms Event Fusion → Priority TTS
```

它不是双目系统，不做视差、深度、像素融合或曝光同步。USB 不可用时自动保留 FRONT
单摄链路；最终默认 cadence 是 FRONT 30、NEAR 30，三颗 NPU Core 均衡承担任务。

## Phase 11 快速入口

```bash
# 中文说明：ELF2 构建 Phase11 与全部纯逻辑测试。
cmake -S . -B build-phase11 -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DBUILD_RUNTIME=ON -DBUILD_TESTING=ON -DBUILD_AUDIO_RUNTIME=ON \
  -DSHERPA_ONNX_ROOT=/home/elf/rk3588_blind_deps/phase6/sherpa-onnx-v1.12.23-linux-aarch64-shared-cpu
cmake --build build-phase11 -j4
ctest --test-dir build-phase11 --output-on-failure

# 中文说明：三组 A/B 与 USB 缺失降级 smoke。
./tools/bench.sh --phase 11 --duration 15 \
  --binary ./build-phase11/yolov5_phase11
```

最终 ELF2：`PHASE11_PASS=1`；FRONT E2E P95 60.682→61.790 ms（+1.825%）；
同步 delta P95 30.265 ms；两路零 starvation/零覆盖。详见
`docs/multi_camera_phase11.md` 与 `logs/phase11/phase11_verification.md`。

## Phase 12 NPU矩阵结论

Phase12完成5组FRONT/NEAR FPS与1/2/3 worker的15-case矩阵，并补测6个边界case。
最终规律是：单路/低负载用1核，双路突发通常需要2核，双路接近30+30 FPS且关注P95
新鲜度时使用3核。最终默认保持3 worker、双路30 FPS；三核均衡是结果，Frame Age P95
改善才是保留理由。

**代码已收口并清理冗余文件，准备提交云端。**

```bash
# 中文说明：约90秒执行完整矩阵；debugfs负载采样需要同一终端的sudo凭据。
sudo -v
PHASE12_DURATION=6 ./scripts/phase12_npu_matrix.sh

python3 tools/summarize_phase12.py \
  --input-dir logs/phase12/matrix \
  --csv logs/phase12/matrix_results.csv \
  --markdown logs/phase12/matrix_results.md
```

详见 `logs/phase12/phase12_analysis.md`。

主要行为：

- `--preprocess opencv|rga`：保留 A/B 双后端；RGA 路径直接接收 NV12。
- `--io copy|zero-copy`：保留 Phase1 copy 基线；Phase2 默认 zero-copy。
- `--queue fifo|latest`：FIFO 用于基线比较；Latest Frame 始终覆盖未处理旧帧。
- `--headless|--display`：benchmark 默认完全移除 GUI 关键路径。
- 固定核绑定失败即终止初始化；不允许降级 AUTO 后生成伪三核 benchmark。
- FIFO 使用最短 pending worker 优先；Latest 为 FRONT/NEAR 各一槽，由空闲 worker领取。
- Phase11 双摄实测默认选择 3 worker；Phase10 单摄回退仍为 1，CLI 支持 1/2/3。
- `--worker-cpus` 只接受显式、无重复的 CPU ID，并回读确认。
- `--mic-gain keep|max`（默认 keep）与 `--tts-volume 0..200`（默认 150），
  避免现场误触发最大硬件增益或制造 eSpeak 削波。
- DANGER 使用 P0 抢占普通语音；同事件通过 persistence/hysteresis/cooldown 去重。
- 播放期间和 250 ms guard 内屏蔽 ASR，避免喇叭回采形成自激循环。
- Phase 9 强制启用 `--record`/`--stream` 时使用固定容量媒体队列，不反压摄像头或 AI。

## Phase 9 最终验收

```bash
# 中文说明：Phase 9 在 ELF2 上完成 15 秒最终集成验收（视觉 + 音频 + 安全 + MPP）。
./tools/bench.sh --phase 9 --duration 15 \
  --binary ./build-phase9/yolov5_phase9
```

最终 ELF2：15/15 测试通过；Vision/Inference/Frame Age P95 稳定在 ~60 ms；
Audio 241,152 样本 0 错误；half-duplex 抑制 233–353 帧；自激 ASR 0；
Media 441 段 H.264、30.017 fps、1.984 Mbps；PROFILE_RESTORE PASS。详见
`logs/phase9/phase9_verification.md`、`docs/PHASE9_NOTES.md`。

## 项目程序文件结构

```text
RK3588_blind/
├── CMakeLists.txt                 # 宿主机纯逻辑测试与 ELF2 板端程序的统一构建入口
├── config/
│   └── default.yaml               # Phase 12 最终三核/双摄启动契约
├── src/
│   ├── main_thread_camera.cpp     # CLI、摄像头、推理回调、显示/音频/录像编排
│   ├── yolov5model.*              # 本地 RKNN context、copy/zero-copy 输入与安全 output 生命周期
│   ├── yolov5threadpool.*         # RKNN 三 worker 与 FIFO/Latest 双调度策略
│   ├── audio/                     # ALSA、PCM queue、Silero/SenseVoice 与 persistent TTS
│   ├── media/                     # MPP H.264 FileSink 与 UDP/RTP StreamSink（固定容量）
│   ├── runtime/
│   │   ├── cpu_affinity.*         # 显式 CPU 列表契约；默认不猜测核类型
│   │   ├── io_mode.*              # copy/zero-copy CLI 稳定枚举
│   │   ├── phase9_config.*        # --safety-roi / --key-classes / --mic-gain / --tts-volume 解析
│   │   ├── rknn_io_buffer.*       # RKNN DMA + RGA handle 的 RAII 与缓存所有权边界
│   │   ├── worker_scheduler.*     # 队列策略与最短 pending worker 选择
│   │   └── camera_scheduler.*     # 双路 ready-camera round-robin
│   ├── safety/                    # SceneState + SafetyEvent + MultiCameraEventFusion
│   └── video/
│       ├── letterbox.*            # 与硬件无关的 letterbox 参数和 bbox 逆映射
│       ├── camera_types.*         # 摄像头角色、配置与统一软件时间戳
│       ├── frame_pair_synchronizer.* # 固定窗口配对诊断
│       ├── latest_frame.h         # 容量 1、覆盖旧帧、可停止唤醒的 mailbox
│       └── rga_preprocess.*       # OpenCV/RGA 双后端；NV12→RGB ROI 写入
├── tests/
│   ├── phase*_unit_tests.cpp      # 每阶段纯逻辑测试
│   ├── phase6_audio_file_smoke.cpp# MIC→VAD→ASR→TTS 文件级烟测
│   ├── phase7_scenario_smoke.cpp  # 风险/抢占确定性 scenario 烟测
│   └── test_summarize_phase*.py   # Phase 3–11 汇总器回归测试
├── tools/
│   ├── bench.sh                   # Phase1~11功能benchmark与Phase5自动回滚
│   ├── telemetry.py               # CPU/NPU/频率/RSS/温度只读采集
│   ├── summarize_phase*.py        # Phase 3–12 汇总器
│   └── summarize_phase12.py       # FPS×NPU核心矩阵汇总
├── scripts/
│   ├── start.sh                   # Phase12验证的最终启动入口；含stock恢复trap
│   ├── perf_profile.sh            # stock/balanced/benchmark 与单变量 sysfs profile
│   ├── setup_mic_gain.sh          # NAU8822 ADC/PGA 加固脚本
│   ├── phase5_probe.sh            # 只读 topology/BSP 节点探测
│   ├── phase12_npu_matrix.sh      # 15-case NPU负载矩阵
│   └── rk3588-blind-perf.service  # 可选 systemd oneshot 模板（默认不安装）
├── reports/                       # benchmark 生成物（不纳入 Git）
├── logs/                          # Phase1–12开发、调试和板端验证记录
├── docs/
│   ├── architecture.md            # Phase1–12最终架构总结
│   ├── benchmark.md               # Phase1–12 benchmark总结
│   ├── multi_camera_phase11.md    # 双摄时序、融合、性能与局限
│   ├── open_source_adoption.md    # 上游项目采用说明
│   ├── PHASE9_NOTES.md            # Phase 9 收口摘要与下一步
│   ├── PROJECT_STATE.md           # 项目当前目标、状态、下一步
│   └── OPEN_SOURCE.md             # 历史阶段的上游采用说明（Phase 1-6）
├── plan/                          # 分 Phase 目标与验收标准
├── rules/                         # 开发、测试、审查、验证和交付规则
├── reference/                     # Phase 0 可恢复基线与参考资料（保持只读）
└── test_scripts/                  # 既有 VNC/摄像头辅助验证步骤
```

职责边界：`video/` 不访问 RKNN；`runtime/` 只拥有 DMA/RGA 资源，不访问摄像头；
`audio/` 与 `media/` 各自封装实时队列，不直接共享摄像头或 RKNN 上下文；每个
RKNN worker 独占一个 context 和输入 buffer；主程序只做编排。后处理继续链接
`reference/` 的基线实现，Phase 2 本地模型层替换了其不安全的逐帧输入提交逻辑。

## 启动入口（Phase 12最终配置）

```bash
# 中文说明：以Phase12验证的3-worker、双路30FPS配置启动；退出时恢复stock。
# 中文说明：主程序保持桌面用户权限以访问 PulseAudio；只预热 sysfs 所需 sudo。
sudo -v && ./scripts/start.sh

# 中文说明：功能/降级回归仍走Phase11统一入口。
./tools/bench.sh --phase 11 --duration 15 \
  --binary ./build-phase11/yolov5_phase11
```

## ELF2 依赖

已探测的目标环境：Ubuntu 22.04 aarch64、OpenCV 4.5.4、librga 2.1.0、
RKNN Runtime（项目基线自带），摄像头 `/dev/video11`。

Phase6 额外依赖：`libasound2-dev`、`libespeak-ng-dev`、sherpa-onnx v1.12.23 ARM64
CPU runtime、Silero VAD 与 SenseVoice INT8。模型和运行库部署在仓库外部：
`/home/elf/rk3588_blind_deps/phase6`。

```bash
# 中文说明：在可访问 GitHub 的宿主机下载固定版本；SenseVoice 压缩包约 155 MiB。
curl -fL -O https://github.com/k2-fsa/sherpa-onnx/releases/download/v1.12.23/sherpa-onnx-v1.12.23-linux-aarch64-shared-cpu.tar.bz2
curl -fL -O https://github.com/k2-fsa/sherpa-onnx/releases/download/asr-models/sherpa-onnx-sense-voice-zh-en-ja-ko-yue-int8-2024-07-17.tar.bz2
curl -fL -O https://github.com/k2-fsa/sherpa-onnx/releases/download/asr-models/silero_vad.onnx
tar -xjf sherpa-onnx-v1.12.23-linux-aarch64-shared-cpu.tar.bz2
tar -xjf sherpa-onnx-sense-voice-zh-en-ja-ko-yue-int8-2024-07-17.tar.bz2

# 中文说明：官方 runtime 未附 C API 头；必须使用同一 v1.12.23 标签，禁止混用 master。
mkdir -p sherpa-onnx-v1.12.23-linux-aarch64-shared-cpu/include/sherpa-onnx/c-api
curl -fL -o sherpa-onnx-v1.12.23-linux-aarch64-shared-cpu/include/sherpa-onnx/c-api/c-api.h \
  https://raw.githubusercontent.com/k2-fsa/sherpa-onnx/v1.12.23/sherpa-onnx/c-api/c-api.h
```

已验证 SHA-256 见 `logs/phase6/phase6_development_log.md`；ELF2 无外网时先在宿主机
校验，再通过 SCP 传入并解压，避免在板端盲目重试。

```bash
# 中文说明：在项目根目录配置、编译并执行纯逻辑测试。
cmake -S . -B build -DBUILD_RUNTIME=ON -DBUILD_TESTING=ON
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

Phase6 ELF2 构建需显式启用音频 runtime：

```bash
# 中文说明：使用固定 ARM64 sherpa 前缀构建独立 Phase6 可执行文件。
cmake -S . -B build-phase6 -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DBUILD_RUNTIME=ON -DBUILD_TESTING=ON -DBUILD_AUDIO_RUNTIME=ON \
  -DSHERPA_ONNX_ROOT=/home/elf/rk3588_blind_deps/phase6/sherpa-onnx-v1.12.23-linux-aarch64-shared-cpu
cmake --build build-phase6 -j4
ctest --test-dir build-phase6 --output-on-failure
```

## 运行

```bash
# 中文说明：Phase12最终入口，自动应用balanced profile与退出时恢复stock。
sudo -v && ./scripts/start.sh

# 中文说明：开发期手动启动，使用 headless 与最近一帧策略。
./build-phase9/yolov5_phase9 \
  /home/elf/threadcamera_end/weight/rk3588/yolov5s.rknn 1 \
  --preprocess rga --io zero-copy --queue latest \
  --headless --no-video-output --duration 15
```

## 最终文档

- `docs/architecture.md`：模块拓扑、数据流、模块依赖表、关键状态机、资源分配。
- `docs/benchmark.md`：Phase1–12关键结果、Phase11验收和Phase12矩阵。
- `docs/open_source_adoption.md`：上游项目采用表、ELF2 适配要点、License 与分发说明。
- `config/default.yaml`：Phase12最终启动契约；与`scripts/start.sh`、架构文档同步。
- `scripts/start.sh`：Phase12验证的最终启动入口，含stock恢复trap。
- `logs/phase12/phase12_analysis.md`：核心数收益边界、日志验证和外部资料。

## Phase 6 运行与验收

```bash
# 中文说明：同时运行视觉、板载 MIC、Silero VAD、SenseVoice 与 persistent TTS。
deps=/home/elf/rk3588_blind_deps/phase6
sensevoice="$deps/sherpa-onnx-sense-voice-zh-en-ja-ko-yue-int8-2024-07-17"
./build-phase6/yolov5_phase6 \
  /home/elf/threadcamera_end/weight/rk3588/yolov5s.rknn 1 \
  --preprocess rga --io zero-copy --queue latest --headless --no-video-output \
  --audio-capture --audio-input plughw:CARD=rockchipnau8822,DEV=0 \
  --audio-output pulse --vad-model "$deps/silero_vad.onnx" \
  --asr-model "$sensevoice/model.int8.onnx" --asr-tokens "$sensevoice/tokens.txt"

# 中文说明：生成 5 条预置 WAV，并执行 15 秒 MIC/ASR/TTS/视觉统一验收。
./tools/bench.sh --phase 6 --duration 15
```

最终 fresh run：Inference/E2E/Frame Age P95 为 26.107/60.729/27.418 ms；MIC
241,152 样本，overrun/PCM drop/playback underrun 均为 0；预置 WAV ASR RTF P95
为 0.091，固定命令 3/5。相对同环境无音频视觉基线，E2E P95 回退约 0.24%。详见
`logs/phase6/phase6_verification.md`。

## Phase 4 Benchmark

```bash
# 中文说明：固定同一视频的前 20 帧，正常计时和 operator profile 分开运行。
sudo ./tools/bench.sh --phase 4 --duration 15 \
  --binary ./build-phase4/phase4_model_probe --telemetry-sudo
```

最终 ELF2 三轮结果：ReLU inference P50 改善 31.57%~31.76%，但固定样例
class multiset Jaccard 仅 0.508，故决策为 `KEEP_RELU_AS_EXPERIMENT`。不能据此声称
精度无损。完整证据见 `logs/phase4/phase4_verification.md`。

## Phase 5 Benchmark 与 balanced 运行

```bash
# 中文说明：最终对比 stock、balanced、benchmark；退出时无条件恢复本轮 stock 快照。
sudo ./tools/bench.sh --phase 5 --duration 45 \
  --binary ./build-phase5/yolov5_phase5 \
  --phase5-cases stock,balanced,benchmark

# 中文说明：产品运行前应用已验证的 balanced sysfs 部分，并动态取得性能核列表。
sudo ./scripts/perf_profile.sh balanced
performance_cpus="$(./scripts/perf_profile.sh print-performance-cpus)"
./build-phase5/yolov5_phase5 \
  /home/elf/threadcamera_end/weight/rk3588/yolov5s.rknn 1 \
  --preprocess rga --io zero-copy --queue latest \
  --worker-cpus "$performance_cpus" --headless --no-audio --no-video-output

# 中文说明：程序停止后恢复启动前实际状态，不写死其他板卡的 governor/频率。
sudo ./scripts/perf_profile.sh stock
```

最终 ELF2 数据：balanced 相比 stock 的 Inference P95 改善 14.670%，E2E P95 改善
7.752%，Frame Age P95 改善 17.106%，最大温升 1.846 ℃。benchmark 仅额外改善约
0.04 个百分点，因此全 CPU/NPU/DDR 锁频不进入默认配置。完整证据见
`logs/phase5/phase5_verification.md`。

## Phase 3 Benchmark（保留回归入口）

```bash
# 中文说明：debugfs 负载需要 root；交互终端先缓存 sudo 凭据。
sudo -v

# 中文说明：约 15 秒内固定其他变量，依次执行 1/2/3 worker。
./tools/bench.sh --phase 3 --duration 15 \
  --binary ./build/yolov5_phase3 --telemetry-sudo
```

输出：

```text
reports/phase3_summary.txt
reports/phase3_metrics.csv
reports/phase3_raw.log
reports/phase3_telemetry.csv
```

`PASS` 要求固定 worker/core 映射、每个启用核心观测到真实 NPU 负载、无预处理/推理
失败、worker 全部执行且退出时 pending 为 0、Latest Frame 水位不超过 1。负载权限不足
时明确为 `WARN/UNVERIFIED`，不能仅凭 core-mask API success 宣称三核生效。

当前 ELF2 三轮重复结果综合判定为 **PERF_PASS**，三轮均选择
`best_worker_count=1`：1/2/3 worker 聚合 FPS 中位值分别为 27.978/28.048/28.045，
吞吐等价；1 worker inference P95 为 25.768 ms，比 2 worker 低约 9.4%，E2E P95
低约 4.5%。三核模式仍保留，W3 的三个核心均有真实非零负载。完整证据见
`logs/phase3/phase3_verification.md`。

宿主机没有 OpenCV/RGA 时仍可执行纯逻辑测试：

```bash
# 中文说明：只验证 letterbox 数学和 Latest Frame 并发契约。
cmake -S . -B build-host -DBUILD_RUNTIME=OFF -DBUILD_TESTING=ON
cmake --build build-host -j4
ctest --test-dir build-host --output-on-failure
```
