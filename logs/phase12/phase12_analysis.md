# Phase12：FPS × NPU核心数矩阵与原因分析

## 1. 既有Phase审计

- Phase3已经比较单路固定30 FPS下的1/2/3 worker：吞吐约28 FPS不变，1 worker延迟最低。
- Phase4研究SiLU/ReLU和逐算子profile，没有改变输入FPS或context数量。
- Phase5研究CPU/NPU governor、DDR、CPUIdle和CPU affinity，没有FPS×核心数矩阵。

因此Phase12不是重复Phase4/5，而是在Phase3的单一输入点上补全负载矩阵。

## 2. 实验设计

固定YOLOv5s、RGA、RKNN zero-copy、Latest Frame、摄像头和1 GHz NPU，只改变：

```text
FRONT/NEAR FPS上限：5/5、15/15、30/5、30/15、30/30
worker/context数量：1、2、3
```

15个case全部 `workers_drained=1`、推理/预处理失败为0。FPS字段是上限，实际FPS以日志为准；
15 FPS档受到30 Hz输入的离散帧周期和当前时间门限量化影响，实测约10–14 FPS。

完整表见 [matrix_results.md](matrix_results.md)，原始证据在 `matrix/`。

## 3. 矩阵主要结果

| FPS限制 | 1 worker | 2 worker | 3 worker | 结论 |
|---|---|---|---|---|
| 5/5 | 约4.8/4.1 FPS；Frame Age P95 37/38 ms | 吞吐相同；29/30 ms | 与2核接近 | 2核消除双路突发串行等待，3核无收益 |
| 15/15 | 约13.6/10.1 FPS；Frame Age 54/50 ms | 约13.8/10.3；29/30 ms | 与2核接近 | 平均负载不高，但两路并发需要2个服务台 |
| 30/5 | 约28.4/4.1；Frame Age 50/49 ms | 29/31 ms | 与2核接近 | 2核足够，第三核只摊薄负载 |
| 30/15 | 1核覆盖23帧，复测覆盖37帧 | 零覆盖，29/30 ms | 与2核接近 | 输入越过单核有效容量，第二核是必要条件 |
| 30/30 | 1核仅18.3/17.6 FPS、覆盖127帧 | 约28.4/28.5 FPS | 约28.4/28.7 FPS | 2核恢复吞吐；3核改善高负载尾延迟 |

30/30边界复测：

```text
2 worker: FRONT/NEAR queue P95 = 2.79/9.06 ms
          FRONT/NEAR Frame Age P95 = 31.74/37.64 ms

3 worker: FRONT/NEAR queue P95 = 0.08/0.10 ms
          FRONT/NEAR Frame Age P95 = 28.99/30.43 ms
```

Phase11此前三轮交错重复也得到同方向结果：NEAR Frame Age P95由37.969降至29.695 ms。

## 4. 原因与日志验证

### 4.1 多核受任务到达率限制

本模型单帧inference P95约26–28 ms，单context理论服务率约36–38 FPS。若两路实际任务
到达率远低于该值，增加context不会增加输入帧，只会让每个核心更空闲。

证据：30/5下1/2/3 worker实际吞吐都约32.5 FPS；3核没有额外帧可处理。

### 4.2 平均FPS低不代表没有瞬时并发

两颗摄像头会在相近时间交付帧。5/5复测按host timestamp分桶：

```text
1 worker，跨路到达间隔 <=15 ms：queue wait P50/P95 = 23.65/24.53 ms
1 worker，普通样本：                  queue wait P50/P95 = 0.07/3.34 ms
2 worker，突发样本：                 queue wait P50/P95 = 0.07/0.08 ms
```

所以低FPS时第二核的价值是消除head-of-line blocking，而不是提高平均吞吐。

### 4.3 多context并行帧，不会自动缩短单帧

本项目为每个worker创建独立RKNN context并分别绑定Core0/1/2；每帧只交给一个context。
矩阵中1/2/3 worker的单帧inference P95始终约26–28 ms，新增核心提升的是同时处理不同帧
的能力，不是把同一帧计算时间除以核心数。

### 4.4 饱和后Latest Frame会保护新鲜度而牺牲吞吐

30/15和30/30的总到达率超过单worker有效服务能力后，FRONT槽被覆盖23–127次；这不是
无界积压，而是Latest Frame的预期过载策略。增加到2 worker后所有提交帧均完成。

### 4.5 超过所需并行度后收益递减

