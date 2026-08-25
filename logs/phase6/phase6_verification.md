# Phase 6 验证报告

## 结论

Phase 6 判定为 **FUNCTION_PASS**：离线 MIC→VAD→SenseVoice、固定命令结构、长期 TTS
播放和视觉并发均在 ELF2 实机验证通过。它不是 ASR 精度或长期稳定性交付结论。

## 构建与测试

```bash
# 宿主机纯逻辑：9/9 passed
cmake -S . -B build-phase6-host -DBUILD_RUNTIME=OFF -DBUILD_TESTING=ON
cmake --build build-phase6-host -j4
ctest --test-dir build-phase6-host --output-on-failure

# ELF2 ARM64：9/9 passed
cmake -S . -B build-phase6 -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DBUILD_RUNTIME=ON -DBUILD_TESTING=ON -DBUILD_AUDIO_RUNTIME=ON \
  -DSHERPA_ONNX_ROOT=/home/elf/rk3588_blind_deps/phase6/sherpa-onnx-v1.12.23-linux-aarch64-shared-cpu
cmake --build build-phase6 -j4
ctest --test-dir build-phase6 --output-on-failure
```

缺少 VAD/ASR/tokens 时 CLI 退出 1；动态库全部从固定 ARM64 runtime 前缀解析，没有
`not found`。

## 三轮重复与最终 fresh run

| 运行 | Inference P95 | E2E P95 | Frame Age P95 | ASR decode | RTF | 首音频 | 结果 |
|---|---:|---:|---:|---:|---:|---:|---|
| run1 | 26.182 ms | 60.987 ms | 27.723 ms | 192.305 ms | 0.071 | 0.727 ms | PASS |
| run2 | 26.113 ms | 60.946 ms | 27.637 ms | 117.131 ms | 0.104 | 1.151 ms | PASS |
| run3 | 26.160 ms | 60.864 ms | 27.538 ms | 119.288 ms | 0.116 | 0.736 ms | PASS |
| final | 26.107 ms | 60.729 ms | 27.418 ms | 160.413 ms P95 | 0.091 P95 | 0.703 ms | PASS |

每轮均有 440 个视觉样本、241,152 个非静音 MIC 样本；capture overrun、PCM drop、
playback underrun 均为 0；5 个预置 WAV 全部形成 VAD begin/end 和非空 ASR，命令 3/5；
telemetry 36～37 行。最终 15 秒无现场说话，因此 live VAD 为 0，不作为失败；最终最大
温度 55.461 ℃、最大 RSS 772.6 MiB。

## 视觉回归

相同二进制、同一 worker/no-affinity 环境关闭全部音频：Inference/E2E/Frame Age P95
分别为 25.858/60.583/27.306 ms。四轮音频并发的 E2E P95 为 60.729～60.987 ms，
回退约 0.24%～0.67%，没有帧率停顿、无界积压或 worker 未排空。

## 验收矩阵

| 条目 | 状态 | 证据 |
|---|---|---|
| 稳定 MIC 标识、16k/mono/S16_LE | VERIFIED | capture config 回读 |
| 非全静音、重复 open/close、无持续 overrun | VERIFIED | 四轮 overrun=0 |
| bounded PCM、ASR 不反压 capture | VERIFIED | high watermark≤4、drop=0、序号缺口保护 |
| Silero 四态 VAD | VERIFIED | SILENCE/BEGIN/SPEAKING/END 日志 |
| SenseVoice CPU 离线非空结果 | VERIFIED | provider=cpu、RTF<1、无云依赖 |
| 固定 3～5 条命令大部分归类 | VERIFIED | 预置 WAV 3/5 |
| persistent TTS 连续播放 | VERIFIED | 三句 smoke，device 初始化一次、underrun=0 |
| 视觉持续运行不被卡住 | VERIFIED | 440 帧、E2E 回退<0.7%、worker 排空 |

## 未验证与限制

- UNVERIFIED：真人现场 5 条命令准确率；当前 3/5 结论来自可重复 eSpeak WAV。
- UNVERIFIED：30 分钟以上稳定性、7×24 小时温升、功耗与 thermal throttling。
- ASR 使用 CPU provider，遥测观察到 A76 活动，但未强制绑定 ONNX Runtime 内部线程；
  后续与 Phase5 balanced/A76 worker 的资源竞争需要新的单变量 A/B。
- 没有 AEC；扬声器回采会被 ASR 听到。自激抑制、优先级和抢占属于 Phase7。
