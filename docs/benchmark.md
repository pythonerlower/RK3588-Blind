# Benchmark — RK3588 Blind Multimodal System

> Phase 12 收口后的最终benchmark总览。所有数据均来自ELF2板上
> 实测，禁止把宿主机结果或上游项目数字混入本表。
>
> **Phase 12 已完成收口，代码提交云端中。**

## 1. 测试环境

- 板卡：ELF 2 / RK3588（4×A76 + 4×A55，Mali-G610，NPU 3 核）
- 系统：Ubuntu 22.04 aarch64、Linux 5.10.209
- BSP：Rockchip BSP（dpf、对齐 `armbian` / `rk3588-debos` 验证）
- 摄像头：OV13855 `/dev/video11` + Microdia UVC稳定by-id
- 声卡：NAU8822 MIC（card 1），PulseAudio sink `pulse`
- ASR / VAD：`sherpa-onnx v1.12.23` ARM64 CPU runtime，Silero VAD，SenseVoice INT8
- 媒体：Rockchip MPP 1.3.9 + GStreamer app 1.20.1
- PC 接收端：`192.168.137.100`，UDP/5004
- 工具：`tools/bench.sh`、`tools/telemetry.py`、`tools/summarize_phase9.py`

## 2. 验收方法

- 单元测试/纯逻辑测试在宿主机与ELF2执行，最终17/17通过。
- 视觉 smoke（3s）：固定 `preprocess=rga queue=latest io=zero-copy headless`，
  验证 81 帧 0 失败、E2E P95 ≈ 60 ms。
- 多模态（15s）：在视觉 smoke 基础上开启 ALSA capture + VAD + ASR + persistent
  TTS，验证 441 帧 0 失败、half-duplex 抑制、self-ASR = 0。
- 最终集成（15s）：在多模态基础上叠加 `--record /tmp/*.h264 --stream <PC>:<PORT>`，
  验证 H.264 ffprobe 解析、UDP RTP 序列完整、`PROFILE_RESTORE_PASS=1`。
- 任何阶段数据必须能由对应`logs/phaseN`原始记录或`reports/phaseN`重新生成。
  没有原始日志的二次解读只能作为备注，不能作为 `FINAL_PASS` 证据。

## 3. 各阶段关键结果

| Phase | 关注指标 | 结果 | 证据 |
|-------|----------|------|------|
| Phase 1 | letterbox 数学 + Latest Frame 并发 | 宿主机/ELF2 测试全过 | `logs/phase1/` |
| Phase 2 | zero-copy parity (3 tensor) | copy vs zero-copy 字节级一致 | `logs/phase2/` |
| Phase 3 | 三 worker 真实负载 + worker 排空 | best_worker_count=1；三核聚合 FPS 27.978/28.048/28.045 | `logs/phase3/` |
| Phase 4 | SiLU vs ReLU 量化收益 | ReLU inference P50 ↓31.6%，但 class multiset Jaccard=0.508 ⇒ KEEP_RELU_AS_EXPERIMENT | `logs/phase4/` |
| Phase 5 | balanced sysfs profile | Inference P95 ↓14.670%、E2E P95 ↓7.752%、Frame Age P95 ↓17.106% | `logs/phase5/` |
| Phase 6 | MIC + VAD + ASR + TTS | 241,152 样本 0 错误；ASR RTF P95 0.091；首音频 0.703–1.151 ms | `logs/phase6/` |
| Phase 7 | SceneState + DANGER 抢占 | DANGER→首音频 30.406 ms；自激 0 | `logs/phase7/` |
| Phase 8 | MPP H.264 + PC RTP | 441 段 H.264；30.016 fps；PC 3,360 包 + SPS/PPS/IDR | `logs/phase8/` |
| Phase 9 | 最终集成 | FINAL_PASS：Vision/Inference P95 ~60 ms；Media 30.017 fps；PROFILE_RESTORE PASS | `logs/phase9/`, `docs/PHASE9_NOTES.md` |
| Phase 11 | 异构双摄 | PHASE11_PASS；FRONT P95 +1.825%；三核负载均衡 | `logs/phase11/` |
| Phase 12 | FPS×NPU核心矩阵 | 15 case + 6边界复测；给出1/2/3核适用区间 | `logs/phase12/` |

## 4. Phase 11 ELF2结果

| Case | FRONT samples | NEAR samples | FRONT E2E P95 | FRONT Frame Age P95 |
|---|---:|---:|---:|---:|
| SINGLE_FINAL (1 worker) | 140 | 0 | 60.682 ms | 27.433 ms |
| DUAL_CAPTURE (1 worker) | 141 | 0（采集141） | 60.689 ms | 27.499 ms |
| DUAL_AI_FUSION (3 worker) | 141 | 142 | 61.790 ms | 28.617 ms |
| FALLBACK (1 worker) | 141 | 0 | 60.588 ms | 27.423 ms |

