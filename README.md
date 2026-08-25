# RK3588 Blind — Phase 5

本目录在 Phase4 基线上完成 CPU topology、A76 affinity、CPU/NPU/DMC governor、
CPUIdle 与 iowait boost 的 ELF2 单变量实验；生产模型仍使用已验证的 SiLU baseline。

```text
OV13855 NV12 → Latest Frame → 最先空闲的 worker
                                  ↓
                      worker 专属 RGA + RKNN DMA
                                  ↓
                     context0/1/2 → NPU Core0/1/2
```

主要行为：

- `--preprocess opencv|rga`：保留 A/B 双后端；RGA 路径直接接收 NV12。
- `--io copy|zero-copy`：保留 Phase1 copy 基线；Phase2 默认 zero-copy。
- `--queue fifo|latest`：FIFO 用于基线比较；Latest Frame 始终覆盖未处理旧帧。
- `--headless|--display`：benchmark 默认完全移除 GUI 关键路径。
- 每帧输出 `preprocess_submit/input_copy/copied_bytes` 及原有全链路指标。
- 每帧输出实际 `worker_id/core_id`；结束时输出各 worker 任务数、pending 和平均推理。
- 固定核绑定失败即终止初始化；不允许降级 AUTO 后生成伪三核 benchmark。
- FIFO 使用最短 pending worker 优先；Latest 使用共享单槽，由空闲 worker 直接领取。
- ELF2 三轮实测默认选择 1 worker；CLI 仍允许显式运行 1/2/3 worker。
- bbox 使用同一帧的 `scale/padding` 逆映射，消除 640×480 拉伸。
- worker 默认不绑核；`--worker-cpus` 只接受显式、无重复的 CPU ID，并回读确认。
- `perf_profile.sh` 自动发现当前 BSP 节点、原子保存 stock、严格回读并支持恢复。
- ELF2 三轮实测 balanced 仅保留 A76 affinity 与 220 μs CPUIdle state1 调整。

## 项目程序文件结构

```text
RK3588_blind/
├── CMakeLists.txt                 # 宿主机纯逻辑测试与 ELF2 板端程序的统一构建入口
├── src/
│   ├── main_thread_camera.cpp     # CLI、摄像头、推理回调、显示/音频/录像编排
│   ├── yolov5model.*              # 本地 RKNN context、copy/zero-copy 输入与安全 output 生命周期
│   ├── yolov5threadpool.*         # RKNN 三 worker 与 FIFO/Latest 双调度策略
│   ├── runtime/
│   │   ├── cpu_affinity.*         # 显式 CPU 列表契约；默认不猜测核类型
│   │   ├── io_mode.*              # copy/zero-copy CLI 稳定枚举
│   │   ├── rknn_io_buffer.*       # RKNN DMA + RGA handle 的 RAII 与缓存所有权边界
│   │   └── worker_scheduler.*     # 队列策略与最短 pending worker 选择
│   └── video/
│       ├── letterbox.*            # 与硬件无关的 letterbox 参数和 bbox 逆映射
│       ├── latest_frame.h         # 容量 1、覆盖旧帧、可停止唤醒的 mailbox
│       └── rga_preprocess.*       # OpenCV/RGA 双后端；NV12→RGB ROI 写入
├── tests/
│   ├── phase1_unit_tests.cpp      # letterbox 边界与 Latest Frame 并发契约测试
│   ├── phase2_unit_tests.cpp      # I/O 模式解析与非法输入契约
│   ├── phase3_unit_tests.cpp      # availability 调度与队列策略契约
│   ├── test_summarize_phase3.py   # 三核证据和默认 worker 选择回归
│   ├── rga_preprocess_smoke.cpp   # 合成 NV12 的板端 RGA/OpenCV 一致性检查
│   └── zero_copy_parity_smoke.cpp # 固定帧逐 tensor 比较 copy/zero-copy 输出
├── tools/
│   ├── bench.sh                   # Phase1~5 统一 benchmark 与 Phase5 自动回滚
│   ├── telemetry.py               # CPU/NPU/频率/RSS/温度只读采集
│   └── summarize_phase*.py        # P50/P95、三核负载与 PASS/WARN/FAIL 汇总
├── reports/                       # benchmark 生成物（不纳入 Git）
├── scripts/
│   ├── perf_profile.sh            # stock/balanced/benchmark 与单变量 sysfs profile
│   ├── phase5_probe.sh            # 只读 topology/BSP 节点探测
│   └── rk3588-blind-perf.service  # 可选 systemd oneshot 模板（默认不安装）
├── logs/                          # 开发、调试和板端验证记录
├── docs/                          # 项目状态、开源采用说明和硬件手册
├── plan/                          # 分 Phase 目标与验收标准
├── rules/                         # 开发、测试、审查、验证和交付规则
├── reference/                     # Phase 0 可恢复基线与参考资料（保持只读）
└── test_scripts/                  # 既有 VNC/摄像头辅助验证步骤
```