5/5、15/15、30/5和30/15中，2 worker已经覆盖吞吐与瞬时并发，3 worker几乎不改变
FPS和P95，却把RSS从约129 MB增加到约171 MB。只有30/30高负载和不利采集相位下，第三核
才通过额外headroom稳定降低尾延迟。

### 4.6 模型和共享内存系统限制线性扩展

Phase4 profile显示多个热点算子的`TotalCycles`由`DDRCycles`而不是`NPUCycles`决定，
Concat等算子NPUCycles为0但仍产生DDR开销。更多context共享DDR、DMA和CPU提交路径，因此
核心数增加不保证单帧线性加速。

ELF2当前BSP没有 `/sys/kernel/debug/rknpu/mm`，无法确认RKNPU SRAM是否启用，相关检查
日志为 `No such file or directory`；SRAM影响在本阶段标记为 **UNVERIFIED**。RSS增长则已
直接证明每个额外context有明确内存成本。

## 5. 外部资料与本机结果对应

1. Rockchip官方用户指南明确指出：多核适合计算量大的网络；小网络收益小，核心切换需要
   CPU介入，甚至可能退化。本机低负载3 worker无收益与此一致：
   [Rockchip RKNPU User Guide](https://lo01.g77k.com/aeb/docs/en/Common/NPU/rknpu2/02_Rockchip_RKNPU_User_Guide_RKNN_SDK_V2.0.0beta0_EN.pdf)。
2. 官方C API把core mask定义为运行位置选择，`rknn_outputs_get`仍会阻塞等待该context完成；
   API本身不创造输入并行：
   [rknn_api.h](https://github.com/airockchip/rknpu2/blob/master/runtime/RK3588/Linux/librknn_api/include/rknn_api.h)。
3. 官方benchmark要求固定CPU/DDR/NPU频率并显式比较core mask，说明核心数结论必须在受控
   环境测量：
   [rknn_benchmark](https://github.com/airockchip/rknn-toolkit2/tree/master/rknpu2/examples/rknn_benchmark)。
4. go-rknnlite使用多个runtime组成pool，并明确说明runtime越多内存越大、超过一定数量后
   收益递减；这与本机RSS增长和2→3核分区结果一致：
   [go-rknnlite pool](https://github.com/swdee/go-rknnlite)。
5. 开源RK3588 YOLO工程同样通过多线程/context池提高并发，并提醒需要处理结果乱序：
   [rk3588-yolo-demo](https://github.com/kaylorchen/rk3588-yolo-demo)。
6. Rockchip SRAM说明指出SRAM用于降低RKNPU的DDR读写压力，支持“内存带宽会限制扩展”的
   机制解释；但本板节点缺失，不能把上游能力写成本板已启用：
   [RK3588 NPU SRAM usage](https://github.com/rockchip-linux/rknpu2/blob/master/doc/RK3588_NPU_SRAM_usage.md)。
7. Rockchip旧驱动社区issue报告多context/core mask曾触发内核问题，说明结论与runtime/
   driver版本相关。本机API 1.5.1b22、driver 0.9.6完成全部case且无错误：
   [RKNPU driver issue #329](https://github.com/rockchip-linux/kernel/issues/329)。
8. Radxa社区的RK3588实践也报告“让单个YOLO context使用组合三核”扩展有限；这与
   “单帧不变、应使用独立context池并提供足够输入并行”的本机结论一致：
   [Radxa Community: YOLOv8 detection](https://forum.radxa.com/t/best-option-for-yolov8-object-detection/20531)。

## 6. 最终结论

核心数选择应由“实际到达率 + 突发并发度 + 尾延迟目标”决定：

```text
单路或总负载低、只关心吞吐       → 1 worker
双路低/中负载，需要消除成对突发   → 2 workers
双路接近30+30且重视P95新鲜度      → 3 workers
```

Phase11的最终3-worker、双路30 FPS配置属于第三种情况：三核均衡是结果，NEAR Frame Age
P95稳定改善才是采用它的理由。不得通过重复提交同一帧来制造NPU利用率。

## 7. 已知限制

- 15 FPS配置是上限而非精确节拍，当前时间门限受30 Hz离散帧周期影响。
- debugfs load更新粒度较粗，结论同时使用worker任务数和端到端指标交叉验证。
- SRAM状态因BSP节点缺失而未验证。
- 本结论只适用于当前YOLOv5s、RKNN API 1.5.1b22、driver 0.9.6和ELF2系统。
