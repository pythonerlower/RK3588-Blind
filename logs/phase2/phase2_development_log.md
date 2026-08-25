# Phase2 开发与调试记录 — 2026-08-25

## 目标与范围

工作模式为 `PERFORMANCE EXPERIMENT`。只改变 RKNN 输入提交路径，保留 Phase1 的
RGA、Latest Frame、后处理、音频/显示开关与 copy 基线。验收要求是固定帧 tensor
正确性、真实摄像头/NPU 链路、三轮 A/B、无内存增长和可观察错误路径。

## 实现

1. 新增 `RknnInputBuffer`，每个 worker/context 初始化时只创建一次 RKNN tensor
   memory，并在 context 销毁前释放 RGA handle 与 tensor memory。
2. `--io copy|zero-copy` 明确两条路径。copy 保持 Phase1 行为；zero-copy 把 NV12
   Latest Frame 交给 worker，由 RGA 同步写入该 worker 独占的 RKNN 输入 DMA。
3. 因 OpenCV appsink 的 Mat 生命周期不能跨异步 worker，zero-copy 仍复制一份
   640×480 NV12（460,800 B），但消除了 640×640 RGB vector（1,228,800 B）和
   `rknn_inputs_set` 内部输入复制。
4. 输出继续使用 `rknn_outputs_get/release` 后复制到紧凑 int8 vector。官方 API 未证明
   native output stride 可直接满足现有后处理，因此不牺牲生命周期正确性。
5. 增加 `input_copy_ms`、`preprocess_submit_ms`、`copied_bytes`、worker 预处理失败计数，
   并在累计 5 次硬件失败后停止采集，避免错误风暴。

## 调试过程

### 问题一：RGA 无法写 RKNN DMA

- 复现：最初 zero-copy smoke 81/81 帧在 RGA fill 失败，程序退出 1。
- 实验 A：仅跳过 fill，普通 blit 仍失败；排除“只有 fill 错误”。
- 证据：librga 打印 `only supports the use of handles only or no handles`，源为 handle、
  目标为 fd；内核随后报告高地址 DMA 映射/调度失败。
- 实验 B：目标 fd 先 `importbuffer_fd`，源和目标统一 handle；51/51 帧成功。
- 根因：ELF2 的 librga 1.10.0 不允许一次 job 混用 handle/fd 表示，且 handle import
  会让驱动选择能访问目标 DMA 的 RGA 核。
- 修复：目标 handle 在 buffer 初始化时创建并跨帧复用；所有失败路径释放资源。

### 问题二：旧 BSP 不支持对 RKNN DMA 做 COLOR_FILL

- 恢复 `imfill_t` 后 80/80 帧失败，内核为 `rga_policy: invalid function policy`。
- 64×64 常量 RGB tile 放大到 640×640 也因 10×比例无法调度；80×80 虽能运行，
  固定帧检查发现 padding 边缘有 1,804 字节差异。
- 根因：旧 RGA scheduler 对高地址目标的 fill opcode/大比例常量放大有限制；tile 缩放
  还会引入边缘采样，不适合作为精确 letterbox 常量填充。
- 修复：利用输入 buffer 持久化，在任何设备访问前只初始化一次全部字节为 114；
  后续 RGA 每帧只覆盖 ROI，padding 保持不变，也删除了每帧额外 RGA job。

### 问题三：诊断读回污染 DMA cache 所有权

- 为定位 parity 曾在 `RGA(IM_SYNC)` 与 `rknn_run` 之间从 CPU 读取 `virt_addr`。
- 该读回有时导致 ROI 2,228 字节和大量输出不同；同一程序也曾偶然完全一致。
- 根因：板端 RKNN API 1.5.1 没有公开 `rknn_mem_sync`，CPU 中途触碰映射会改变 cache
  状态，后续 Runtime 同步可能把陈旧 cache line 写回。
- 修复：删除生产/测试读回接口，设备所有权严格为 `RGA(IM_SYNC) → rknn_run`；最终
  输出 tensor parity 连续 10/10 次通过。

## 最终结论

三轮 Phase2 A/B 均为 PASS。详细指标和未改善项见 `phase2_verification.md`。