职责边界：`video/` 不访问 RKNN；`runtime/` 只拥有 DMA/RGA 资源，不访问摄像头；
每个 worker 独占一个 context 和输入 buffer；主程序只做编排。后处理继续链接
`reference/` 的基线实现，Phase2 本地模型层替换了其不安全的逐帧输入提交逻辑。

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
./build/yolov5_phase3 \
  /home/elf/threadcamera_end/weight/rk3588/yolov5s.rknn \
  --preprocess rga --io zero-copy --queue latest \
  --headless --no-audio --no-video-output

# 中文说明：Debug 显示路径，ESC 可退出。
DISPLAY=:0 ./build/yolov5_phase3 \
  /home/elf/threadcamera_end/weight/rk3588/yolov5s.rknn \
  --preprocess rga --io zero-copy --queue latest --display --no-audio --no-video-output

# 中文说明：headless 下保存首帧带框图，验证颜色、比例和 bbox 映射。
./build/yolov5_phase3 \
  /home/elf/threadcamera_end/weight/rk3588/yolov5s.rknn \
  --preprocess rga --io zero-copy --queue latest --headless \
  --no-audio --no-video-output --snapshot logs/phase2/phase2_zero_copy_snapshot.jpg --duration 3

# 中文说明：固定合成帧逐字节比较 copy/zero-copy 的 3 个输出 tensor。
./build/zero_copy_parity_smoke \
  /home/elf/threadcamera_end/weight/rk3588/yolov5s.rknn
```

## Phase 4 Benchmark

```bash
# 中文说明：固定同一视频的前 20 帧，正常计时和 operator profile 分开运行。
sudo ./tools/bench.sh --phase 4 --duration 15 \
  --binary ./build-phase4/phase4_model_probe --telemetry-sudo
```

最终 ELF2 三轮结果：ReLU inference P50 改善 31.57%~31.76%，但固定样例
class multiset Jaccard 仅 0.508，故决策为 `KEEP_RELU_AS_EXPERIMENT`。不能据此声称
精度无损。完整证据见 `logs/phase4/phase4_verification.md`。

## Phase 5 Benchmark 与 balanced 运行

```bash
# 中文说明：最终对比 stock、balanced、benchmark；退出时无条件恢复本轮 stock 快照。
sudo ./tools/bench.sh --phase 5 --duration 45 \
  --binary ./build-phase5/yolov5_phase5 \
  --phase5-cases stock,balanced,benchmark

# 中文说明：产品运行前应用已验证的 balanced sysfs 部分，并动态取得性能核列表。
sudo ./scripts/perf_profile.sh balanced
performance_cpus="$(./scripts/perf_profile.sh print-performance-cpus)"
./build-phase5/yolov5_phase5 \
  /home/elf/threadcamera_end/weight/rk3588/yolov5s.rknn 1 \
  --preprocess rga --io zero-copy --queue latest \
  --worker-cpus "$performance_cpus" --headless --no-audio --no-video-output

# 中文说明：程序停止后恢复启动前实际状态，不写死其他板卡的 governor/频率。
sudo ./scripts/perf_profile.sh stock
```

最终 ELF2 数据：balanced 相比 stock 的 Inference P95 改善 14.670%，E2E P95 改善
7.752%，Frame Age P95 改善 17.106%，最大温升 1.846 ℃。benchmark 仅额外改善约
0.04 个百分点，因此全 CPU/NPU/DDR 锁频不进入默认配置。完整证据见
`logs/phase5/phase5_verification.md`。

## Phase 3 Benchmark（保留回归入口）

```bash
# 中文说明：debugfs 负载需要 root；交互终端先缓存 sudo 凭据。
sudo -v

# 中文说明：约 15 秒内固定其他变量，依次执行 1/2/3 worker。
./tools/bench.sh --phase 3 --duration 15 \
  --binary ./build/yolov5_phase3 --telemetry-sudo
```

输出：

```text
reports/phase3_summary.txt
reports/phase3_metrics.csv
reports/phase3_raw.log
reports/phase3_telemetry.csv
```

`PASS` 要求固定 worker/core 映射、每个启用核心观测到真实 NPU 负载、无预处理/推理
失败、worker 全部执行且退出时 pending 为 0、Latest Frame 水位不超过 1。负载权限不足
时明确为 `WARN/UNVERIFIED`，不能仅凭 core-mask API success 宣称三核生效。

当前 ELF2 三轮重复结果综合判定为 **PERF_PASS**，三轮均选择
`best_worker_count=1`：1/2/3 worker 聚合 FPS 中位值分别为 27.978/28.048/28.045，
吞吐等价；1 worker inference P95 为 25.768 ms，比 2 worker 低约 9.4%，E2E P95
低约 4.5%。三核模式仍保留，W3 的三个核心均有真实非零负载。完整证据见
`logs/phase3/phase3_verification.md`。

宿主机没有 OpenCV/RGA 时仍可执行纯逻辑测试：

```bash
# 中文说明：只验证 letterbox 数学和 Latest Frame 并发契约。
cmake -S . -B build-host -DBUILD_RUNTIME=OFF -DBUILD_TESTING=ON
cmake --build build-host -j4
ctest --test-dir build-host --output-on-failure
```
