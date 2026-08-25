# RK3588 多模态盲人道路安全系统 —— Detailed Phase Plan

> **项目定位**：基于已经在 ELF2 / RK3588 + OV13855 上稳定运行的 YOLOv5 C++ 工程，不从零重写，而是优先复用成熟开源项目的实现，完成单摄像头低时延视觉链路、RK3588 异构性能优化、音频 I/O、离线 ASR/TTS、多模态协同与道路安全事件逻辑。
>
> **Phase 0 已完成**：现有可运行工程已经完整复制到项目 `reference/` 目录，作为可回退基线。本计划不再重复 Phase 0。
>
> **适用规则**：所有 Phase 统一遵守 `rules/rk3588-project-engineering/rk3588-project-engineering-SKILL.md`。开源复用、基线保留、性能实验、实时链路隔离、异构资源预算和阶段验证等长期原则不在本计划重复展开。
>
> 本计划覆盖：RGA、DMA/Zero-Copy、NPU 三核、RKNN operator profile、fusion、SiLU/Swish、MappingEfficiency、量化、CPU/NPU governor、A76/A55 affinity、DDR/DMC、CPUIdle、iowait boost、MPP，以及最终 P50/P95/P99、资源占用和协同测试。
>
> ---
>
> # 0. 全 Phase 共用的 Benchmark 接口
>
> 从 Phase 1 开始统一提供：
>
> ```bash
> ./tools/bench.sh --phase N --duration 15
> ```
>
> 默认运行 **15 秒**，输出：
>
> ```text
> reports/
> ├── phaseN_summary.txt
> ├── phaseN_metrics.csv
> └── phaseN_raw.log
> ```
>
> 通用指标：
>
> - camera input FPS
> - output / processed FPS
> - capture P50/P95
> - preprocess P50/P95
> - queue wait P50/P95
> - inference P50/P95
> - postprocess P50/P95
> - end-to-end P50/P95
> - Frame Age P50/P95
> - dropped / overwritten frames
> - CPU per-core utilization
> - CPU frequency
> - NPU load / frequency
> - RSS
> - temperature
> - audio underrun / overrun（音频 Phase 启用后）
> - ASR latency / RTF（ASR Phase 启用后）
>
> PASS / WARN / FAIL 的通用含义及性能结论要求由项目规则定义；各 Phase 只补充自己的目标指标和阈值。
>
> ---
>
> # Phase 1：RGA 预处理 + Letterbox + Latest Frame
>
> ## 目标
>
> 先拿到最直接、最容易观察的视觉链路收益：
>
> ```text
> OpenCV CPU preprocessing
>     ↓
> RGA hardware preprocessing
>
> FIFO 历史帧
>     ↓
> Latest Frame
> ```
>
> **本 Phase 暂时不改模型，不碰 ASR，不做大规模系统调频。**
>
> ## 1.1 优先复用项目
>
> ### 主参考
>
> - `Aerial_Detection_with_RK3588`
>   - RGA resize / format conversion
>   - GStreamer/V4L2 → RGA → RKNN 的数据链路
>
> - `AlertGateway`
>   - Latest Frame
>   - bounded / droppable inference queue
>   - capture / inference 解耦
>
> - `airockchip/librga`
>   - RGA 官方 API 和 buffer/import 方式
>
> ### 辅助参考
>
> - `rk3588-npu-lab`
>   - CPU letterbox vs RGA letterbox 的 benchmark 方法
>
> ## 1.2 当前代码需要修改
>
> 重点改：
>
> - `main_thread_camera(2).cpp`
> - `CMakeLists.txt`
>
> 尽量不动：
>
> - `yolov5model.*`
> - `yolov5threadpool.*`
> - `postprocess.*`
>
> 建议新增：
>
> ```text
> src/video/
> ├── rga_preprocess.h
> ├── rga_preprocess.cpp
> ├── latest_frame.h
> └── frame_packet.h
> ```
>
> ## 1.3 具体任务
>
> ### Phase 1.1：先消除图像拉伸
>
> 当前 640×480 直接 `resize` 到模型方形输入时，会破坏宽高比。
>
> 改成：
>
> ```text
> 640×480 NV12
>   ↓
> keep-aspect resize
>   ↓
> letterbox
>   ↓
> model input
> ```
>
> 同时保存：
>
> ```cpp
> scale
> pad_x
> pad_y
> ```
>
> 后处理 bbox 必须按 letterbox 参数正确映射回原图。
>
> **优先复用** Rockchip Model Zoo / Aerial 项目的预处理和 bbox restore 逻辑，不自己重新推导一套。
>
> ### Phase 1.2：OpenCV → RGA
>
> 替换主路径：
>
> ```cpp
> cv::resize()
> cv::cvtColor()
> ```
>
> 为 RGA：
>
> ```text
> NV12
>  ↓
> RGA
>  ├── resize
>  ├── letterbox
>  └── NV12 → RGB
> ```
>
> 保留 OpenCV path：
>
> ```text
> --preprocess opencv
> --preprocess rga
> ```
>
> 用于 A/B，而不是直接删除旧实现。
>
> ### Phase 1.3：Latest Frame
>
> 当前 inference worker FIFO 不允许无限积压历史帧。
>
> 建立：
>
> ```text
> CaptureThread
>     ↓
> LatestFrameSlot
>     ↓
> available worker
> ```
>
> 新帧覆盖旧帧。
>
> 记录：
>
> ```text
> frame_id
> capture_timestamp
> inference_start_timestamp
> result_timestamp
> overwritten_count
> ```
>
> 从而直接计算：
>
> ```text
> queue wait
> Frame Age
> end-to-end latency
> ```
>
> ### Phase 1.4：Display 退出关键路径
>
> `imshow()/VNC` 仅属于 Debug。
>
> 增加：
>
> ```text
> --headless
> --display
> ```
>
> Benchmark 默认 `--headless`，避免 GUI/VNC 干扰。
>
> ## 1.4 Phase Test
>
> ```bash
> ./tools/bench.sh --phase 1 --duration 15
> ```
>
> 自动连续测试：
>
> ```text
> A: OpenCV + FIFO/current path
> B: RGA + Latest Frame
> ```
>
> 每组可各运行约 7 秒，总体约 15 秒。
>
> 检查：
>
> - 摄像头能持续出帧
> - bbox 没有明显错位
> - letterbox 前后目标类别基本一致
> - RGA 无格式错误 / 花屏
> - Latest Frame 无死锁
>
> ## 1.5 Benchmark
>
> 重点比较：
>
> ```text
> preprocess P50/P95
> CPU usage
> end-to-end P50/P95
> Frame Age P50/P95
> overwritten frame count
> camera FPS
> ```
>
> ### 自动验收建议
>
> PASS 条件：
>
> - 输出正确；
> - RGA preprocess 比 OpenCV 有稳定收益，**或** CPU 占用明显下降；
> - Latest Frame 后 Frame Age 不增加；
> - 无队列持续增长。
>
> 若 RGA 性能无收益但 correctness 正确：`WARN`，先保留双后端继续 Phase 2，不强行宣布优化成功。