双路 AI 的 FRONT E2E P95 相对单摄回退 1.825%。同步 matched=138，delta P95=30.265 ms；
三核重复实验和资源代价见 `logs/phase11/npu_3core_balance_analysis.md`。

## 5. Phase 12矩阵结论

| 输入负载 | 推荐worker | 主要证据 |
|---|---:|---|
| 5/5 | 1或2 | 1核吞吐足够；2核消除成对到帧的P95等待 |
| 15/15 | 2 | 1核queue P95约20–25 ms，2核约0.1 ms |
| 30/5 | 2 | 1核尾延迟明显，第三核无实质收益 |
| 30/15 | 2 | 1核覆盖23–37帧，2核零覆盖 |
| 30/30 | 3 | 2核吞吐足够；3核稳定降低高负载Frame Age P95 |

详见`logs/phase12/matrix_results.md`和`logs/phase12/phase12_analysis.md`。

## 6. Phase 9 三轮ELF2关键指标

| 指标 | 视觉 smoke (3s) | 多模态 (15s) | 最终集成 (15s) |
|------|-----------------|--------------|----------------|
| 处理帧数 | 81 | 441 | 441 |
| 失败帧数 | 0 | 0 | 0 |
| Inference P95 (ms) | ~26 | ~26 | ~26 |
| E2E P95 (ms) | ~60 | ~60 | ~60 |
| Frame Age P95 (ms) | ~27 | ~27 | ~27 |
| Audio captured samples | — | 241,152 | 241,152 |
| Audio overrun / errors | — | 0 / 0 | 0 / 0 |
| Half-duplex suppressed | — | 233 | 353 |
| Self-ASR false triggers | — | 0 | 0 |
| DANGER events emitted | 2 | 2 | 3 |
| Media encoded frames | — | — | 441 |
| Media encode FPS | — | — | 30.017 |
| Media bitrate (bps) | — | — | 1,984,500 |
| Profile restore exit | — | — | 0 (PASS) |

## 7. 复现命令

```bash
# 中文说明：宿主机纯逻辑测试。
cmake -S . -B build-host -DBUILD_RUNTIME=OFF -DBUILD_TESTING=ON
cmake --build build-host -j4
ctest --test-dir build-host --output-on-failure

# 中文说明：ELF2 板端 Phase 9 最终集成 15 s benchmark。
cmake -S . -B build-phase9 -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DBUILD_RUNTIME=ON -DBUILD_TESTING=ON -DBUILD_AUDIO_RUNTIME=ON \
  -DSHERPA_ONNX_ROOT=/home/elf/rk3588_blind_deps/phase6/sherpa-onnx-v1.12.23-linux-aarch64-shared-cpu
cmake --build build-phase9 -j4
ctest --test-dir build-phase9 --output-on-failure

sudo ./tools/bench.sh --phase 9 --duration 15 \
  --binary ./build-phase9/yolov5_phase9 \
  --stream-target 192.168.137.100:5004

# 中文说明：解析最终报告。
python3 tools/summarize_phase9.py \
  --raw reports/phase9_raw.log \
  --telemetry reports/phase9_telemetry.csv \
  --csv reports/phase9_metrics.csv \
  --summary reports/phase9_summary.txt

# 中文说明：Phase11 三组性能 case 与 USB 缺失降级 smoke。
./tools/bench.sh --phase 11 --duration 15 \
  --binary ./build-phase11/yolov5_phase11

# 中文说明：Phase12 15-case FPS×核心数矩阵。
sudo -v
PHASE12_DURATION=6 ./scripts/phase12_npu_matrix.sh
```

## 8. 不可作为证据的结论

- 宿主机 GPU/模拟器结果不计入 Vision E2E。
- 上游参考工程的任何性能数字必须显式排除。
- `worker_drained=0` 或 `inference_failures>0` 的轮次不计入 FINAL_PASS。
- 没有 `reports/phaseN_*` 三件套（raw/telemetry/metrics）的单一数字不予采纳。

## 9. 后续可改进项（非交付门）

- 30 分钟以上媒体稳定性和掉电文件尾部。
- ONNX Runtime 内部线程与 A76 的 affinity 单变量 A/B。
- 真实道路 DANGER ROI 实景证据（当前使用合成 bbox）。
- eSpeak-ng GPL 合规审查与对外分发方案。
- AEC / tracker / 双耳声学定位。
