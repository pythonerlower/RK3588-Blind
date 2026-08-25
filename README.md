# RK3588 Blind — Phase 1

本目录是在 `reference/threadcamera_end/` 可运行基线之上实现的 Phase 1：

```text
OV13855 NV12 → RGA resize/颜色转换 → RGB letterbox → RKNN
                         ↓
                 Latest Frame 单槽
```

主要行为：

- `--preprocess opencv|rga`：保留 A/B 双后端；RGA 路径直接接收 NV12。
- `--queue fifo|latest`：FIFO 用于基线比较；Latest Frame 始终覆盖未处理旧帧。
- `--headless|--display`：benchmark 默认完全移除 GUI 关键路径。
- 每帧输出 `capture/preprocess/queue/inference/postprocess/e2e/frame_age` 指标。
- bbox 使用同一帧的 `scale/padding` 逆映射，消除 640×480 拉伸。

## 项目程序文件结构

```text
RK3588_blind/
├── CMakeLists.txt                 # 宿主机纯逻辑测试与 ELF2 板端程序的统一构建入口
├── src/
│   ├── main_thread_camera.cpp     # CLI、摄像头、推理回调、显示/音频/录像编排
│   ├── yolov5threadpool.*         # RKNN 三 worker 与 FIFO/Latest 双调度策略
│   └── video/
│       ├── letterbox.*            # 与硬件无关的 letterbox 参数和 bbox 逆映射
│       ├── latest_frame.h         # 容量 1、覆盖旧帧、可停止唤醒的 mailbox
│       └── rga_preprocess.*       # OpenCV/RGA 双后端；NV12→RGB ROI 写入
├── tests/
│   ├── phase1_unit_tests.cpp      # letterbox 边界与 Latest Frame 并发契约测试
│   └── rga_preprocess_smoke.cpp   # 合成 NV12 的板端 RGA/OpenCV 一致性检查
├── tools/
│   ├── bench.sh                   # Phase 1 A/B 自动运行入口
│   ├── telemetry.py               # CPU/NPU/频率/RSS/温度只读采集
│   └── summarize_phase1.py        # P50/P95、FPS 与 PASS/WARN/FAIL 汇总
├── reports/                       # benchmark 生成物（不纳入 Git）
├── logs/                          # 开发、调试和板端验证记录
├── docs/                          # 项目状态、开源采用说明和硬件手册
├── plan/                          # 分 Phase 目标与验收标准
├── rules/                         # 开发、测试、审查、验证和交付规则
├── reference/                     # Phase 0 可恢复基线与参考资料（保持只读）
└── test_scripts/                  # 既有 VNC/摄像头辅助验证步骤
```

职责边界：`video/` 不访问 RKNN；线程池不操作摄像头或 GUI；主程序只负责把
采集、预处理、调度和输出串成运行链路。Phase 1 继续链接 `reference/` 内已有
YOLOv5 模型/后处理实现，没有复制第二套模型逻辑。

## ELF2 依赖

已探测的目标环境：Ubuntu 22.04 aarch64、OpenCV 4.5.4、librga 2.1.0、
RKNN Runtime（项目基线自带），摄像头 `/dev/video11`。

```bash
# 中文说明：在项目根目录配置、编译并执行纯逻辑测试。
cmake -S . -B build -DBUILD_RUNTIME=ON -DBUILD_TESTING=ON
cmake --build build -j4
ctest --test-dir build --output-on-failure
```

## 运行

```bash
# 中文说明：生产低时延路径，默认 RGA + Latest Frame；关闭辅助输出便于观察主链路。
./build/yolov5_phase1 \
  /home/elf/threadcamera_end/weight/rk3588/yolov5s.rknn 3 \
  --preprocess rga --queue latest \
  --headless --no-audio --no-video-output

# 中文说明：Debug 显示路径，ESC 可退出。
DISPLAY=:0 ./build/yolov5_phase1 \
  /home/elf/threadcamera_end/weight/rk3588/yolov5s.rknn 3 \
  --preprocess rga --queue latest --display --no-audio --no-video-output

# 中文说明：headless 下保存首帧带框图，验证颜色、比例和 bbox 映射。
./build/yolov5_phase1 \
  /home/elf/threadcamera_end/weight/rk3588/yolov5s.rknn 3 \
  --preprocess rga --queue latest --headless \
  --no-audio --no-video-output --snapshot logs/phase1/phase1_rga_snapshot.jpg --duration 3
```

## Phase 1 Benchmark

```bash
# 中文说明：约 15 秒内依次执行 OpenCV+FIFO 与 RGA+Latest Frame。
./tools/bench.sh --phase 1 --duration 15
```

输出：

```text
reports/phase1_summary.txt
reports/phase1_metrics.csv
reports/phase1_raw.log
reports/phase1_telemetry.csv
```

`PASS` 表示 RGA 耗时或 CPU 占用有收益，并且 Latest Frame 的 P95 Frame Age
未恶化；功能正确但收益不明确时为 `WARN`；运行失败、无指标或队列水位超过 1
时为 `FAIL`。

当前 ELF2 三轮重复结果的综合判定为 **WARN / FUNCTION_PASS**：RGA 系统 CPU
中位数从 6.860% 降至 3.663%，但 RGA 每帧 import/submit 使预处理 P50 从
0.757 ms 增至 1.937 ms，Frame Age P95 从 31.105 ms 增至 32.699 ms。完整证据见
`logs/phase1/phase1_verification.md`；persistent DMA/RKNN 输入内存属于 Phase 2，不在
Phase 1 提前实现。

宿主机没有 OpenCV/RGA 时仍可执行纯逻辑测试：

```bash
# 中文说明：只验证 letterbox 数学和 Latest Frame 并发契约。
cmake -S . -B build-host -DBUILD_RUNTIME=OFF -DBUILD_TESTING=ON
cmake --build build-host -j4
ctest --test-dir build-host --output-on-failure
```
