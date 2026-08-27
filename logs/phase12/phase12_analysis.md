# Phase12：FPS × NPU核心数矩阵与原因分析

## 1. 既有Phase审计

- Phase3 已经比较单路固定 30 FPS 下的 1/2/3 worker：吞吐约 28 FPS 不变，1 worker 延迟最低。
- Phase4 研究 SiLU/ReLU 和逐算子 profile，没有改变输入 FPS 或 context 数量。
- Phase5 研究 CPU/NPU governor、DDR、CPUIdle 和 CPU affinity，没有 FPS×核心数矩阵。

Phase12 不是重复 Phase4/5，而是在 Phase3 的单一输入点上补全负载矩阵。

## 2. 实验设计

固定 YOLOv5s、RGA、RKNN zero-copy、Latest Frame、摄像头和 1 GHz NPU，只改变：

```text
FRONT/NEAR FPS上限：5/5、15/15、30/5、30/15、30/30
worker/context数量：1、2、3
```

15 个 case 全部 `workers_drained=1`、推理/预处理失败为 0。FPS 字段是上限，实际 FPS 以日志为准；
15 FPS 档受到 30 Hz 输入的离散帧周期和当前时间门限量化影响，实测约 10–14 FPS。

完整表见 [matrix_results.md](matrix_results.md)，原始证据在 `matrix/`。

## 3. 矩阵主要结果

| FPS限制 | 1 worker | 2 worker | 3 worker | 结论 |
|---|---|---|---|---|
| 5/5 | 约4.8/4.1 FPS；Frame Age P95 37/38 ms | 吞吐相同；29/30 ms | 与2核接近 | 2核消除双路突发串行等待，3核无收益 |
| 15/15 | 约13.6/10.1 FPS；Frame Age 54/50 ms | 约13.8/10.3；29/30 ms | 与2核接近 | 平均负载不高，但两路并发需要2个服务台 |
| 30/5 | 约28.4/4.1；Frame Age 50/49 ms | 29/31 ms | 与2核接近 | 2核足够，第三核只摊薄负载 |
| 30/15 | 1核覆盖23帧，复测覆盖37帧 | 零覆盖，29/30 ms | 与2核接近 | 输入越过单核有效容量，第二核是必要条件 |
| 30/30 | 1核仅18.3/17.6 FPS、覆盖127帧 | 约28.4/28.5 FPS | 约28.4/28.7 FPS | 2核恢复吞吐；3核改善高负载尾延迟 |

30/30 边界复测：

```text
2 worker: FRONT/NEAR queue P95 = 2.79/9.06 ms
          FRONT/NEAR Frame Age P95 = 31.74/37.64 ms

3 worker: FRONT/NEAR queue P95 = 0.08/0.10 ms
          FRONT/NEAR Frame Age P95 = 28.99/30.43 ms
```

Phase11 此前三轮交错重复也得到同方向结果：NEAR Frame Age P95 由 37.969 降至 29.695 ms。

## 4. 原因与日志验证

### 4.1 多核受任务到达率限制

本模型单帧 inference P95 约 26–28 ms，单 context 理论服务率约 36–38 FPS。若两路实际任务
到达率远低于该值，增加 context 不会增加输入帧，只会让每个核心更空闲。

证据：30/5 下 1/2/3 worker 实际吞吐都约 32.5 FPS；3核没有额外帧可处理。

### 4.2 平均FPS低不代表没有瞬时并发

两颗摄像头会在相近时间交付帧。5/5 复测按 host timestamp 分桶：

```text
1 worker，跨路到达间隔 <=15 ms：queue wait P50/P95 = 23.65/24.53 ms
1 worker，普通样本：                  queue wait P50/P95 = 0.07/3.34 ms
2 worker，突发样本：                 queue wait P50/P95 = 0.07/0.08 ms
```

所以低 FPS 时第二核的价值是消除 head-of-line blocking，而不是提高平均吞吐。

### 4.3 多context并行帧，不会自动缩短单帧

本项目为每个 worker 创建独立 RKNN context 并分别绑定 Core0/1/2；每帧只交给一个 context。
矩阵中 1/2/3 worker 的单帧 inference P95 始终约 26–28 ms，新增核心提升的是同时处理不同帧
的能力，不是把同一帧计算时间除以核心数。

### 4.4 饱和后Latest Frame会保护新鲜度而牺牲吞吐

30/15 和 30/30 的总到达率超过单 worker 有效服务能力后，FRONT 槽被覆盖 23–127 次；这不是
无界积压，而是 Latest Frame 的预期过载策略。增加到 2 worker 后所有提交帧均完成。

### 4.5 超过所需并行度后收益递减

