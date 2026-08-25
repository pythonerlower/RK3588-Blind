# Phase 1 Development Log

## 2026-08-25：基线与 Phase 1 实现

- ELF2 基线构建成功；OV13855 为 640×480@30 FPS，三 NPU core 均成功绑定。
- 修改前约 5 秒观测：实时 29.94 FPS，OpenCV 预处理均值约 2.02 ms，NPU 推理
  约 27 ms。
- 新增保持宽高比的 letterbox、bbox 逆映射、OpenCV/RGA 双后端、FIFO/Latest
  双队列、headless/display 开关及结构化逐帧指标。
- 宿主机 `phase1_unit_tests`：1/1 通过；ELF2 首轮完整构建通过。

## 问题：immakeBorder 导致 RGA Bad address 与 ELF2 卡死

### 现象

第一次执行 RGA 路径时，`imresize` 成功，但
`immakeBorder(top=80,bottom=80,left=0,right=0)` 返回 `Bad address`；第二帧随后
出现堆错误，ELF2 失去网络响应并需要重启。

### 调试过程

1. 确认错误首次出现在 `immakeBorder`，而不是摄像头、RKNN 或第一次 `imresize`。
2. 对照 Rockchip 官方文档：`immakeBorder` 的四个边宽均要求不小于 2；横屏
   letterbox 的 left/right 为 0，不满足接口契约。
3. 对照官方 `rga_resize_rect_demo.cpp`：常量背景可先由 CPU 线性填充，RGA 通过
   完整目标缓冲和 `dst_rect` 把缩放结果直接写入 ROI，不需要 `immakeBorder`。
4. 对照 Aerial：RGA 缓冲应显式 import、wrap，并在所有路径 release。

### 原因与修复

根因是对 `immakeBorder` 参数契约的错误假设，并且旧 BSP 的失败路径没有安全地只
返回普通错误。失败实现已删除；新实现复用官方 resize-to-rectangle 模式：

```text
CPU 常量填充目标 Mat
→ import 完整 NV12/RGB 缓冲
→ wrap handle
→ imcheck(dst_rect)
→ improcess(NV12→RGB + resize + ROI)
→ RAII release handle
```

### 闭环验证

- ELF2 重启后，内核日志显示 RGA2/RGA3 和 IOMMU 正常 probe。
- 合成 NV12 smoke 连续 8 次通过，没有再次触发 `Bad address`。
- 真实 OV13855→RGA→RKNN 运行 3 秒，81/81 帧完成、推理失败 0、正常退出。
- 根因确定为错误使用 `immakeBorder`，不是摄像头、RKNN 或 NPU core。

## 2026-08-25：重复性能验证结论

最终代码状态下三轮 A/B 均正常退出，队列最大水位均为 0。RGA 路径 CPU 占用
中位数从 6.860% 降至 3.663%，但预处理 P50 从 0.757 ms 增至 1.937 ms，
Frame Age P95 从 31.105 ms 增至 32.699 ms。

综合判定为 `WARN / FUNCTION_PASS`，不是 `PERF_PASS`。详细数据见
`phase1_verification.md`；persistent DMA/RKNN input memory 留给 Phase 2。
