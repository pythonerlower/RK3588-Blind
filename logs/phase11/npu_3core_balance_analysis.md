# Phase11 三核 NPU 负载与性能结论

## 问题

原最终配置只启动 2 worker，因此 Core2 固定为 0%，NEAR 仅约 4 FPS。

## 单变量实验

双路均设为 30 FPS，交错重复三轮 2-worker/3-worker：

| 指标（三轮均值） | 2 worker | 3 worker |
|---|---:|---:|
| NPU Core0/1/2 平均负载 | 52.8/54.7/0.4% | 34.9/36.2/35.3% |
| FRONT Frame Age P95 | 29.648 ms | 28.643 ms |
| NEAR queue wait P95 | 8.938 ms | 0.110 ms |
| NEAR Frame Age P95 | 37.969 ms | 29.695 ms |
| CPU 平均 | 10.41% | 10.68% |
| RSS 最大值 | 130.5 MB | 172.0 MB |

3 worker 每轮任务数约 155/155/155，零覆盖、零 starvation、零推理失败。

## 结论

采用 `3 worker + FRONT 30 + NEAR 30`。第三核不仅负载均衡，还使 NEAR Frame Age P95
稳定改善约 21.8%，FRONT 也略有改善；代价是约 41 MB RSS。最终统一 benchmark：
FRONT/NEAR 约 28.0/28.2 FPS，FRONT E2E P95 相对单摄回退 1.825%，`PHASE11_PASS=1`。