5/5、15/15、30/5 和 30/15 中，2 worker 已经覆盖吞吐与瞬时并发，3 worker 几乎不改变
FPS 和 P95，却把 RSS 从约 129 MB 增加到约 171 MB。只有 30/30 高负载和不利采集相位下，第三核
才通过额外 headroom 稳定降低尾延迟。

### 4.6 模型和共享内存系统限制线性扩展

Phase4 profile 显示多个热点算子的 `TotalCycles` 由 `DDRCycles` 而不是 `NPUCycles` 决定，
Concat 等算子 NPUCycles 为 0 但仍产生 DDR 开销。更多 context 共享 DDR、DMA 和 CPU 提交路径，因此
核心数增加不保证单帧线性加速。

ELF2 当前 BSP 没有 `/sys/kernel/debug/rknpu/mm`，无法确认 RKNPU SRAM 是否启用，相关检查
日志为 `No such file or directory`；SRAM 影响在本阶段标记为 **UNVERIFIED**。RSS 增长则已
直接证明每个额外 context 有明确内存成本。

## 5. 外部资料与本机结果对应

1. Rockchip 官方用户指南明确指出：多核适合计算量大的网络；小网络收益小，核心切换需要
   CPU 介入，甚至可能退化。本机低负载 3 worker 无收益与此一致：
   [Rockchip RKNPU User Guide](https://lo01.g77k.com/aeb/docs/en/Common/NPU/rknpu2/02_Rockchip_RKNPU_User_Guide_RKNN_SDK_V2.0.0beta0_EN.pdf)。
2. 官方 C API 把 core mask 定义为运行位置选择，`rknn_outputs_get` 仍会阻塞等待该 context 完成；
   API 本身不创造输入并行：
   [rknn_api.h](https://github.com/airockchip/rknpu2/blob/master/runtime/RK3588/Linux/librknn_api/include/rknn_api.h)。
3. 官方 benchmark 要求固定 CPU/DDR/NPU 频率并显式比较 core mask，说明核心数结论必须在受控
   环境测量：
   [rknn_benchmark](https://github.com/airockchip/rknn-toolkit2/tree/master/rknpu2/examples/rknn_benchmark)。
4. go-rknnlite 使用多个 runtime 组成 pool，并明确说明 runtime 越多内存越大、超过一定数量后
   收益递减；这与本机 RSS 增长和 2→3 核分区结果一致：
   [go-rknnlite pool](https://github.com/swdee/go-rknnlite)。
5. 开源 RK3588 YOLO 工程同样通过多线程/context 池提高并发，并提醒需要处理结果乱序：
   [rk3588-yolo-demo](https://github.com/kaylorchen/rk3588-yolo-demo)。
6. Rockchip SRAM 说明指出 SRAM 用于降低 RKNPU 的 DDR 读写压力，支持"内存带宽会限制扩展"的
   机制解释；但本板节点缺失，不能把上游能力写成本板已启用：
   [RK3588 NPU SRAM usage](https://github.com/rockchip-linux/rknpu2/blob/master/doc/RK3588_NPU_SRAM_usage.md)。
7. Rockchip 旧驱动社区 issue 报告多 context/core mask 曾触发内核问题，说明结论与 runtime/
   driver 版本相关。本机 API 1.5.1b22、driver 0.9.6 完成全部 case 且无错误：
   [RKNPU driver issue #329](https://github.com/rockchip-linux/kernel/issues/329)。
8. Radxa 社区的 RK3588 实践也报告"让单个 YOLO context 使用组合三核"扩展有限；这与
   "单帧不变、应使用独立 context 池并提供足够输入并行"的本机结论一致：
   [Radxa Community: YOLOv8 detection](https://forum.radxa.com/t/best-option-for-yolov8-object-detection/20531)。

## 6. 最终结论

核心数选择应由"实际到达率 + 突发并发度 + 尾延迟目标"决定：

```text
单路或总负载低、只关心吞吐       → 1 worker
双路低/中负载，需要消除成对突发   → 2 workers
双路接近30+30且重视P95新鲜度      → 3 workers
```

Phase11 的最终 3-worker、双路 30 FPS 配置属于第三种情况：三核均衡是结果，NEAR Frame Age
P95 稳定改善才是采用它的理由。不得通过重复提交同一帧来制造 NPU 利用率。

## 7. 已知限制

- 15 FPS 配置是上限而非精确节拍，当前时间门限受 30 Hz 离散帧周期影响。
- debugfs load 更新粒度较粗，结论同时使用 worker 任务数和端到端指标交叉验证。
- SRAM 状态因 BSP 节点缺失而未验证。
- 本结论只适用于当前 YOLOv5s、RKNN API 1.5.1b22、driver 0.9.6 和 ELF2 系统。