## 1.6 当前验收状态（2026-08-25）

- 判定：**WARN / FUNCTION_PASS**，不是 `PERF_PASS`。
- 功能：NV12→RGA→RGB letterbox、bbox 逆映射、Latest Frame、headless 和统一
  benchmark 均已在 ELF2 验证。
- 正确性：合成 NV12 RGA smoke、真实摄像头/NPU 链路、OpenCV/RGA 快照与错误
  路径均通过；无崩溃、死锁、队列增长或推理失败。
- 三轮 A/B：RGA 系统 CPU 中位数下降约 46.6%，但 preprocess P50 增加约 1.18 ms，
  Frame Age P95 增加约 5.1%，因此不宣称稳定的端到端性能提升。
- 决策：保留双后端，按原计划把 persistent DMA/RKNN input memory 留给 Phase 2。
- 证据：`logs/phase1/phase1_verification.md` 与
  `logs/phase1/phase1_bench_run*_summary.txt`。
>
> ---
>
> # Phase 2：DMA / RKNN Zero-Copy
>
> ## 目标
>
> 消除当前：
>
> ```text
> Mat / temporary buffer
>     ↓
> std::vector<unsigned char>
>     ↓
> memcpy
>     ↓
> rknn_inputs_set
> ```
>
> 改为：
>
> ```text
> RGA
>  ↓
> persistent DMA / RKNN input memory
>  ↓
> NPU
> ```
>
> ## 2.1 优先复用项目
>
> - `Aerial_Detection_with_RK3588`
> - `AlertGateway`
> - `rknn-3588-npu-yolo-accelerate-saturated`
> - `airockchip/rknn-toolkit2`
>
> Zero-Copy API 以 **Rockchip 官方 Runtime API** 为准，第三方项目只参考调用方式。
>
> ## 2.2 当前代码需要修改
>
> - `yolov5model.cpp/.h`
> - `main_thread_camera(2).cpp`
> - Phase 1 的 `rga_preprocess.*`
>
> 建议新增：
>
> ```text
> src/runtime/
> ├── rknn_io_buffer.h
> └── rknn_io_buffer.cpp
> ```
>
> ## 2.3 具体任务
>
> ### Phase 2.1：persistent input memory
>
> 模型初始化时创建一次输入 buffer，生命周期与 RKNN context 一致。
>
> 禁止每帧：
>
> ```text
> malloc
> free
> vector copy
> ```
>
> ### Phase 2.2：RGA 直接写 input buffer
>
> Phase 1 的 RGA output 不再回到普通 CPU Mat。
>
> 目标：
>
> ```text
> V4L2 frame
>   ↓
> RGA
>   ↓
> RKNN input memory
> ```
>
> ### Phase 2.3：减少 output copy
>
> 检查：
>
> ```cpp
> outputs[i].assign(...)
> ```
>
> 是否仍是必要 copy。
>
> 若官方 API 支持安全地让后处理直接访问 output memory，则参考官方实现减少复制；否则先不为了“零拷贝”破坏生命周期正确性。
>
> ## 2.4 Phase Test
>
> ```bash
> ./tools/bench.sh --phase 2 --duration 15
> ```
>
> A/B：
>
> ```text
> copy path
> zero-copy path
> ```
>
> 检查：
>
> - 100% 输出 tensor 数量/shape 一致
> - 同一固定帧 bbox 数量和类别基本一致
> - 无 DMA sync / cache coherence 问题
> - 无内存增长
>
> ## 2.5 Benchmark
>
> 重点：
>
> ```text
> preprocess + submit latency
> CPU utilization
> E2E latency
> P95 jitter
> copied bytes/frame（能统计则记录）
> RSS
> ```
>
> PASS：
>
> - correctness 不回退；
> - CPU 或 E2E latency 出现稳定收益；
> - RSS 不持续增长。
>
> ## 2.6 当前验收状态（2026-08-25）
>
> - 判定：**PERF_PASS**。
> - 正确性：固定合成 NV12 的 copy/zero-copy 输入几何一致，3 个输出 tensor 的
>   数量、shape/type 和全部 int8 字节一致；最终缓存所有权路径连续 10/10 次通过。
> - 稳定性：三轮 A/B 均退出 0，无 RGA/RKNN 失败、队列增长或 RSS 持续增长。
> - 三轮中位结果：复制字节 `1228800 → 460800 B/frame`（下降 62.5%）；
>   preprocess+submit P50 `2.337 → 1.207 ms`（下降约 48.4%）；系统 CPU 均值
>   `3.573% → 2.980%`（下降约 16.6%）；Frame Age P95
>   `32.432 → 30.493 ms`（下降约 6.0%）。
> - 已知权衡：E2E P95 `63.358 → 63.731 ms`（增加约 0.6%），因此不宣称该指标优化。
> - 输出 copy 保留：当前 Runtime/模型输出 stride 与后处理生命周期优先保证正确性，
>   不为形式上的“全零拷贝”破坏安全契约。
> - 证据：`logs/phase2/phase2_verification.md`、三轮 summary/raw/telemetry 和
>   `logs/phase2/phase2_parity_repeat.log`。
>
> ---
>
> # Phase 3：NPU 三核调度 + RKNN Runtime 深度优化
>
> ## 目标
>
> 当前工程已经具备 `rknn_set_core_mask()` 和 3 worker 基础，本 Phase 不重新造 thread pool，而是**验证、修正并测清楚它到底有没有收益**。
>
> ## 3.1 优先复用项目
>
> - `rknn-3588-npu-yolo-accelerate-saturated`
> - `rknn-cpp-Multithreading`
> - `Aerial_Detection_with_RK3588`
> - `rknn-toolkit2`
> - `rk3588-npu-lab`
>
> ## 3.2 当前代码需要修改
>
> - `yolov5threadpool.cpp/.h`
> - `yolov5model.cpp/.h`
>
> ## 3.3 具体任务
>
> ### Phase 3.1：验证三核绑定
>
> 明确：
>
> ```text
> worker0 → NPU Core 0
> worker1 → NPU Core 1
> worker2 → NPU Core 2
> ```
>
> 不只打印 API success，还要结合：
>
> ```text
> /sys/kernel/debug/rknpu/load
> worker task count
> per-worker inference latency
> ```
>
> 验证真实负载。
>
> ### Phase 3.2：去掉无意义 Batch duplicate
>
> `SubmitBatchTask()` 如果是把同一帧同时复制到 3 个 worker 推理，只保留为 benchmark/debug 功能。
>
> 实时主路径：
>
> ```text
> frame N   → worker0
> frame N+1 → worker1
> frame N+2 → worker2
> ```
>
> 或由实际空闲 worker 调度。
>
> ### Phase 3.3：round-robin → availability aware
>
> 如果某 worker queue 较长，不再强制 round-robin。
>
> 优先复用开源项目已有 worker pool 调度方式。
>
> 目标是：
>
> ```text
> shortest queue / idle worker first
> ```
>
> 但如果 15 秒 benchmark 证明 round-robin 更简单且无差异，就保留 round-robin。
>
> ### Phase 3.4：区分 latency 与 throughput
>
> 输出两套数据：
>
> ```text
> single-context latency
> 3-context aggregate throughput
> ```
>
> 不把多 context throughput 当成单帧 latency。
>
> ## 3.4 Phase Test
>
> ```bash
> ./tools/bench.sh --phase 3 --duration 15
> ```
>
> 自动测：
>
> ```text
> 1 worker
> 2 workers
> 3 workers
> ```
>
> 每种约 5 秒。
>
> ## 3.5 Benchmark
>
> 输出：
>
> ```text
> worker task counts
> worker avg inference
> aggregate FPS
> inference P50/P95
> E2E P50/P95
> NPU core loads
> queue wait
> ```
>
> 自动选择：
>
> ```text
> best_worker_count
> ```
>
> 最终默认配置不预设一定是 3；以 ELF2 实测为准。
>
> ## 3.6 当前验收状态（2026-08-25）
>
> - 判定：**PERF_PASS**；默认 `worker_count=1`，但保留 1..3 显式配置。
> - 固定绑定：worker0/1/2 分别绑定 Core0/1/2；绑定失败不再降级 AUTO。
> - 真实负载：W3 最终 debugfs 最大负载分别为 Core0 24%、Core1 24%、Core2 22%；
>   任务分布 47/47/46，证明三 context/core 均真实工作。
> - 调度：Latest Frame 由空闲 worker 竞争共享单槽；FIFO 从 round-robin 改为最短
>   pending worker 优先；实时生产路径不存在同帧 batch duplicate。
> - 三轮中位值：1/2/3 worker 聚合 FPS 为 27.978/28.048/28.045；1 worker 的
>   inference P95 为 25.768 ms、E2E P95 为 60.784 ms，分别比 2 worker 低约
>   9.4% 和 4.5%。吞吐在 2% 阈值内等价，因此选择更少 context。
> - 稳定性：三轮和最终 fresh benchmark 的所有 case 均退出 0，无预处理/推理失败，
>   Latest Frame 水位不超过 1，退出时所有 worker pending 为 0。
> - 证据：`logs/phase3/phase3_verification.md`、三轮 summary/raw/metrics/telemetry 和
>   `logs/phase3/phase3_final_summary.txt`。
>
> ---
>
> # Phase 4：RKNN 算子 Profile / Fusion / MappingEfficiency
>
> ## 目标
>
> 把《RJ3588优化心得和效果.md》中最有技术深度的一组优化真正做成可测实验：
>
> ```text
> ConvExSwish
> Sigmoid
> fusion
> SiLU/ReLU
> MacUsage
> MappingEfficiency
> ```
>
> ## 4.1 优先复用
>
> - `rknn-toolkit2`
> - `rknn_model_zoo`
> - `rknn-3588-npu-yolo-accelerate-saturated`
> - 《RJ3588优化心得和效果.md》的实验方法
>
> 不自己写 profiler；优先使用 RKNN 官方 profile / convert log。
>
> ## 4.2 具体任务
>
> ### Phase 4.1：保存 convert/build log
>
> 所有模型转换统一保存：
>
> ```text
> models/build_logs/
> ```
>
> ### Phase 4.2：导出 Top Hot Ops
>
> 至少输出：
>
> ```text
> OpType
> NPUTime
> TimeRatio
> MacUsage
> Cycles
> MappingEfficiency
> ```
>
> 自动列出 Top 10。
>
> ### Phase 4.3：Fusion 实验
>
> 如果当前 RKNN Toolkit 版本支持对应 rule：
>
> - 默认 fusion
> - 禁用不利 ExSwish fusion
>
> 对比相同模型。
>
> ### Phase 4.4：SiLU → ReLU 候选
>
> **优先找上游已经提供的 ReLU 模型 / 脚本。**
>
> 只有没有可复用实现时，才写最小 ONNX graph patch。
>
> 此实验必须同时记录：
>
> ```text
> latency
> detection agreement / accuracy sample
> ```
>
> 不允许只因为快就直接替换生产模型。
>
> ### Phase 4.5：MappingEfficiency
>
> 分析：
>
> - 3×3 Conv 通道是否导致对齐浪费
> - 1×1 低通道是否出现低 MAC/Cycle
>
> 本 Phase **只形成诊断报告和模型候选**，不要求立即自己重构整个 backbone。
>
> ## 4.3 Phase Test / Benchmark
>
> ```bash
> ./tools/bench.sh --phase 4 --duration 15
> ```
>
> 使用固定的少量测试帧循环跑。
>
> 输出：
>
> ```text
> baseline model latency
> fusion candidate latency
> relu candidate latency
> top hotspot ops
> detection agreement
> ```
>
> PASS 不等于必须启用 ReLU。
>
> 自动结论允许：
>
> ```text
> KEEP_BASELINE
> ENABLE_FUSION_CHANGE
> KEEP_RELU_AS_EXPERIMENT
> ```
>
> ---
>
> # Phase 5：模型升级 + INT8 量化 + 道路场景精度
>
> ## 目标
>
> 解决当前 YOLOv5 COCO：
>
> - 模型代际较旧；
> - 目标类别不完全覆盖道路安全；
> - INT8 精度尚未系统验证。
>
> ## 5.1 优先复用项目
>
> - `rknn_model_zoo`
> - `rknn-toolkit2`
> - 已有道路检测开源模型（优先选择已有 ONNX / RKNN 适配）
>
> **优先采用 Rockchip 已经支持的模型，不为了追新模型自己实现 RKNN unsupported op。**
>
> ## 5.2 任务拆分
>
> ### Phase 5.1：YOLOv5 保留
>
> 永远保留当前模型为：
>
> ```text
> baseline_yolov5
> ```
>
> ### Phase 5.2：候选模型
>
> 优先：
>
> ```text
> YOLO11n
> ```
>
> 如果官方 RKNN demo 在当前 runtime/toolkit 上适配稳定，再考虑 YOLO11s。
>
> ### Phase 5.3：道路类别
>
> 第一版重点类别：
>
> ```text
> person
> bicycle
> motorcycle
> car
> bus
> truck
> traffic light
> obstacle/cone（若候选模型支持）
> ```
>
> 台阶、坑洼、路缘、斑马线：
>
> - 如果有成熟开源检测/分割模型，优先直接适配；
> - 没有就列为后续，不在当前 Phase 里从零做数据集工程。
>
> ### Phase 5.4：量化
>
> 按《RJ3588优化心得和效果.md》依次实验：
>
> ```text
> Normal
> KL-Divergence
> MMSE
> calibration dataset variation
> mixed INT8/FP16（若当前 toolkit 支持）
> ```
>
> 不要求把所有方案用于最终模型。
>
> ## 5.3 Phase Test
>
> ```bash
> ./tools/bench.sh --phase 5 --duration 15
> ```
>
> 使用一个很小但固定的 test clips / frames 集合。
>
> 自动比较：
>
> ```text
> YOLOv5 INT8
> candidate FP16
> candidate INT8
> ```
>
> ## 5.4 Benchmark / Accuracy
>
> 短验收不追求完整 mAP 大评测，快速指标：
>
> ```text
> 关键目标人工观察是否漏检/误检
> fixed-frame detection agreement
> key-class hit count
> inference P50/P95
> E2E P50/P95
> memory
> ```
>
> 若已有小型已标注验证集，则额外计算：
>
> ```text
> Precision / Recall / mAP50
> ```
>
> 自动选择：
>
> ```text
> best_accuracy_latency_candidate
> ```
>
> 如果新模型没有明显收益，继续使用 YOLOv5，不为了项目包装强行升级。
>
> ---
>
> # Phase 6：CPU / NPU / DDR / CPUIdle 系统调优
>
> ## 目标
>
> 完整复现《RJ3588优化心得和效果.md》的系统层建议，但采用单变量短测，最后只保留有效配置。
>
> ## 6.1 优先复用
>
> - 《RK3588优化心得和效果.md》
> - `rknn-3588-npu-yolo-accelerate-saturated`
> - `Aerial_Detection_with_RK3588/performance.sh`
>
> 调频命令必须先读取 ELF2 实际 sysfs 节点，不允许直接照抄别人的路径。
>
> ## 6.2 具体任务
>
> ### Phase 6.1：CPU topology
>
> 获取：
>
> ```text
> A55 / A76 core IDs
> cpufreq policies
> governors
> min/max frequencies
> ```
>
> 修正当前：
>
> ```cpp
> CPU_SET(i % 4)
> ```
>
> 不预设 CPU0~3 就一定适合 NPU worker。
>
> ### Phase 6.2：CPU/NPU governor
>
> 实验：
>
> ```text
> stock
> NPU performance
> A76 performance + A55 default
> all performance（只做上限参考）
> ```
>
> ### Phase 6.3：CPU affinity
>
> 候选：
>
> ```text
> NPU submit/postprocess → A76
> ASR（后续） → A76
> log/background → A55
> ```
>
> ### Phase 6.4：DDR / DMC
>
> A/B：
>
> ```text
> dynamic
> max-frequency
> ```
>
> ### Phase 6.5：CPUIdle
>
> 读取每个 idle state：
>
> ```text
> name
> latency
> disable
> ```
>
> 对深睡 state 做短 A/B。
>
> ### Phase 6.6：iowait boost
>
> 检查 BSP 是否存在有效实现。
>
> 不支持则记录：
>
> ```text
> unsupported_by_current_BSP
> ```
>
> 不自己重写内核调度器。
>
> ### Phase 6.7：performance profile
>
> 把最终有效参数封装为：
>
> ```text
> scripts/perf_profile.sh
>   stock
>   balanced
>   benchmark
> ```
>
> 最后再做 systemd oneshot；若当前开发环境没必要，先脚本即可。
>
> ## 6.3 Phase Test / Benchmark
>
> ```bash
> ./tools/bench.sh --phase 6 --duration 15
> ```
>
> 每种系统策略短采样。
>
> 为控制总耗时，可只让脚本自动选：
>
> ```text
> stock 5s
> balanced 5s
> benchmark 5s
> ```
>
> 输出：
>
> ```text
> inference P50/P95
> E2E P50/P95
> Frame Age
> CPU freq/util
> NPU freq/load
> DDR freq
> temperature
> ```
>
> 自动选择 `balanced` 默认方案。
>
> benchmark 模式可以更快，但不一定作为产品默认。
>
> ---
>
> # Phase 7：Audio I/O 服务化
>
> ## 目标
>
> 先把音频“设备和播放链路”做稳，再接 ASR。
>
> 解决当前：
>
> ```text
> system(espeak / gst-launch)
> direct plughw
> PulseAudio 被绕开
> 全量播报
> AudioQueue 简单 FIFO
> ```
>
> ## 7.1 优先复用
>
> - `VoiceEdgeMonitor`
> - ELF2 官方 ALSA / MIC / SPK 测试方式
> - `sherpa-onnx` audio examples
>
> 不自己写 ALSA 封装，优先复用 VoiceEdgeMonitor / sherpa-onnx 已有 capture/playback 结构。
>
> ## 7.2 建议新增
>
> ```text
> src/audio/
> ├── audio_capture.*
> ├── audio_playback.*
> ├── audio_message.h
> └── audio_service.*
> ```
>
> ## 7.3 具体任务
>
> ### Phase 7.1：MIC 输入
>
> ELF2 P20：
>
> ```text
> ALSA
> 16kHz
> mono
> S16_LE
> ```
>
> 获取稳定设备标识，不硬编码可能变化的 card index。
>
> ### Phase 7.2：persistent playback
>
> 不再每句话：
>
> ```text
> fork/system → open device → play → close
> ```
>
> 建立长期 playback worker。
>
> TTS 仍可以暂时使用 eSpeak-NG 生成 PCM/WAV；重点是“播放后端服务化”，不是这一 Phase 换音色。
>
> ### Phase 7.3：AudioMessage
>
> 从：
>
> ```cpp
> queue<string>
> ```
>
> 升级：
>
> ```text
> text
> priority
> ttl
> event_id
> timestamp
> interruptible
> ```
>
> ## 7.4 Phase Test
>
> ```bash
> ./tools/bench.sh --phase 7 --duration 15
> ```
>
> 测试：
>
> ```text
> MIC capture 5s
> TTS playback 5s
> Vision + audio coexistence 5s
> ```
>
> 检查：
>
> - MIC 非全静音
> - 无设备 busy
> - 无播放截断
> - TTS 结束后设备仍可继续复用
> - Vision FPS / E2E 无明显退化
>
> ## 7.5 Benchmark
>
> ```text
> audio capture overruns
> playback underruns
> first-audio latency
> vision E2E before/with-audio
> CPU usage
> ```
>
> ---
>
> # Phase 8：VAD + SenseVoice ASR
>
> ## 目标
>
> 让用户可以真正通过语音控制系统。
>
> ## 8.1 优先复用
>
> **主实现：**
>
> - `VoiceEdgeMonitor`
> - `sherpa-onnx`
>
> 不自行实现 VAD，不自行实现 ASR decoder。
>
> ## 8.2 具体任务
>
> ### Phase 8.1：VAD
>
> 复用现有模型 / sherpa-onnx API。
>
> 状态：
>
> ```text
> SILENCE
> SPEECH_BEGIN
> SPEECHING
> SPEECH_END
> ```
>
> ### Phase 8.2：SenseVoice
>
> 第一版：
>
> ```text
> CPU / A76
> ```
>
> 不抢 NPU。
>
> ### Phase 8.3：ASR worker
>
> ```text
> AudioCapture
>    ↓
> bounded PCM queue
>    ↓
> VAD
>    ↓
> ASRWorker
>    ↓
> AsrResult
> ```
>
> ASR 不能阻塞 MIC capture。
>
> ### Phase 8.4：命令词
>
> 第一版只做有限命令：
>
> ```text
> 前面有什么
> 有没有车
> 红绿灯是什么
> 重复一下
> 停止播报
> ```
>
> 不做自由对话，不接大模型。
>
> ## 8.3 Phase Test
>
> ```bash
> ./tools/bench.sh --phase 8 --duration 15
> ```
>
> 使用预置短 WAV / 现场说固定口令。
>
> 检查：
>
> - VAD 能触发
> - ASR 有非空结果
> - 固定 3~5 条命令大部分能正确归类
> - Vision 持续运行不被卡住
>
> ## 8.4 Benchmark
>
> ```text
> VAD start latency
> speech-end → ASR result
> ASR RTF
> CPU utilization
> Vision E2E P95 during ASR
> ```
>
> 目标不是追求云端级 CER，而是证明：
>
> ```text
> offline
> usable
> non-blocking
> ```
>
> ---
>
> # Phase 9：SafetyEventEngine + SceneState
>
> ## 目标
>
> 把“检测到什么就全部念出来”彻底替换成道路安全事件逻辑。
>
> 这是**最主要的自主设计模块**；检测器、追踪器、ASR 尽量复用开源实现，业务规则自己做。
>
> ## 9.1 优先复用
>
> - `AlertGateway`
>   - ROI / event / shared detection result 思想
> - `EdgeSightAssistant`
>   - Latest Frame + query current state
> - 如果需要轻量 tracker：
>   - 优先复用成熟 ByteTrack/SORT C++ 实现，不自己写 tracker
>
> ## 9.2 建议新增
>
> ```text
> src/safety/
> ├── scene_state.*
> ├── safety_event.*
> ├── safety_event_engine.*
> └── command_router.*
> ```
>
> ## 9.3 SceneState
>
> 保存：
>
> ```text
> timestamp
> detections
> tracked_objects
> ROI relation
> traffic light state
> last events
> ```
>
> ## 9.4 Risk Logic
>
> 第一版不宣称高精度物理距离。
>
> 使用：
>
> ```text
> key class
> + center / bottom-center ROI
> + bbox relative area
> + bbox area growth
> + persistence N frames
> + hysteresis
> ```
>
> 形成：
>
> ```text
> NORMAL
> CAUTION
> DANGER
> ```
>
> 当前已有 bbox→物理距离公式保留为实验显示项，不作为安全决策主条件。
>
> ## 9.5 Event 去重
>
> 同一目标：
>
> ```text
> enter
> approach
> stable
> leave
> ```
>
> 而不是每帧重复生成播报。
>
> ## 9.6 Phase Test
>
> ```bash
> ./tools/bench.sh --phase 9 --duration 15
> ```
>
> 使用一段包含：
>
> ```text
> 人 / 车进入视野
> 持续存在
> 离开
> ```
>
> 的固定视频或现场移动。
>
> 自动检查：
>
> - 同一事件不会每帧重复触发
> - DANGER 能触发
> - 事件有 timestamp
> - 每个目标事件频率受 cooldown 控制
>
> ## 9.7 Benchmark
>
> ```text
> event latency
> duplicate suppression ratio
> event queue depth
> SafetyEngine CPU cost
> Vision E2E regression
> ```
>
> ---
>
> # Phase 10：ASR 问询 + Priority TTS + 音频仲裁
>
> ## 目标
>
> 完成真正的“多模态协同”：
>
> ```text
> 自动危险播报
> +
> 用户主动问询
> ```
>
> ## 10.1 优先复用
>
> - `EdgeSightAssistant`：最新帧/最新状态按需读取
> - `VoiceEdgeMonitor`：音频 worker
>
> 自己只实现：
>
> ```text
> command mapping
> priority policy
> audio arbitration state machine
> ```
>
> ## 10.2 播报策略
>
> ```text
> P0 DANGER
>   → 自动播报，可抢占
>
> P1 CAUTION / 道路状态变化
>   → 条件播报
>
> P2 USER_QUERY
>   → 用户询问时播报
> ```
>
> ## 10.3 Command Router
>
> 示例：
>
> ```text
> “前面有什么”
> → SceneState.latest_summary()
>
> “有没有车”
> → SceneState.has(vehicle)
>
> “红绿灯是什么”
> → SceneState.traffic_light_state
>
> “停止播报”
> → AudioService.cancel_noncritical()
> ```
>
> ## 10.4 Audio Arbitration
>
> 防止喇叭声音被咪头识别：
>
> ```text
> LISTENING
>   ↓
> ASR_RESULT
>   ↓
> TTS_PLAYING
>   ↓
> MIC_MUTE_FOR_ASR
>   ↓
> 200~300ms guard
>   ↓
> LISTENING
> ```
>
> 先做 half-duplex，不自己造 AEC。
>
> ## 10.5 Phase Test
>
> ```bash
> ./tools/bench.sh --phase 10 --duration 15
> ```
>
> 执行一个短场景：
>
> ```text
> 视觉检测运行
> → 用户问“前面有什么”
> → TTS 回答
> → 同时制造危险事件
> → P0 抢占 / 优先播报
> ```
>
> ## 10.6 Benchmark
>
> ```text
> ASR command → TTS start latency
> danger detection → TTS start latency
> TTS preemption latency
> self-ASR false trigger count
> Vision E2E P95
> ```
>
> PASS：
>
> - 用户问询可工作；
> - 自动危险播报可工作；
> - TTS 不导致 ASR 自激循环；
> - 视频链路无明显卡顿。
>
> ---
>
> # Phase 11：MPP 录像/传输链路（可选但有嵌入式价值）
>
> ## 目标
>
> 如果需要保存演示视频或远程传输，使用 RK3588 媒体硬件，而不是让 CPU 软件编码。
>
> 本 Phase 不阻塞核心盲人辅助功能。
>
> ## 11.1 优先复用
>
> - `rockchip-linux/mpp`
> - `AlertGateway`
> - `Aerial_Detection_with_RK3588`
>
> ## 11.2 任务
>
> ```text
> frame
>  ├─→ AI Latest Frame
>  └─→ Encode Queue → MPP H.264
> ```
>
> 两条链路不能互相阻塞。
>
> 当前项目是单路摄像头，不复现资料中的 4 路 4K 压力测试。
>
> ## 11.3 Phase Test / Benchmark
>
> ```bash
> ./tools/bench.sh --phase 11 --duration 15
> ```
>
> 对比：
>
> ```text
> vision only
> vision + MPP record
> ```
>
> 看：
>
> ```text
> Vision E2E P95
> CPU
> dropped frames
> encode FPS
> ```
>
> 如果录像明显影响安全主链路，则默认关闭，只保留 Debug 功能。
>
> ---
>
> # Phase 12：全链路 Final Integration
>
> ## 目标
>
> 把所有被实测证明有效的 Phase 组合起来，而不是“把所有实验代码都打开”。
>
> ## 12.1 最终主链路
>
> ```text
> OV13855
>   ↓
> RKISP / V4L2 NV12
>   ↓
> Latest Frame
>   ↓
> RGA letterbox + color convert
>   ↓
> RKNN Zero-Copy
>   ↓
> NPU worker pool
>   ↓
> Detection / optional tracker
>   ↓
> SceneState
>   ↓
> SafetyEventEngine
>   ├─────────────→ P0/P1 TTS
>   │
>   └← CommandRouter ← ASR ← VAD ← ALSA MIC
>                     ↓
>                AudioService
>                     ↓
>                  Speaker
> ```
>
> ## 12.2 资源分工
>
> 以实测最终确认，大方向：
>
> ```text
> NPU
> → YOLO
>
> RGA
> → resize / letterbox / format convert
>
> A76
> → RKNN submit / postprocess / ASR / critical workers
>
> A55
> → light background / logging / maintenance
>
> MPP
> → optional record / stream
> ```
>
> ## 12.3 最终短 Test
>
> 仍然保持短：
>
> ```bash
> ./tools/bench.sh --phase final --duration 15
> ```
>
> 15 秒内自动执行：
>
> ```text
> camera
> detection
> SafetyEvent
> MIC/VAD/ASR
> query
> TTS
> priority preemption
> ```
>
> ## 12.4 Final Benchmark
>
> 输出最终表：
>
> ```text
>                    baseline/current   final
> camera FPS
> preprocess P50
> infer P50/P95
> E2E P50/P95
> Frame Age P50/P95
> CPU usage
> NPU load
> RSS
> temperature
> ASR latency / RTF
> TTS first audio
> danger→speech latency
> ```
>
> ## 12.5 自动最终判断
>
> ```text
> CORE_PASS
>   所有主功能正确
>   + 无死锁/崩溃
>   + 视频持续实时
>   + ASR/TTS 不阻塞视觉
>
> PERF_PASS
>   至少视觉链路 / CPU / E2E / jitter 中有明确的综合收益
>
> MULTIMODAL_PASS
>   用户问询 + 危险主动播报均可工作
>
> FINAL_PASS
>   CORE_PASS && PERF_PASS && MULTIMODAL_PASS
> ```
>
> ---
>
> # Phase 13：最终工程整理
>
> ## 目标
>
> 为秋招展示收口，不继续加新模型。
>
> ## 13.1 配置化
>
> 从代码移出：
>
> ```text
> camera device
> model path
> conf / nms
> ROI
> key classes
> audio device
> ASR model
> TTS backend
> performance profile
> ```
>
> ## 13.2 输出文档
>
> 最终至少有：
>
> ```text
> README.md
> docs/architecture.md
> docs/benchmark.md
> docs/open_source_adoption.md
> config/default.yaml
> ```
>
> `open_source_adoption.md` 明确：
>
> - 哪些模块来自哪个开源项目
> - 哪些部分做了 ELF2 适配
> - 哪些部分是自己实现
>
> ## 13.3 面试可讲的主线
>
> 不讲“部署了 YOLO”。
>
> 讲：
>
> ```text
> 1. 旧 Demo 的问题
>    OpenCV CPU 预处理 / memcpy / 旧帧积压 / 音频阻塞 / 无 ASR
>
> 2. RK3588 硬件化
>    RGA + DMA Zero-Copy + NPU multi-context
>
> 3. 性能分析
>    operator profile + CPU/NPU/DDR/CPUIdle
>
> 4. 精度
>    letterbox + 模型候选 + INT8 calibration
>
> 5. 多模态
>    ALSA/VAD/SenseVoice + Priority TTS
>
> 6. 实时业务
>    Latest Frame + SafetyEventEngine
>
> 7. 数据证明
>    每个 Phase 10~20 秒自动 benchmark，最终只保留真正有效的优化
> ```
>
> ---
>
> # 建议优先执行顺序
>
> 不按 Day，以“收益 / 依赖关系”排序：
>
> ```text
> 必做、优先闭环：
> Phase 1  RGA + Latest Frame
> Phase 2  Zero-Copy
> Phase 3  NPU worker 验证
> Phase 6  CPU/NPU/DDR/CPUIdle
> Phase 7  Audio I/O
> Phase 8  ASR
> Phase 9  SafetyEventEngine
> Phase 10 多模态协同
>
> 有明显价值后继续：
> Phase 4  operator/fusion 深度优化
> Phase 5  模型/量化/精度
>
> 可选增强：
> Phase 11 MPP
>
> 最后：
> Phase 12 Final Integration
> Phase 13 Documentation
> ```
>
> **注意：Phase 4 和 Phase 5 可以和主线解耦。**
>
> 如果现有 YOLOv5 已经能满足演示，就可以先完成完整的“视觉 + ASR + TTS + SafetyEvent”闭环，再回来做算子和新模型深度优化。这可以最快形成一个完整可演示系统。
>
> ---
>
> # 每个 Phase 的完成门
>
> 每个 Phase 均须遵守项目规则中的实机验证与阶段决策原则，并完成本 Phase 明列的功能测试、benchmark 和验收项。复用来源及验证结果必须可追溯；是否创建 Git commit/tag 由当前任务授权与版本管理安排决定，不作为代码行为已验证的替代证据。
