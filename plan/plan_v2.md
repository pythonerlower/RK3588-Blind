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
> ---
>
> # Phase 4：RKNN 算子 Profile + SiLU / ReLU 开源复现
>
> ## 目标
>
> 保留原 Phase 4 作为项目中的 **RK3588 NPU 算子级优化亮点**，但不进入模型训练、数据采集和网络结构重设计。
>
> 本 Phase 的重点是把《RJ3588优化心得和效果.md》中关于激活函数和 NPU 硬件执行效率的分析，在 ELF2 上做一次可复现的短实验：
>
> ```text
> 当前 YOLOv5 / SiLU baseline
>        ↓
> RKNN Operator Profile
>        ↓
> 找到热点算子
>        ↓
> 复用 Rockchip / RK3588 开源 ReLU YOLOv5
>        ↓
> 同板、同输入、同口径 A/B
>        ↓
> 用 ConvExSwish / Sigmoid / MAC 利用率解释差异
> ```
>
> 本 Phase **不训练模型、不采集训练数据、不自行重构 backbone**。SiLU / ReLU 的对比优先通过现成开源模型复现完成。
>
> ## 4.1 优先复用
>
> - `airockchip/rknn_model_zoo`
>   - Rockchip 官方 YOLOv5 / ReLU 模型、RKNN 转换和 RK3588 demo
> - `airockchip/rknn-toolkit2`
>   - convert/build log、Runtime / Toolkit profile
> - `leafqycc/rknn-cpp-Multithreading`
>   - RK3588 YOLOv5 ReLU、多线程运行方式
> - `Aerial_Detection_with_RK3588`
>   - ReLU YOLOv5 + RGA + RKNN 的整链路参考
> - `rknn-3588-npu-yolo-accelerate-saturated`
>   - `yolov5s_relu` 的 RK3588 推理与 benchmark 方式
> - 《RJ3588优化心得和效果.md》
>   - SiLU / Swish、Sigmoid、ConvExSwish、NPU 多核、MacUsage、MappingEfficiency 的分析方法
>
> 不自己写 profiler；优先使用 RKNN 官方 profile / convert log。
>
> ## 4.2 具体任务
>
> ### Phase 4.1：保存 convert/build log
>
> 对当前 baseline 和 ReLU candidate 的模型转换信息统一保存：
>
> ```text
> models/build_logs/
> ├── baseline/
> └── relu/
> ```
>
> 至少记录：
>
> ```text
> toolkit version
> runtime / driver version
> input shape
> tensor type / quantization type
> convert/build log
> ```
>
> ### Phase 4.2：导出 Top Hot Ops
>
> 对当前已经稳定运行的 YOLOv5 baseline 做 RKNN operator profile。
>
> 能获得哪些字段以当前 Toolkit 为准，优先记录：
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
> 自动列出 Top 5~10 热点算子。
>
> 重点观察：
>
> ```text
> Conv
> Sigmoid
> Swish / SiLU
> ConvExSwish（若当前 Toolkit / 模型出现）
> ```
>
> ### Phase 4.3：复用 ReLU YOLOv5 候选
>
> 优先顺序：
>
> ```text
> 1. Rockchip 官方 rknn_model_zoo 已适配的 ReLU YOLOv5
> 2. 已在 RK3588 开源项目中验证的 RKNN / ONNX + 转换脚本
> 3. 前两者都不可直接使用时，才做最小模型转换适配
> ```
>
> 不重新训练。
>
> 尽量保证 A/B 的模型条件接近：
>
> ```text
> 同 YOLOv5 尺度
> 同输入分辨率
> 同 INT8 / FP16 口径
> 同一块 ELF2
> 同一套 CPU/NPU 系统配置
> 同一批输入帧
> ```
>
> 如果开源 SiLU / ReLU 候选不能做到完全同权重、同结构，则结论必须写成：
>
> ```text
> candidate-level performance comparison
> ```
>
> 不把全部性能差异错误归因于激活函数。
>
> ### Phase 4.4：SiLU vs ReLU A/B
>
> 使用固定的少量测试帧或短视频：
>
> ```text
> A: 当前 YOLOv5 / SiLU baseline
> B: 开源 YOLOv5 / ReLU candidate
> ```
>
> 对比：
>
> ```text
> inference P50/P95
> aggregate / processed FPS
> NPU load
> top hotspot ops
> ```
>
> ### Phase 4.5：固定样例 Correctness Check
>
> 不做训练集和完整 mAP 大评测。
>
> 使用已有摄像头、已有 demo 视频或固定约 20~50 帧，检查道路相关核心类别：
>
> ```text
> person
> bicycle
> motorcycle
> car
> bus
> truck
> traffic light
> ```
>
> 记录：
>
> ```text
> 关键目标能否正常检测
> 是否出现明显完全漏检 / 大量误检
> baseline 与 ReLU 的检测数量和类别是否基本一致
> ```
>
> 这里的结论定义为：
>
> ```text
> fixed-sample correctness / detection agreement
> ```
>
> 没有完整标注验证集时，不写“精度无损”或“mAP 不下降”。
>
> ### Phase 4.6：ConvExSwish / Fusion 作为硬件解释
>
> 本项目不再把 Fusion 作为单独开发任务。
>
> 使用《RJ3588优化心得和效果.md》中已有实验解释：
>
> ```text
> SiLU(x) = x * Sigmoid(x)
>           ↓
> RKNN 可能形成 ConvExSwish / Sigmoid 相关执行路径
>           ↓
> Sigmoid 等非纯 MAC 运算对 NPU 多核利用不如 Conv / ReLU 友好
>
> ReLU
>           ↓
> 激活路径更简单
>           ↓
> 更适合 RK3588 NPU 的执行特性
> ```
>
> 博主资料中的：
>
> ```text
> disable_rules=['replace_exswish']
> ConvExSwish → Conv + Sigmoid + Mul
> ```
>
> 只用于解释“为什么 SiLU / Fusion 可能影响 NPU 多核和算子耗时”。本项目无需再为 Fusion rule 单独做工程实现。
>
> ### Phase 4.7：MappingEfficiency 分析
>
> 如果 profile 能提供对应数据，分析：
>
> - 3×3 Conv 通道对齐是否造成 MAC 利用率差异；
> - 1×1 低通道 Conv 是否出现低 MAC/Cycle；
> - 哪些层存在“理论 FLOPs 较低，但实际硬件映射效率也低”。
>
> 本 Phase 到诊断和分析为止，不修改：
>
> ```text
> Cin / Cout
> backbone
> channel width
> network topology
> ```
>
> 避免进入重新训练流程。
>
> ## 4.3 Phase Test / Benchmark
>
> ```bash
> ./tools/bench.sh --phase 4 --duration 15
> ```
>
> 使用固定少量测试帧循环跑：
>
> ```text
> baseline / SiLU
> ReLU candidate
> ```
>
> 输出：
>
> ```text
> baseline model latency P50/P95
> relu candidate latency P50/P95
> baseline / relu FPS
> NPU load
> top hotspot ops
> detection agreement
> MappingEfficiency / MacUsage 分析（若可获得）
> ```
>
> 自动结论允许：
>
> ```text
> ENABLE_RELU
> KEEP_BASELINE
> KEEP_RELU_AS_EXPERIMENT
> ```
>
> PASS 不等于必须启用 ReLU；只要完成 operator profile、开源 ReLU 复现、A/B 和硬件层解释，本 Phase 即完成。
>
> ---
>
> # Phase 5：CPU / NPU / DDR / CPUIdle 系统调优
>
> ## 目标
>
> 完整复现《RJ3588优化心得和效果.md》的系统层建议，采用短时 A/B 测试确认每项参数在 ELF2 当前 BSP 上是否真正有效，最后只把实测有效配置加入默认性能方案。
>
> 本 Phase 是项目的重点性能优化阶段，覆盖：
>
> ```text
> CPU topology
> CPU / NPU governor
> A76 / A55 affinity
> DDR / DMC
> CPUIdle
> iowait boost
> performance profile
> systemd 持久化
> ```
>
> ## 5.1 优先复用
>
> - 《RJ3588优化心得和效果.md》
> - `rknn-3588-npu-yolo-accelerate-saturated`
> - `Aerial_Detection_with_RK3588/performance.sh`
> - Rockchip / ELF2 当前 BSP 暴露的 cpufreq、devfreq、cpuidle 节点
>
> 调频命令必须先读取 ELF2 实际 sysfs 节点，不允许直接照抄其他 RK3588 板卡路径。
>
> ## 5.2 具体任务
>
> ### Phase 5.1：CPU topology
>
> 获取并记录：
>
> ```text
> A55 / A76 core IDs
> cpufreq policies
> available governors
> min/max frequencies
> current frequency
> ```
>
> 修正当前类似：
>
> ```cpp
> CPU_SET(i % 4)
> ```
>
> 这种基于编号猜测核心类型的做法。
>
> 明确：
>
> ```text
> NPU submit / postprocess worker → A76 候选
> ASR critical worker            → A76 候选
> logging / background           → A55 候选
> ```
>
> ### Phase 5.2：CPU / NPU governor
>
> 依次实验：
>
> ```text
> A. stock
> B. NPU performance
> C. A76 performance + A55 default
> D. A76 performance + NPU performance
> E. all CPU performance + NPU performance（只作为性能上限参考）
> ```
>
> 每次修改后读取实际频率确认设置已经生效，而不是只检查写 sysfs 是否返回成功。
>
> 重点验证《RJ3588优化心得和效果.md》中的结论是否能在 ELF2 上复现：
>
> ```text
> NPU 已经较快时，低频 CPU 仍可能拖慢任务提交、中断响应、后处理和调度。
> ```
>
> ### Phase 5.3：CPU affinity
>
> 对比：
>
> ```text
> current / no explicit affinity
> NPU worker + postprocess → A76
> critical worker → dedicated A76 subset
> background / logging → A55
> ```
>
> 观察：
>
> ```text
> inference jitter
> queue wait
> E2E P95
> per-core utilization
> context switching（容易采集时）
> ```
>
> 最终 affinity 方案以实测为准，不把“绑核”本身当作优化成功。
>
> ### Phase 5.4：DDR / DMC
>
> 先读取 ELF2 的 DMC / DDR devfreq：
>
> ```text
> available frequencies
> governor
> current frequency
> ```
>
> A/B：
>
> ```text
> dynamic
> max-frequency / performance
> ```
>
> 重点比较：
>
> ```text
> preprocess + submit latency
> inference P50/P95
> E2E P50/P95
> Frame Age
> jitter
> ```
>
> 如果 DDR 锁频没有稳定收益，则默认恢复动态调频。
>
> ### Phase 5.5：CPUIdle
>
> 读取每个 idle state：
>
> ```text
> name
> desc
> latency
> residency
> disable
> ```
>
> 对深睡 state 做短 A/B：
>
> ```text
> stock cpuidle
> disable deepest state
> disable selected high-latency states
> ```
>
> 观察：
>
> ```text
> E2E P95
> inference P95
> queue wait
> Frame Age
> CPU wake-up jitter
> idle residency
> ```
>
> 只保留有明确时延收益的修改；不能为了更低 jitter 无条件禁用全部 idle state。
>
> ### Phase 5.6：iowait boost
>
> 检查当前 BSP 的 cpufreq governor 是否存在：
>
> ```text
> iowait boost
> schedutil iowait boost
> interactive boost / boostpulse
> ```
>
> 若 BSP 支持，则进行：
>
> ```text
> default
> vs
> enabled / tuned
> ```
>
> 短 A/B。
>
> 若当前 BSP 没有有效节点，记录：
>
> ```text
> unsupported_by_current_BSP
> ```
>
> 不自行重写内核调度器。
>
> ### Phase 5.7：组合 performance profile
>
> 根据前面的单变量实验建立：
>
> ```text
> scripts/perf_profile.sh
>   stock
>   balanced
>   benchmark
> ```
>
> 建议语义：
>
> ```text
> stock
> → 完全恢复系统默认配置
>
> balanced
> → 只启用已证明收益明显、功耗可接受的参数
>
> benchmark
> → 启用性能上限配置，用于展示和测量
> ```
>
> 脚本必须：
>
> - 自动检测 sysfs 节点；
> - 某节点不存在时打印 warning 并继续；
> - 打印修改前/后的 governor 和频率；
> - 支持恢复 stock；
> - 不让一个可选优化失败导致主程序无法启动。
>
> ### Phase 5.8：systemd oneshot
>
> 在 `balanced` / `benchmark` 配置已经稳定后，再考虑加入：
>
> ```text
> systemd oneshot service
> ```
>
> 目标：
>
> ```text
> boot
>   ↓
> detect current BSP nodes
>   ↓
> apply selected profile
>   ↓
> exit
> ```
>
> systemd 服务不是本 Phase 前置条件；只有脚本已经经过验证后才工程化。
>
> ## 5.3 Phase Test
>
> ```bash
> ./tools/bench.sh --phase 5 --duration 15
> ```
>
> Phase 内部保留单变量短测试能力，例如：
>
> ```text
> CPU/NPU governor A/B
> affinity A/B
> DDR A/B
> CPUIdle A/B
> iowait boost A/B（支持时）
> ```
>
> 单项实验不要求全部塞进同一次 15 秒测试；可以分别用 10~15 秒短测得到结论。
>
> 最终阶段测试至少对比：
>
> ```text
> stock
> balanced
> benchmark
> ```
>
> ## 5.4 Benchmark
>
> 重点输出：
>
> ```text
> inference P50/P95
> E2E P50/P95
> Frame Age P50/P95
> queue wait P50/P95
> CPU per-core utilization
> CPU frequency
> NPU load / frequency
> DDR frequency
> CPUIdle state / residency（测试时）
> RSS
> temperature
> ```
>
> 可额外记录：
>
> ```text
> perf stat / PMU CPU time
> context switches
> migrations
> ```
>
> 若工具可用且不明显增加测试复杂度。
>
> ### 自动验收建议
>
> 最终默认配置优先选择 `balanced`：
>
> - 关键路径 P95 / jitter 有明确收益；
> - 不引入功能回退；
> - 温度和功耗没有明显不可接受增长；
> - 不依赖不存在或不稳定的 BSP 私有节点。
>
> `benchmark` 可以更快，但不一定作为产品默认。
>
> ---
>
> # Phase 6：Audio I/O 服务化 + VAD + SenseVoice ASR
>
> ## 目标
>
> 将原 Audio I/O 与 ASR 两个阶段合并，一次完成离线语音输入基础链路，同时保持视觉主链路不被阻塞：
>
> ```text
> ELF2 MIC
>   ↓
> ALSA Capture
>   ↓
> bounded PCM queue
>   ↓
> VAD
>   ↓
> SenseVoice / sherpa-onnx
>   ↓
> AsrResult
>
> text
>   ↓
> persistent TTS / playback worker
>   ↓
> ELF2 Speaker
> ```
>
> ## 6.1 优先复用
>
> - `VoiceEdgeMonitor`
> - `sherpa-onnx`
> - ELF2 官方 ALSA / MIC / SPK 测试方式
>
> 不自行实现 VAD，不自行实现 ASR decoder；音频 capture/playback 优先参考已有工程结构。
>
> ## 6.2 建议新增
>
> ```text
> src/audio/
> ├── audio_capture.*
> ├── audio_playback.*
> ├── audio_message.h
> ├── audio_service.*
> ├── vad_asr_worker.*
> └── asr_result.h
> ```
>
> ## 6.3 具体任务
>
> ### Phase 6.1：MIC 输入
>
> ELF2 MIC：
>
> ```text
> ALSA
> 16kHz
> mono
> S16_LE
> ```
>
> 获取稳定设备标识，不硬编码可能变化的 `card N`。
>
> 检查：
>
> ```text
> 采集不是全静音
> 没有持续 overrun
> 设备可以重复 open / close
> capture thread 不被后续 ASR 阻塞
> ```
>
> ### Phase 6.2：persistent playback
>
> 不再每句话：
>
> ```text
> fork/system → open device → play → close
> ```
>
> 建立长期 playback worker。
>
> TTS 可以继续使用 eSpeak-NG；本阶段重点是离线、稳定、低开销播放，不是更换复杂 TTS 模型。
>
> ### Phase 6.3：AudioMessage
>
> 从：
>
> ```cpp
> queue<string>
> ```
>
> 升级为最小可扩展结构：
>
> ```text
> text
> priority
> timestamp
> ```
>
> `event_id / ttl / interruptible` 如果下一 Phase 的抢占和去重确实需要，再按需求补充，不提前扩大接口。
>
> ### Phase 6.4：bounded PCM queue
>
> 建立：
>
> ```text
> AudioCapture
>      ↓
> bounded PCM queue
>      ↓
> VAD / ASR worker
> ```
>
> 队列不能无限积压旧语音；ASR 慢时不允许反压 MIC capture。
>
> ### Phase 6.5：VAD
>
> 复用现有 sherpa-onnx / 开源 VAD。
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
> ### Phase 6.6：SenseVoice
>
> 第一版：
>
> ```text
> CPU / A76
> ```
>
> 不抢 NPU。
>
> 这也与 Phase 5 的资源分工协同：
>
> ```text
> NPU → YOLO
> A76 → ASR / RKNN critical workers
> A55 → light background
> ```
>
> ### Phase 6.7：ASR worker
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
> ASR 不能阻塞 MIC capture，也不能阻塞视觉 pipeline。
>
> ### Phase 6.8：固定命令
>
> 第一版只做：
>
> ```text
> 前面有什么
> 有没有车
> 红绿灯是什么
> 重复一下
> 停止播报
> ```
>
> 不做自由对话，不接 LLM。
>
> ## 6.4 Phase Test
>
> ```bash
> ./tools/bench.sh --phase 6 --duration 15
> ```
>
> 使用现场固定口令和预置短 WAV 两种方式至少选一种稳定复现。
>
> 检查：
>
> - MIC 非全静音；
> - VAD 能触发；
> - ASR 有非空结果；
> - 固定 3~5 条命令大部分能正确归类；
> - TTS 连续播放无截断 / device busy；
> - Vision 持续运行不被卡住。
>
> ## 6.5 Benchmark
>
> ```text
> audio capture overruns
> playback underruns
> VAD start latency
> speech-end → ASR result
> ASR RTF
> first-audio latency
> CPU utilization
> Vision E2E P95 during ASR / TTS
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
> # Phase 7：SafetyEventEngine + SceneState + ASR 问询 + Priority TTS
>
> ## 目标
>
> 将原 SafetyEvent 与多模态问询两个 Phase 合并，完成项目真正的业务闭环：
>
> ```text
> YOLO Detection
>      ↓
> SceneState
>      ↓
> SafetyEventEngine ─────→ Priority TTS
>      ↑                       ↑
>      │                       │
> CommandRouter ← ASR Command ┘
> ```
>
> 系统同时具备：
>
> ```text
> 自动危险播报
> +
> 用户主动问询当前道路状态
> ```
>
> ## 7.1 优先复用
>
> - `AlertGateway`
>   - ROI / event / shared detection result 思想
> - `EdgeSightAssistant`
>   - Latest Frame + query current state
> - `VoiceEdgeMonitor`
>   - 音频 worker 思路
> - 如确有需要轻量 tracker：
>   - 优先复用成熟 ByteTrack / SORT C++ 实现，不自己写 tracker
>
> ## 7.2 建议新增
>
> ```text
> src/safety/
> ├── scene_state.*
> ├── safety_event.*
> ├── safety_event_engine.*
> └── command_router.*
> ```
>
> ## 7.3 具体任务
>
> ### Phase 7.1：SceneState
>
> 保存：
>
> ```text
> timestamp
> detections
> ROI relation
> traffic light state
> latest safety level
> last events / last announcement
> ```
>
> 如果后续加入 tracker，再补 `tracked_objects`，第一版不强制。
>
> ### Phase 7.2：Risk Logic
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
> 当前 YOLOv5 的 COCO 类别已经能支撑第一版：
>
> ```text
> person
> bicycle
> motorcycle
> car
> bus
> truck
> traffic light
> ```
>
> 本项目不因为缺少坑洼、台阶、路缘等类别而更换 YOLO11。
>
> ### Phase 7.3：Event 去重
>
> 同一事件不能每帧重复播报。
>
> 第一版至少实现：
>
> ```text
> persistence N frames
> cooldown
> last event state
> ```
>
> 如果同一目标的事件去重仍不足，再接入开源 tracker，形成：
>
> ```text
> enter
> approach
> stable
> leave
> ```
>
> ### Phase 7.4：Command Router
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
> “重复一下”
> → AudioService.repeat_last()
>
> “停止播报”
> → AudioService.cancel_noncritical()
> ```
>
> ### Phase 7.5：Priority TTS
>
> 第一版优先级：
>
> ```text
> P0 DANGER
>   → 自动播报，可抢占
>
> P1 CAUTION / USER_QUERY
>   → 普通播报
> ```
>
> 如果实现成本合适，可继续保持原计划三层：
>
> ```text
> P0 DANGER
> P1 CAUTION / 道路状态变化
> P2 USER_QUERY
> ```
>
> 关键要求不是优先级数量，而是 DANGER 不应长期排在普通语音之后。
>
> ### Phase 7.6：Audio Arbitration
>
> 防止喇叭声音被咪头重新识别：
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
> ## 7.4 Phase Test
>
> ```bash
> ./tools/bench.sh --phase 7 --duration 15
> ```
>
> 执行一个短场景：
>
> ```text
> 视觉检测运行
> → 人 / 车进入前方 ROI
> → SafetyEvent 触发主动播报
> → 用户问“前面有什么”
> → ASR → CommandRouter → SceneState → TTS
> → 再制造 DANGER，验证优先级
> ```
>
> 自动检查：
>
> - 同一事件不会每帧重复触发；
> - DANGER 能触发；
> - 用户问询可工作；
> - TTS 不导致 ASR 自激循环；
> - 视频链路无明显卡顿。
>
> ## 7.5 Benchmark
>
> ```text
> event latency
> duplicate suppression ratio
> ASR command → TTS start latency
> danger detection → TTS start latency
> TTS preemption latency（实现抢占时）
> self-ASR false trigger count
> SafetyEngine CPU cost
> Vision E2E P95
> ```
>
> ---
>
> # Phase 8：MPP H.264 硬件编码 + 本地录像 + PC 推流
>
> ## 目标
>
> 使用 RK3588 MPP 的硬件编码能力完成：
>
> ```text
> 1. 保存演示视频
> 2. 将实时摄像头画面推流到 PC
> ```
>
> 当前 OV13855 → RKISP / V4L2 已经提供原始视频帧，因此本 Phase 不重复实现 MPP Decode。
>
> 本 Phase 的媒体链路：
>
> ```text
> NV12 / raw frame
>      ↓
> MPP H.264 Encode
>      ↓
> encoded packet
>      ├─→ Local File
>      └─→ PC Network Stream
> ```
>
> ## 8.1 优先复用
>
> - `rockchip-linux/mpp`
> - `Aerial_Detection_with_RK3588`
> - `AlertGateway`
> - 如果系统已经安装 GStreamer / FFmpeg，则优先复用现有 mux / network sink 能力
>
> MPP API 和 H.264 encoder 以 Rockchip 官方实现为准。
>
> ## 8.2 具体任务
>
> ### Phase 8.1：AI / Encode 双链路解耦
>
> ```text
> V4L2 / Camera NV12
>        ↓
>        ├─→ Latest Frame → RGA → RKNN → Safety
>        │
>        └─→ bounded Encode Queue → MPP H.264
> ```
>
> 两条链路不能互相阻塞。
>
> 编码/网络队列满时允许丢弃旁路视频帧，不能反压摄像头和 AI 安全链路。
>
> ### Phase 8.2：MPP H.264 Encoder
>
> 优先 NV12 直接进入 MPP，避免额外 RGB 往返转换。
>
> 最小配置：
>
> ```text
> width / height
> fps
> bitrate
> H.264
> GOP
> ```
>
> 建议新增：
>
> ```text
> src/media/
> ├── mpp_encoder.*
> ├── encoded_packet.h
> ├── file_sink.*
> └── stream_sink.*
> ```
>
> ### Phase 8.3：本地录像
>
> 最低完成形式：
>
> ```text
> MPP
>   ↓
> H.264 elementary stream
>   ↓
> output.h264
> ```
>
> 确认：
>
> ```text
> ffplay / VLC / GStreamer 能正常播放
> 帧率连续
> 文件关闭后可正常读取
> ```
>
> 如果现有依赖能低成本完成 MP4 mux，则增加：
>
> ```text
> H.264 → MP4 mux → output.mp4
> ```
>
> 但不要求自己实现 MP4 muxer。
>
> ### Phase 8.4：PC 实时推流
>
> 第一版优先：
>
> ```text
> MPP H.264
>   ↓
> RTP / UDP
>   ↓
> Windows / Linux PC
>   ↓
> VLC / GStreamer
> ```
>
> 不要求自己实现 RTSP Server。
>
> 如果开源项目已有稳定 RTSP 封装，可直接复用作为增强。
>
> 程序提供类似：
>
> ```text
> --record <path>
> --stream <pc_ip>:<port>
> --no-record
> --no-stream
> ```
>
> ### Phase 8.5：检测框视频
>
> 检测框叠加不是第一完成门。
>
> 优先完成：
>
> ```text
> camera NV12
> → MPP
> → file / PC
> ```
>
> 如果已有 RGA / GStreamer OSD 可以直接复用，再支持：
>
> ```text
> --stream-overlay
> ```
>
> 不为了 OSD 重新把整条链路拉回 CPU RGB 处理。
>
> ## 8.3 Phase Test / Benchmark
>
> ```bash
> ./tools/bench.sh --phase 8 --duration 15
> ```
>
> 对比：
>
> ```text
> vision only
> vision + MPP record
> vision + MPP record + PC stream
> ```
>
> 检查：
>
> - `output.h264` 能正常播放；
> - PC 能连续收到实时视频；
> - PC 播放端关闭或网络异常时，AI 主链路继续运行；
> - MPP / stream 停止后资源正确释放；
> - Encode Queue 不无限增长。
>
> Benchmark：
>
> ```text
> Vision E2E P50/P95
> CPU utilization
> dropped encode frames
> encode FPS
> encoded bitrate
> RSS
> ```
>
> 如果录像/推流明显影响 Safety 主链路，则默认关闭媒体旁路，只在 Debug / Demo 模式开启。
>
> ---
>
> # Phase 9：全链路 Final Integration
>
> ## 目标
>
> 把 Phase 1~8 中实测有效的功能组合起来，而不是把所有实验分支全部打开。
>
> ## 9.1 最终主链路
>
> ```text
> OV13855
>   ↓
> RKISP / V4L2 NV12
>   ├──────────────────────────────→ Encode Queue → MPP H.264
>   │                                              ├→ Local Record
>   │                                              └→ PC Stream
>   ↓
> Latest Frame
>   ↓
> RGA letterbox + color convert
>   ↓
> RKNN Zero-Copy
>   ↓
> selected NPU worker configuration
>   ↓
> selected YOLOv5 model
>   ↓
> Detection
>   ↓
> SceneState
>   ↓
> SafetyEventEngine
>   ├──────────────────────────────→ Priority TTS → Speaker
>   │
>   └← CommandRouter ← ASR ← VAD ← ALSA MIC
> ```
>
> `selected YOLOv5 model` 由 Phase 4 实测决定：
>
> ```text
> baseline YOLOv5
> or
> ReLU YOLOv5 candidate
> ```
>
> 不加入 YOLO11。
>
> ## 9.2 最终资源分工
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
> → H.264 record / PC stream
> ```
>
> Phase 5 中没有实际收益的 governor / DDR / CPUIdle 参数不进入最终默认配置。
>
> ## 9.3 配置化
>
> 至少从代码中移出：
>
> ```text
> camera device
> model path
> baseline / relu choice
> conf / nms
> ROI
> key classes
> audio device
> ASR model path
> TTS backend
> performance profile
> record enable / path
> stream enable / destination
> ```
>
> 可使用命令行或简单配置文件。
>
> ## 9.4 Final Test
>
> ```bash
> ./tools/bench.sh --phase final --duration 15
> ```
>
> 15 秒内尽量覆盖：
>
> ```text
> camera
> detection
> SafetyEvent
> MIC / VAD / ASR
> user query
> TTS
> priority / arbitration
> MPP record / stream
> ```
>
> 如果一个 15 秒场景无法稳定覆盖所有输入，可以拆成多个很短的场景，但所有最终指标使用一致统计口径。
>
> ## 9.5 Final Benchmark
>
> 输出最终表：
>
> ```text
>                            baseline/current   final
> camera / processed FPS
> preprocess P50/P95
> inference P50/P95
> E2E P50/P95
> Frame Age P50/P95
> queue wait P50/P95
> CPU utilization
> CPU frequency
> NPU load / frequency
> DDR frequency
> RSS
> temperature
> ASR latency / RTF
> TTS first-audio latency
> danger → speech latency
> MPP encode FPS
> MPP enabled E2E regression
> ```
>
> ## 9.6 自动最终判断
>
> ```text
> CORE_PASS
>   Camera / RGA / RKNN / Detection 稳定
>   + 无死锁/崩溃
>
> PERF_PASS
>   Phase 1~5 至少形成明确可量化的综合性能收益
>
> MULTIMODAL_PASS
>   用户问询 + 危险主动播报均可工作
>
> MEDIA_PASS
>   MPP 本地录像 + PC 推流可工作
>   + 不阻塞 AI 安全主链路
>
> FINAL_PASS
>   CORE_PASS && PERF_PASS && MULTIMODAL_PASS && MEDIA_PASS
> ```
>
> ---
>
> # Phase 10：最终工程整理
>
> ## 目标
>
> 为最终展示、秋招简历和后续复现收口，不继续加新模型。
>
> ## 10.1 配置与启动方式
>
> 最终形成清晰启动入口，例如：
>
> ```text
> config/default.yaml
> scripts/start.sh
> scripts/perf_profile.sh
> ```
>
> `start.sh` 负责：
>
> ```text
> 检查 camera / audio / RKNN / MPP 依赖
> → 应用 performance profile
> → 启动主程序
> ```
>
> ## 10.2 输出文档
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
> - 哪些模块来自哪个开源项目；
> - 固定 commit / version（能固定时）；
> - 复用了哪些代码或设计；
> - 为 ELF2 做了哪些适配；
> - 哪些部分是自己实现。
>
> ## 10.3 最终面试主线
>
> 不只讲“部署了 YOLO”。
>
> 推荐：
>
> ```text
> 1. 原始 YOLOv5 Demo 的问题
>    OpenCV CPU 预处理 / memcpy / 历史帧积压 / 音频阻塞 / 无 ASR
>
> 2. RK3588 视觉硬件化
>    RGA + DMA Zero-Copy + NPU multi-context
>
> 3. NPU 算子级分析
>    Operator Profile + SiLU/ReLU 开源复现
>    用 ConvExSwish / Sigmoid / MAC 利用率解释硬件差异
>
> 4. 系统级性能优化
>    CPU/NPU governor + A76/A55 affinity + DDR + CPUIdle
>
> 5. 多模态交互
>    ALSA + VAD + SenseVoice + Priority TTS
>
> 6. 道路安全业务
>    SceneState + SafetyEventEngine + 用户主动问询
>
> 7. RK3588 媒体能力
>    MPP H.264 硬编码 + 本地录像 + PC 实时推流
>
> 8. 数据证明
>    Phase benchmark + Final benchmark 证明优化收益和模块共存能力
> ```
>
> ---
>
> # 建议优先执行顺序
>
> 不按 Day，以收益和依赖关系排序：
>
> ```text
> Phase 1  RGA + Latest Frame                  已完成
> Phase 2  DMA / Zero-Copy                    已完成
> Phase 3  NPU worker / multi-context         已完成
> Phase 4  Operator Profile + SiLU/ReLU
> Phase 5  CPU/NPU/DDR/CPUIdle 系统调优
> Phase 6  Audio I/O + VAD + SenseVoice ASR
> Phase 7  SafetyEvent + SceneState + 多模态协同
> Phase 8  MPP H.264 Record + PC Stream
> Phase 9  Final Integration
> Phase 10 最终工程整理
> ```
>
> Phase 8 与语音 / SafetyEvent 没有强依赖，可以并行开发；但最终必须在 Phase 9 验证 MPP 不会阻塞 AI 主链路。
>
> ---
>
> # Phase 之间的依赖关系
>
> ```text
> Phase 1 → Phase 2 → Phase 3
>                       │
>                       ├→ Phase 4
>                       │
>                       └→ Phase 5
>
> Phase 5 → Phase 6 → Phase 7
>
> Phase 3 ─────────────→ Phase 8
>
> Phase 4 + Phase 5 + Phase 7 + Phase 8
>                 ↓
>              Phase 9
>                 ↓
>              Phase 10
> ```
>
> ---
>
> # Phase 11：双路异构摄像头协同感知 + 事件级软同步
>
> > **前置状态**：Phase 1~10 及本文件此前全部计划内容均已开发完成。Phase 11 以当前最终版本作为不可回退的功能基线，只做“双路摄像头扩展”；前面各 Phase 的架构、模型、性能配置、ASR/TTS、SafetyEvent、MPP、启动脚本和文档体系不重新设计。
> >
> > **新增硬件**：在现有 OV13855 前向摄像头之外加入已经在 ELF2 实机验证可用的 Microdia USB UVC 摄像头。USB 摄像头使用稳定 `by-id` 路径：
> >
> > ```text
> > /dev/v4l/by-id/usb-DL-210722_Integrated_Camera-video-index0
> > ```
> >
> > 已验证输入能力为 MJPEG，当前稳定测试配置为 `1280×720 @ 30 FPS`。Phase 11 不再尝试已验证失败的 ffmpeg / mpv / v4l2-ctl 采集路径，优先复用已经跑通的 GStreamer UVC 链路。
>
> ## 目标
>
> 在**不把项目重写成双目视觉、不新增训练任务、不破坏 Phase 1~10 主链路**的前提下，将当前单摄像头系统扩展为：
>
> ```text
> OV13855 / FRONT
> → 前向远景、道路语义风险
>
> USB UVC / NEAR
> → 近场、脚下前方视野补充
>
> 两路独立采集
> → 统一时基
> → Shared NPU Worker Pool
> → Per-Channel SceneState
> → Multi-Camera Event Fusion
> → SafetyEventEngine
> → Priority TTS / ASR Query
> ```
>
> 项目故事统一定义为：
>
> > **面向盲人道路安全的异构双摄像头远近视场协同感知。** 单摄像头固定视场存在近场盲区，因此使用 OV13855 负责前向远景语义感知，USB UVC 负责近场视野补充；针对 MIPI Sensor 与 USB UVC 在时钟、启动相位和采集链路上的天然不同步，系统使用统一单调时钟、帧时间窗统计和事件时间窗完成软件时序管理，并在事件层而不是像素层完成融合。
>
> **明确不做：**
>
> ```text
> × 不把两路摄像头包装成 Stereo Camera
> × 不做视差 / 双目深度 / 三角测距
> × 不做像素级特征融合 / BEV / Cross-Attention
> × 不做跨摄像头 ReID / 复杂目标关联
> × 不新增 YOLO 训练、台阶/坑洞专用模型
> × 不要求 USB UVC 支持外部 Trigger
> × 不修改 BSP 做硬件 FSYNC
> ```
>
> 原因：当前 USB UVC 摄像头通常没有外部 Trigger 输入，而且盲人避障的最终融合单位是“安全事件”，不是严格同曝光时刻的像素对。Phase 11 的完成目标为 **L2 事件级软同步**；`FramePairSynchronizer` 用来测量和诊断帧级时间差，不作为 SafetyEventEngine 的强依赖。
>
> ## 11.1 设计原则
>
> 1. **现有主链路优先**：Phase 1~10 已完成的 RGA、Zero-Copy、NPU worker、SceneState、SafetyEvent、ASR/TTS、MPP 等均继续复用。
> 2. **Freshness First**：双摄加入后不追求“每路 30 FPS 全部推理”，继续坚持 Latest Frame；NPU 跟不上时丢旧帧，不堆 FIFO。
> 3. **Shared NPU Pool**：两路摄像头共享现有 RKNN worker pool，不为每个摄像头再复制一套 NPU context / thread pool。
> 4. **Per-Channel State**：检测结果先按摄像头角色形成独立 SceneState，再进入事件融合；不在检测框层强行把两个不同视角的目标配成同一个对象。
> 5. **软同步分两层**：
>
> ```text
> Frame Sync / 诊断层
> → CLOCK_MONOTONIC + 33 ms nearest-frame window
>
> Event Fusion / 业务层
> → 100~200 ms event window，默认从 150 ms 开始实测
> ```
>
> 6. **可降级**：USB 摄像头不可用时，系统必须退化为现有 FRONT 单摄模式，不能让安全主链路启动失败。
>
> ## 11.2 Phase 11 最终架构
>
> ```text
>                        RK3588 / ELF2
>                              │
>              ┌───────────────┴────────────────┐
>              │                                │
>     OV13855 / FRONT                    USB UVC / NEAR
>      /dev/video11                      stable by-id path
>              │                                │
>        V4L2 / RKISP                  GStreamer / UVC MJPEG
>              │                                │
>       CaptureThread 0                  CaptureThread 1
>              │                                │
>       host_pts_ns /                    host_pts_ns /
>       driver_pts_ns                    driver_pts_ns
>              │                                │
>       LatestFrame[0]                   LatestFrame[1]
>              └───────────────┬────────────────┘
>                              │
>                    Camera-Aware Scheduler
>                    / freshness + fairness
>                              │
>                       Existing RGA Path
>                              │
>                    Existing RKNN Zero-Copy
>                              │
>                   Shared NPU Worker Pool
>                              │
>                    DetectionPacket
>                 camera_id / role / pts
>              ┌───────────────┴────────────────┐
>              │                                │
>     SceneState[FRONT]                SceneState[NEAR]
>              └───────────────┬────────────────┘
>                              │
>                 MultiCameraEventFusion
>                              │
>                    SafetyEventEngine
>                       ├──────────────→ Priority TTS
>                       │
>                       └← CommandRouter ← ASR
> ```
>
> 另保留一条**非阻塞诊断旁路**：
>
> ```text
> LatestFrame[FRONT] ─┐
>                     ├→ FramePairSynchronizer
> LatestFrame[NEAR] ──┘      window ≈ 33 ms
>                              ↓
>                    pair_delta / match / drop stats
> ```
>
> `FramePairSynchronizer` 的输出主要用于：
>
> - 证明两路采集链路存在时间差；
> - 量化软同步后的 `pair_delta_ms`；
> - Debug 双画面时显示当前匹配质量；
> - 为后续真正需要帧级融合的功能保留接口。
>
> **SafetyEventEngine 不等待 Pair 才工作。** 任一路检测到高优先级风险，都可以立即产生事件。
>
> ## 11.3 双路采集与 Camera Abstraction
>
> ### 11.3.1 CameraConfig
>
> 将摄像头从“单个硬编码设备”提升为最小配置结构：
>
> ```text
> camera_id
> role            # FRONT / NEAR
> name
> device
> backend         # v4l2 / gstreamer
> width
> height
> fps
> pixel_format
> enabled
> ```
>
> 默认配置：
>
> ```text
> FRONT
>   device  = /dev/video11
>   role    = FRONT
>   backend = existing V4L2 path
>
> NEAR
>   device  = /dev/v4l/by-id/usb-DL-210722_Integrated_Camera-video-index0
>   role    = NEAR
>   backend = GStreamer UVC path
>   input   = MJPEG 1280x720@30
> ```
>
> USB 摄像头程序内**不使用 `/dev/video21` 作为最终配置**，避免重启或换 USB 口后编号变化。
>
> ### 11.3.2 USB UVC 接入
>
> 以已经实机跑通的链路为基础：
>
> ```text
> v4l2src
> → image/jpeg 1280x720@30
> → jpegdec
> → videoconvert
> → raw frame
> → appsink / program capture adapter
> ```
>
> C++ 内优先使用：
>
> ```text
> GStreamer appsink
> or
> OpenCV VideoCapture + GStreamer backend
> ```
>
> 哪一种能在当前 ELF2 环境稳定得到 raw frame 就使用哪一种，不再为“统一接口形式”重写一套 UVC 驱动。
>
> `appsink` 输出格式以实机稳定协商结果为准，优先让后续 RGA adapter 接受 NV12 / BGR / RGB 中已有支持的格式；不为了 USB 路径重新引入大规模 CPU 图像处理。
>
> ### 11.3.3 双 CaptureThread
>
> 两路各自拥有独立采集线程和 Latest Frame：
>
> ```text
> CaptureThread(FRONT) → LatestFrame[FRONT]
> CaptureThread(NEAR)  → LatestFrame[NEAR]
> ```
>
> 禁止：
>
> ```text
> Camera A DQBUF
> → 等 Camera B
> → 两路同时提交
> ```
>
> 因为这会让较慢的一路反压另一条安全链路。
>
> ## 11.4 FramePacket 与统一时间基
>
> 在现有 `FramePacket` / frame metadata 上补充最小字段：
>
> ```cpp
> camera_id
> camera_role
> frame_id
>
> host_pts_ns
> driver_pts_ns
>
> capture_done_ns
> inference_start_ns
> result_ns
> ```
>
> 统一跨路软件时基：
>
> ```cpp
> clock_gettime(CLOCK_MONOTONIC, ...)
> ```
>
> 在每路成功取得一帧后立即记录：
>
> ```text
> host_pts_ns
> ```
>
> `v4l2_buffer.timestamp` / driver timestamp 继续保留为：
>
> ```text
> driver_pts_ns
> ```
>
> 但它只用于诊断，**不把 driver timestamp 直接解释成两颗 Sensor 的真实曝光开始时间**。
>
> 必须在代码和文档中明确：
>
> ```text
> frame_id 相同       ≠ 同一曝光时刻
> DQBUF 到达时间相近 ≠ 同一曝光时刻
> host soft timestamp = 软件事件对齐依据
> hardware trigger    = 真正曝光同步方案，但本项目当前不需要
> ```
>
> ## 11.5 FramePairSynchronizer：帧级软同步诊断
>
> 复用 `multi_camera_sync.md` 中已经调研的 ApproximateTime / 时间窗口思想，实现轻量：
>
> ```text
> FramePairSynchronizer
> queue_size = 4
> pair_window_ms = 33
> ```
>
> 核心规则：
>
> ```text
> 对一侧候选帧 S
> 在另一侧短 deque 中寻找
>     argmin |S.host_pts - F.host_pts|
>
> 若 |Δt| <= pair_window
> → MATCH
>
> 已确认过旧、未来不可能再匹配
> → DROP
>
> 尚可能等到候选
> → WAIT
> ```
>
> 记录：
>
> ```text
> matched
> drop_front
> drop_near
> pair_match_rate
> pair_delta_ms P50/P95/P99
> max_pair_delta_ms
> ```
>
> **重要：**
>
> - `pair_window_ms=33` 是第一版参数，不假设它一定最优；
> - 可用 16 / 33 / 50 ms 做非常短的 A/B；
> - Pair 失败不阻塞 Detection / SafetyEvent；
> - 不为了提高 match rate 无限扩大窗口。
>
> ## 11.6 Shared NPU Worker Pool 与双路调度
>
> 当前 NPU worker / multi-context 已在 Phase 3 完成，Phase 11 只做 Camera-aware 扩展。
>
> 推理任务增加：
>
> ```text
> camera_id
> camera_role
> frame_id
> host_pts_ns
> ```
>
> 主路径：
>
> ```text
> LatestFrame[FRONT] ─┐
>                     ├→ Shared Scheduler → Existing NPU Workers
> LatestFrame[NEAR]  ─┘
> ```
>
> 第一版调度策略保持简单：
>
> ```text
> ready-camera round-robin
> + latest-frame only
> + idle/shortest-worker-queue first（已有能力则直接复用）
> ```
>
> 要求：
>
> - 不复制两套 NPU thread pool；
> - 不把同一帧重复提交给 3 个 worker；
> - FRONT / NEAR 都不能长期 starvation；
> - 推理速度不足时降低“被处理帧率”，而不是让队列积压；
> - 每路分别统计 `processed_fps / Frame Age / overwritten`。
>
> 如果双路输入总吞吐高于 NPU 可持续吞吐，则通过配置限制每路 inference cadence，例如：
>
> ```text
> infer_fps_front
> infer_fps_near
> ```
>
> 参数由 Phase 11 benchmark 决定，不预设“两路都必须 30 FPS”。
>
> ## 11.7 Per-Channel SceneState
>
> 当前单路：
>
> ```text
> Detection → SceneState
> ```
>
> 扩展为：
>
> ```text
> DetectionPacket(camera_role=FRONT)
> → SceneState[FRONT]
>
> DetectionPacket(camera_role=NEAR)
> → SceneState[NEAR]
> ```
>
> 两路职责：
>
> ### FRONT / OV13855
>
> 继续负责现有道路主语义：
>
> ```text
> person
> bicycle
> motorcycle
> car
> bus
> truck
> traffic light
> 以及当前 SafetyEventEngine 已支持的其他类别
> ```
>
> 交通灯颜色等现有逻辑默认只作用在 FRONT。
>
> ### NEAR / USB UVC
>
> 负责补充身体前方近场视野。
>
> 第一版仍使用当前检测模型已有类别，重点判断：
>
> ```text
> 近场 ROI 内是否存在可检测障碍
> 目标是否进入底部 / 中央危险区域
> 是否需要升级事件优先级
> ```
>
> 不声明当前模型能够识别它没有训练过的：
>
> ```text
> 台阶
> 坑洞
> 路沿
> 可行走区域
> ```
>
> 这些只放后续 Backlog。
>
> ### 每路 CameraParams
>
> 当前若仍存在单目尺寸估距 / 焦距参数，必须从全局单份参数改成：
>
> ```text
> CameraParams[FRONT]
> CameraParams[NEAR]
> ```
>
> USB 摄像头没有完成独立标定时：
>
> ```text
> 可以播报“近处有障碍”
> 不播报未经标定的精确米数
> ```
>
> 避免直接复用 OV13855 焦距参数造成错误距离。
>
> ## 11.8 MultiCameraEventFusion：事件级融合
>
> **这是 Phase 11 真正的业务融合点。**
>
> 输入：
>
> ```text
> SafetyCandidate from FRONT
> SafetyCandidate from NEAR
> ```
>
> 每个候选至少带：
>
> ```text
> camera_role
> event_type
> class
> risk_level
> timestamp_ns
> confidence
> optional distance / ROI risk
> ```
>
> 第一版事件融合窗口：
>
> ```text
> event_fusion_window_ms = 150
> ```
>
> 允许在：
>
> ```text
> 100 / 150 / 200 ms
> ```
>
> 中用短场景选一个稳定值。
>
> 最小融合规则：
>
> | FRONT | NEAR | 输出 |
> |---|---|---|
> | 有风险 | 无风险 | 沿用 FRONT 事件，例如“前方有车辆” |
> | 无风险 | 有风险 | 生成 NEAR 事件，例如“近处有障碍” |
> | 有风险 | 有风险 | 合并为一个更高优先级事件，例如“前方和近处均有障碍，请注意” |
> | 两路短时间重复同类提示 | - | cooldown / event_id 去重，避免连续重复 TTS |
>
> **不要求**判断两个摄像头检测到的 `person/car` 是否为物理世界中的同一个实例。
>
> 事件优先级继续复用 Phase 7 已完成的 Priority TTS / SafetyEvent 机制，不再新建一套播报服务。
>
> ## 11.9 ASR / TTS 双视角交互
>
> 在现有 CommandRouter 上只增加少量明确指令，不做自由对话：
>
> ```text
> “前面有什么”
> → SceneState[FRONT].latest_summary()
>
> “脚下有什么” / “近处有什么”
> → SceneState[NEAR].latest_summary()
>
> “周围安全吗”
> → MultiCameraEventFusion.latest_summary()
>
> “有没有车”
> → 优先查询 FRONT road state
> ```
>
> 自动危险播报仍然高于普通问询回答。
>
> TTS 文案必须体现视角角色：
>
> ```text
> FRONT → “前方……”
> NEAR  → “近处……” / “脚下前方……”
> FUSED → “前方和近处……”
> ```
>
> 不让用户误以为系统完成了双目精确三维定位。
>
> ## 11.10 Demo / Debug 可视化
>
> 为了让双摄效果能够直接观察，增加一个**仅 Debug 模式启用**的双画面视图：
>
> ```text
> ┌────────────────────┬────────────────────┐
> │ FRONT / OV13855    │ NEAR / USB UVC     │
> │ bbox / role        │ bbox / role        │
> │ FPS / Frame Age    │ FPS / Frame Age    │
> └────────────────────┴────────────────────┘
>
> sync:
> pair_delta = xx ms
> pair_state = MATCH / WAIT / DROP
> ```
>
> 提供：
>
> ```text
> --dual-display
> --headless
> ```
>
> Benchmark 默认 `--headless`，避免 VNC / `imshow` 影响性能结果。
>
> Debug 画面只用于：
>
> - 展示远景 + 近景视场互补；
> - 观察两路检测；
> - 观察 pair delta；
> - 录制演示素材。
>
> 不允许 Debug composite 成为 AI 主链路的前置步骤。
>
> ## 11.11 配置化
>
> 在现有 `config/default.yaml` 或当前配置系统增加最小字段：
>
> ```yaml
> cameras:
>   - id: 0
>     role: front
>     device: /dev/video11
>     enabled: true
>   - id: 1
>     role: near
>     device: /dev/v4l/by-id/usb-DL-210722_Integrated_Camera-video-index0
>     enabled: true
>
> multi_camera:
>   pair_window_ms: 33
>   pair_queue_size: 4
>   event_fusion_window_ms: 150
>   dual_display: false
> ```
>
> 如果 benchmark 需要限制每路推理速率，再补：
>
> ```text
> infer_fps_front
> infer_fps_near
> ```
>
> 单摄兼容模式必须继续存在：
>
> ```text
> cameras[NEAR].enabled = false
> ```
>
> 即可恢复 Phase 10 的现有最终主链路。
>
> ## 11.12 日志与可观测性
>
> Phase 11 不重新造一套大型监控框架，继续复用现有 benchmark / reports 体系。
>
> 新增字段至少包括：
>
> ```text
> camera_id
> camera_role
> frame_id
> host_pts_ns
> driver_pts_ns
> capture_latency
> preprocess_latency
> inference_latency
> result_latency
> frame_age
> overwritten
> ```
>
> 同步日志：
>
> ```text
> pair_front_frame
> pair_near_frame
> pair_delta_ms
> pair_state
> ```
>
> 事件日志：
>
> ```text
> event_id
> source_camera
> event_type
> risk_level
> event_timestamp
> fused / non_fused
> tts_timestamp
> ```
>
> 输出：
>
> ```text
> reports/
> ├── phase11_summary.txt
> ├── phase11_metrics.csv
> ├── phase11_raw.log
> ├── phase11_sync.csv
> └── phase11_events.log
> ```
>
> ## 11.13 Phase 11 开发顺序
>
> Phase 11 虽然包含多个领域，但**不拆成 Phase 12/13**。内部按下面顺序一次做完：
>
> ```text
> 1. 冻结 Phase 10 final baseline
>    ↓
> 2. USB by-id + GStreamer 程序内稳定取帧
>    ↓
> 3. CameraConfig / FramePacket / 双 CaptureThread
>    ↓
> 4. 两路 Latest Frame + CLOCK_MONOTONIC 打戳
>    ↓
> 5. FramePairSynchronizer + sync metrics
>    ↓
> 6. Camera-aware Shared NPU Scheduler
>    ↓
> 7. Per-Channel SceneState
>    ↓
> 8. MultiCameraEventFusion
>    ↓
> 9. ASR query + Priority TTS 接入
>    ↓
> 10. Debug dual display
>    ↓
> 11. A/B benchmark + fault smoke
>    ↓
> 12. 文档、日志、最终 Phase 11 summary 收口
> ```
>
> 每一步先保证功能正确，再进入下一步；如果某一步造成现有 FRONT 主链路明显 regression，优先回退该局部实现，而不是修改 Phase 1~10 已完成架构。
>
> ## 11.14 Phase Test
>
> 统一入口：
>
> ```bash
> ./tools/bench.sh --phase 11 --duration 15
> ```
>
> Phase 11 的性能 smoke 分成三个短模式，整体仍保持简短：
>
> ```text
> A. SINGLE_FINAL
>    当前 Phase 10 单 OV13855 最终版本
>
> B. DUAL_CAPTURE
>    OV13855 + USB 同时采集
>    仅 FRONT 进入 AI
>
> C. DUAL_AI_FUSION
>    OV13855 + USB 同时采集
>    两路共享 NPU
>    Per-Channel SceneState
>    Event Fusion 开启
> ```
>
> 可以每种约 5 秒，或根据现有 bench 框架拆成独立 10~15 秒短测，但统计口径必须一致。
>
> 另做一个不计入性能数字的业务 smoke：
>
> ```text
> FRONT 放置道路目标
> +
> NEAR 放置近场目标
> +
> 触发“前面有什么 / 近处有什么 / 周围安全吗”
> +
> 检查 Priority TTS 和融合事件
> ```
>
> ## 11.15 Benchmark
>
> ### 每路性能
>
> ```text
> FRONT capture FPS
> NEAR capture FPS
>
> FRONT processed FPS
> NEAR processed FPS
>
> FRONT preprocess P50/P95
> NEAR preprocess P50/P95
>
> FRONT inference P50/P95
> NEAR inference P50/P95
>
> FRONT E2E P50/P95
> NEAR E2E P50/P95
>
> FRONT Frame Age P50/P95
> NEAR Frame Age P50/P95
>
> FRONT overwritten
> NEAR overwritten
> ```
>
> ### 双路调度 / 系统资源
>
> ```text
> worker task count by camera
> scheduler starvation count
> NPU load / frequency
> CPU per-core utilization
> CPU frequency
> RSS
> temperature
> USB decode / capture CPU cost（能统计则记录）
> ```
>
> ### 同步
>
> ```text
> pair_match_rate
> pair_delta_ms P50/P95/P99
> pair_drop_front
> pair_drop_near
> ```
>
> Pair 指标是工程诊断指标，不作为像素级同步能力宣传。
>
> ### 事件
>
> ```text
> camera event → fusion latency
> fused event count
> duplicate suppressed count
> danger → TTS start latency
> ASR query → TTS start latency
> ```
>
> ## 11.16 Fault / Degrade Smoke
>
> 至少验证：
>
> ```text
> USB 摄像头未插入
> → FRONT 单摄主链路仍能启动
>
> USB capture 失败
> → 不阻塞 OV13855 / NPU / SafetyEvent
>
> NEAR inference 跟不上
> → Latest Frame 覆盖旧帧，不无限积压
>
> Debug/VNC 关闭
> → headless 仍正常
>
> 程序退出
> → 两路 capture / GStreamer / NPU 资源正确释放
> ```
>
> 自动热插拔重连如果已有通用能力可直接复用；否则不作为 Phase 11 必须项，允许记录为 Backlog。
>
> ## 11.17 自动验收建议
>
> Phase 11 完成门：
>
> ```text
> DUAL_CAPTURE_PASS
>   两路摄像头均能持续取帧
>   + USB 使用稳定 by-id
>   + 无无限队列 / 无死锁
>
> DUAL_AI_PASS
>   FRONT / NEAR 均有实际 NPU task
>   + 无长期 starvation
>   + Latest Frame 生效
>
> SYNC_OBSERVABLE_PASS
>   host monotonic timestamp 已统一
>   + pair_delta / match / drop 可量化
>   + 不把 soft timestamp 宣传成 exposure sync
>
> EVENT_FUSION_PASS
>   FRONT-only / NEAR-only / 双路同时风险三类场景均可生成合理事件
>   + 短时间重复播报能去重
>   + Priority TTS 继续工作
>
> MULTIMODAL_QUERY_PASS
>   “前面有什么”
>   “近处有什么”
>   “周围安全吗”
>   可以分别读取正确状态
>
> FALLBACK_PASS
>   USB 不可用时可退化为现有单摄系统
>   + 不影响 Phase 10 已完成功能
> ```
>
> 性能回归判断：
>
> ```text
> 以 SINGLE_FINAL 为 baseline。
>
> 若 DUAL_AI_FUSION 下 FRONT E2E P95
> 相对 SINGLE_FINAL 回退 > 15%：
>   先降低 NEAR inference cadence
>   或调整 camera scheduling；
>
> 调整后仍 > 15%：
>   标记 PERF_WARN，
>   默认配置可采用“FRONT 高频 + NEAR 低频事件补充”，
>   不允许为了双摄吞吐牺牲主安全链路实时性。
> ```
>
> `pair_match_rate` 不作为 Phase 11 的硬失败条件；事件级 L2 同步是否可用，以最终 SafetyEvent 行为和事件时延为准。
>
> 最终：
>
> ```text
> PHASE11_PASS =
>   DUAL_CAPTURE_PASS
>   && DUAL_AI_PASS
>   && SYNC_OBSERVABLE_PASS
>   && EVENT_FUSION_PASS
>   && MULTIMODAL_QUERY_PASS
>   && FALLBACK_PASS
> ```
>
> ## 11.18 文档收口
>
> Phase 11 完成后一次性更新：
>
> ```text
> README.md
> docs/architecture.md
> docs/benchmark.md
> docs/open_source_adoption.md
> multi_camera_sync.md
> usb_show.md（仅在实际程序调用方式与当前验证记录发生变化时补充）
> ```
>
> 建议新增：
>
> ```text
> docs/multi_camera_phase11.md
> ```
>
> 内容固定包括：
>
> ```text
> 1. 为什么单摄存在近场视野盲区
> 2. 为什么 OV13855 + UVC 天然不同步
> 3. exposure sync / timestamp sync / frame matching 的区别
> 4. 为什么本项目选事件级软同步而不是硬件 trigger
> 5. FRONT / NEAR 的职责
> 6. Shared NPU Pool 和 Latest Frame 架构
> 7. FramePairSynchronizer 的算法与统计结果
> 8. MultiCameraEventFusion 规则
> 9. 单摄 vs 双摄 A/B benchmark
> 10. 当前局限与后续可扩展方向
> ```
>
> `open_source_adoption.md` 继续记录：
>
> - GStreamer / V4L2 UVC 接入来源；
> - `AlertGateway` 的 multi-channel / channel_id / timestamp 思路；
> - ApproximateTime / window matching 的参考来源；
> - 哪些代码是现有 Phase 复用；
> - 哪些是本项目新增的 ELF2 双摄适配与 Event Fusion。
>
> ## 11.19 Phase 11 最终可讲主线
>
> Phase 1~10 原有项目主线全部保留，Phase 11 在其后增加一个新的系统亮点：
>
> ```text
> 单摄问题
>   固定视场导致近场盲区
>        ↓
> 异构双摄
>   OV13855 FRONT + USB UVC NEAR
>        ↓
> 多相机时序问题
>   不同 sensor clock / 启动相位 / MIPI 与 UVC 采集路径
>        ↓
> 软件时序管理
>   CLOCK_MONOTONIC
>   + Latest Frame
>   + 33ms FramePairSynchronizer
>        ↓
> RK3588 资源复用
>   两路共享 RGA / Zero-Copy / NPU Worker Pool
>        ↓
> 业务层融合
>   Per-Channel SceneState
>   + 100~200ms Event Fusion
>        ↓
> 盲人交互
>   自动危险播报
>   + “前面 / 近处 / 周围”语音问询
>        ↓
> 数据证明
>   单摄 / 双摄 A-B
>   + pair jitter
>   + Frame Age
>   + NPU / CPU
>   + danger→speech latency
> ```
>
> 推荐最终描述：
>
> > 在已完成的 RK3588 低时延视觉、ASR/TTS 与 SafetyEvent 系统上进一步扩展 OV13855 + USB UVC 异构双摄，针对多相机天然不同步问题建立统一单调时钟与窗口配对统计，并通过 Shared NPU Worker Pool、Per-Channel SceneState 和事件级时序融合实现前向远景与近场盲区协同感知；在不引入高成本双目像素融合的情况下扩大道路风险覆盖范围，并用单摄/双摄 A-B、Frame Age、同步抖动和事件播报延迟证明系统实时性。
>
> ---
>
> # Phase 11 完成后的项目状态
>
> ```text
> Phase 1~10：已完成的单摄 RK3588 多模态道路安全系统
>          +
> Phase 11：异构双摄远近视场协同感知
>          ↓
> Final System
> ```
>
> Phase 11 完成后，本轮计划直接收口；不自动继续增加 Phase 12。后续只有在明确需要像素级双目、第二颗可 Trigger MIPI Sensor、深度 / segmentation / VLM 等新目标时，才另开新的独立计划。
