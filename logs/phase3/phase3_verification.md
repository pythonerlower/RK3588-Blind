# Phase3 Verification — 2026-08-25

## Verified Environment

- ELF2 / RK3588，Ubuntu 22.04，Linux 5.10.209，aarch64
- OV13855：`/dev/video11`，NV12 640×480@30 FPS
- OpenCV 4.5.4，RKNN API 1.5.1b22 / driver 0.9.6
- 固定路径：RGA + zero-copy + Latest Frame + YOLOv5s RKNN

## Functional Verification

```text
宿主机 BUILD_RUNTIME=OFF：ctest 4/4 passed
ELF2 BUILD_RUNTIME=ON：完整构建成功，ctest 4/4 passed
--help：exit 0
num_threads=4：exit 1，硬件初始化前拒绝
默认运行（未指定 num_threads）：workers=1，140/140 帧完成，exit 0
默认 smoke：core_mask_bound=1，pending=0，preprocess/inference failures=0
最终 1/2/3 worker：各 case exit 0，Latest Frame 最大水位不超过 1
FIFO availability-aware smoke：140/140 帧，47/47/46，workers_drained=1，exit 0
```

W3 最终任务分布为 47/47/46；debugfs 最大负载 Core0/Core1/Core2 分别为
24%/24%/22%，证明三个固定 context 都产生了真实硬件负载，而不只是 API 返回成功。

## Three-run Benchmark

每轮总时长约 15 秒，每个 worker 配置约 5 秒。下表取三轮中位值；唯一主要变量是
worker/context 数。

| worker | 聚合 FPS | inference P95 | E2E P95 | 任务分布 |
|---:|---:|---:|---:|---|
| 1 | 27.978 | 25.768 ms | 60.784 ms | 140~141 |
| 2 | 28.048 | 28.441 ms | 63.623 ms | 70/70 或 71/70 |
| 3 | 28.045 | 28.499 ms | 63.679 ms | 47/47/47 |

2 worker 相对 1 worker 的聚合吞吐仅增加约 0.25%，处于 2% 等价区间；1 worker 的
inference P95 比 2 worker 低约 9.4%，E2E P95 低约 4.5%。三轮汇总均为 `PASS`，
均选择 `best_worker_count=1`。

## Fresh Final Benchmark

当前最终代码在默认值和真实绑定状态输出修改后重新验证：

```text
W1: 27.943 FPS, inference P95 25.784 ms, E2E P95 60.758 ms
W2: 28.060 FPS, inference P95 28.450 ms, E2E P95 63.631 ms
W3: 27.965 FPS, inference P95 28.548 ms, E2E P95 63.723 ms
best_worker_count=1
RESULT=PASS
```

## Decision

```text
Phase3 = PERF_PASS
default_worker_count = 1
```

Phase3 的“收益”不是强行开启三核，而是通过可重复数据删除不合理默认值：在本单摄像头
实时负载下保持相同吞吐，同时降低尾延迟和 context 开销。三核模式仍保留用于更高输入
吞吐或后续独立实验。

## Remaining Limits

- 当前结论只适用于此摄像头、模型、Runtime/BSP 与未锁频环境，不外推到离线高 FPS。
- debugfs 负载需要 root；不使用 `--telemetry-sudo` 时汇总会明确 WARN/UNVERIFIED。
- `rknn_dup_context` 可能降低多 context RSS，但会改变模型内存所有权，未混入本 Phase。
