# Phase2 Verification — 2026-08-25

## Verified Environment

- ELF2 / RK3588，Ubuntu 22.04，Linux 5.10.209，aarch64
- OV13855：`/dev/video11`，NV12 640×480@30 FPS
- OpenCV 4.5.4，librga API 1.10.0_[8] / driver 1.3.3
- RKNN API 1.5.1b22 / driver 0.9.6，三个 worker 分别绑定 NPU core 0/1/2

## Fresh Functional Verification

```text
宿主机 BUILD_RUNTIME=OFF：ctest 2/2 passed
ELF2 BUILD_RUNTIME=ON：完整构建成功，ctest 2/2 passed
rga_preprocess_smoke：8 次通过
zero_copy_parity_smoke：3 个输出 tensor 全字节一致
最终缓存所有权路径 parity：连续 10/10 次通过
--help：exit 0
--io bad：exit 1，硬件初始化前给出中文诊断
--io zero-copy --preprocess opencv：exit 1，拒绝非法组合
真实 zero-copy 核心路径：80/80 帧完成，preprocess/inference failures=0
```

固定帧 parity 同时核对输出 tensor 数量、维度、元素数、字节数、类型、layout 和全部
int8 数据。由于输入固定，它比连续两次摄像头快照更能隔离 DMA/cache correctness。

## Three-run A/B

A=`RGA + Latest Frame + copy`，B=`RGA + Latest Frame + zero-copy`；每轮总时长约
15 秒，唯一主要变量为 RKNN I/O 路径。

| 指标 | A 三轮中位值 | B 三轮中位值 | 变化 |
|---|---:|---:|---:|
| camera/output FPS | 28.563 | 28.563 | 持平 |
| system CPU mean | 3.573% | 2.980% | -16.6% |
| copied bytes/frame P50 | 1,228,800 B | 460,800 B | -62.5% |
| preprocess+submit P50 | 2.337 ms | 1.207 ms | -48.4% |
| preprocess+submit P95 | 2.640 ms | 1.259 ms | -52.3% |
| queue wait P95 | 0.067 ms | 0.068 ms | 基本持平 |
| inference P95 | 29.046 ms | 28.432 ms | -2.1% |
| Frame Age P95 | 32.432 ms | 30.493 ms | -6.0% |
| end-to-end P95 | 63.358 ms | 63.731 ms | +0.6% |
| RSS stable span（每轮后半程） | 0 KiB | 0 KiB（最差 264 KiB） | 无持续增长 |

三轮每组均完成 200 或 201 帧；退出码均为 0，preprocess/inference failures 均为 0，
Latest Frame 最大水位不超过 1。三轮自动判定全部为 `PASS`。

## Decision

```text
Phase2 = PERF_PASS
```

性能收益由 copied bytes、preprocess+submit、CPU 和 Frame Age 多项重复数据支持。
E2E P95 小幅增加 0.6%，因此不宣称 E2E 改善；Phase2 的 PASS 依据计划允许的 CPU
稳定收益。zero-copy RSS 的绝对采样值随 RKNN lazy allocation 时点变化，但每轮后半程
没有增长，满足“RSS 不持续增长”。

## Remaining Limits

- 当前是 RKNN input zero-copy，不是 camera capture zero-copy；异步队列仍复制 NV12。
- output 保留安全 copy，等待未来用 native output attr/stride 独立验证后再决定。
- 不在 Phase2 混入 NPU 多核策略、governor 或 DDR 调频；这些属于后续 Phase。
