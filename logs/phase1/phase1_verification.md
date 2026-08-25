# Phase 1 Verification — 2026-08-25

## Verified Environment

- ELF2 / RK3588，Ubuntu 22.04，Linux 5.10.209，aarch64
- OV13855：`/dev/video11`，NV12 640×480@30 FPS
- OpenCV 4.5.4，librga 2.1.0（API 1.10.0_[8]），RGA driver 1.3.3
- 三个 RKNN context 分别绑定 NPU core 0/1/2

## Fresh Verification

```text
cmake --build build -j4
→ exit 0，yolov5_phase1 / rga_preprocess_smoke 均构建成功

ctest --test-dir build --output-on-failure
→ 1/1 passed

./build/rga_preprocess_smoke
→ 8 次 NV12→RGB letterbox 通过，与 OpenCV 最大像素差满足阈值

RGA + Latest + headless，duration=3
→ captured=81 submitted=81 processed=81 inference_failures=0，exit 0

DISPLAY=:0 + --display，duration=3
→ captured=80 processed=80 inference_failures=0，exit 0

--help / 非法 --preprocess / 非法 --camera
→ exit 0 / 1 / 1，错误发生在硬件初始化前并有中文诊断

宿主机 ASan+UBSan 单元测试（LeakSanitizer 因 ptrace 环境限制关闭）
→ passed，无 AddressSanitizer/UBSan 报告
```

RGA 与 OpenCV 快照分别保存在 `phase1_rga_snapshot.jpg` 和
`phase1_opencv_snapshot.jpg`。两者颜色与宽高比正常，稳定检测到桌面同一区域的
`knife`，bbox 位置和尺寸接近；其他低置信度类别随现场人员移动而变化。

## Three-run A/B

每轮均为 `./tools/bench.sh --phase 1 --duration 15`，A=OpenCV+FIFO，
B=RGA+Latest Frame。

| 指标 | A 三轮中位值 | B 三轮中位值 | 结论 |
|---|---:|---:|---|
| camera/output FPS | 28.471 | 28.566 | 持平 |
| CPU mean | 6.860% | 3.663% | B 下降约 46.6% |
| preprocess P50 | 0.757 ms | 1.937 ms | B 增加约 155.9% |
| queue wait P95 | 0.078 ms | 0.067 ms | B 略低 |
| end-to-end P95 | 63.403 ms | 63.670 ms | B 增加约 0.4% |
| Frame Age P95 | 31.105 ms | 32.699 ms | B 增加约 5.1% |
| max queued | 0 | 0 | 无积压 |
| inference failures | 0 | 0 | 通过 |

单轮结果为 1 次 PASS、2 次 WARN。RGA 的 CPU 收益可重复，但局部耗时和 Frame Age
没有满足稳定不增的严格条件，因此综合结论为：

```text
Phase 1 = WARN / FUNCTION_PASS
PERF_PASS = 否
```

Phase 1 保留 OpenCV/RGA 双后端，可继续 Phase 2；下一步通过 persistent DMA/RKNN
输入内存减少每帧 import/submit 和复制开销，不把未实现的收益写成当前结论。

## Review Notes / Remaining

- `main_thread_camera.cpp` 仍继承 Phase 0 的距离估算、音频、录像和展示职责，文件较大；
  Phase 1 已把 letterbox、RGA 与 Latest Frame 分离，但未扩大范围重构既有业务。
- 当前 30 FPS + 三 NPU worker 没有形成过载，真实 benchmark 的 overwritten 为 0；
  单槽覆盖/停止唤醒契约由单元测试验证，队列水位在所有板端运行中不超过 1。
- 音频设备在修改前基线即被其他进程占用；Phase 1 benchmark 显式关闭音频，本阶段
  不把该既有问题计作视觉链路失败。
