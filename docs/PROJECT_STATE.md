# Project State

## Current Goal

Phase2 已完成并收口；保留 copy 基线，准备进入 Phase3 的 NPU 三核调度验证。

## Acceptance Criteria

- 每个 RKNN context 持有独立、持久的输入 DMA buffer，销毁顺序可证明。
- RGA 直接写 RKNN 输入内存，不再生成 640×640 临时 RGB vector。
- copy/zero-copy 固定帧的 tensor 数量、shape/type 与全部 int8 数据一致。
- `./tools/bench.sh --phase 2 --duration 15` 可复现 A/B、遥测和判定。
- 无 DMA/cache 错误、内存持续增长、队列越界、预处理或推理失败。
- CPU 或 E2E latency 至少一项获得可重复收益。

## Current Status

Phase2 判定为 **PERF_PASS**。三轮 A/B 均为 PASS；copy 与 zero-copy 固定帧
parity 在最终缓存所有权契约下连续 10/10 次通过。

## Completed

- 新增 `RknnInputBuffer` RAII：`rknn_create_mem → rknn_set_io_mem`，生命周期与
  worker context 一致，先释放 RGA handle / tensor memory，再销毁 context。
- 每个 worker 在领取 Latest Frame 后，以同步 RGA 直接写自己的 RKNN 输入 DMA。
- 输入 padding 在 DMA 创建时一次初始化，设备链路中禁止 CPU 再读写映射地址。
- 保留 `--io copy|zero-copy` A/B；zero-copy 与 OpenCV 的非法组合在硬件初始化前拒绝。
- 输出端保留 `rknn_outputs_get/release` 后安全复制，未在 stride/lifetime 未确认时冒险直读。
- 增加 copied bytes、input copy、preprocess+submit 和预处理失败计数。
- 宿主机测试 2/2、ELF2 测试 2/2、RGA smoke 8 次、固定帧 3 tensor parity 通过。
- 三轮 Phase2 benchmark 均退出 0，无预处理/推理失败，Latest Frame 水位不超过 1。

## Decisions

- 旧 librga 1.10 不允许同一任务混用 handle/fd，因此源与目标统一 import 为 handle。
- RGA `COLOR_FILL` 无法在此 BSP 为 RKNN 高地址 DMA 选择可用 scheduler；padding 改为
  buffer 初始化时一次写入 114，既保证正确性，也消除每帧 fill job。
- RKNN API 1.5.1 无公开 `rknn_mem_sync`；RGA 返回后直接交给 NPU，禁止中间 CPU 读回。
- zero-copy 仍需复制 460,800 B NV12，因为 OpenCV/GStreamer capture buffer 生命周期
  不能跨异步 worker；摄像头 dma-buf import 不在本 Phase 范围。

## Known Limitations

- E2E P95 三轮中位值约增加 0.6%，未宣称该指标优化。
- zero-copy RSS 绝对值受 RKNN lazy allocation/采样时刻影响，但每轮后半段无增长。
- 输出 tensor 仍复制；当前优先保证紧凑 int8 后处理的生命周期与 stride 正确性。

## Next Step

进入 Phase3：在不改变 Phase2 输入路径的前提下，验证三 context/core mask 的吞吐、
延迟和 NPU 利用率，避免把调度变量混入本阶段结论。
