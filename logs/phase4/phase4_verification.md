# Phase4 验收报告

## 结论

判定：**PERF_PASS（实验候选）**，模型决策：`KEEP_RELU_AS_EXPERIMENT`。

ReLU candidate 在三轮固定输入 A/B 中均获得约 31.6%~31.8% 的 inference P50
改善，但 20 帧检测类别多重集 Jaccard 仅 0.508、完全一致帧比例 0.300。该候选
缺少完整标注集 mAP/Recall 验证和可追溯原始转换工程，因此不得替换生产 baseline。

## 环境和输入

- ELF2 / RK3588，Linux 5.10.209，aarch64 Ubuntu 22.04。
- RKNN API `1.5.1b22`，driver `0.9.6`，模型 compiler 1.6.0。
- 固定输入：`/home/elf/threadcamera_end/build/output.avi` 前 20 帧。
- 两模型：640×640、INT8、三个 YOLOv5 COCO 检测头；具体哈希见
  `models/build_logs/*/model_metadata.md`。
- 命令：

```bash
# 中文说明：整段用 sudo 启动，确保 telemetry 能只读访问 NPU debugfs。
sudo ./tools/bench.sh --phase 4 --duration 15 \
  --binary ./build-phase4/phase4_model_probe --telemetry-sudo
```

## 三轮重复结果

| Run | SiLU P50/P95 ms | ReLU P50/P95 ms | ReLU P50 改善 | SiLU/ReLU FPS | 结果 |
|---|---:|---:|---:|---:|---|
| 1 | 26.842 / 27.056 | 18.317 / 18.392 | 31.76% | 37.122 / 54.366 | PASS |
| 2 | 26.817 / 27.027 | 18.350 / 18.417 | 31.57% | 37.238 / 54.270 | PASS |
| 3 | 26.837 / 27.042 | 18.338 / 18.429 | 31.67% | 37.201 / 54.320 | PASS |

最终 fresh run：SiLU P50/P95 `26.891/27.086 ms`，ReLU
`18.326/18.408 ms`，P50 改善 `31.85%`；NPU load 均值
`74.5%/77.3%`，两 case 退出码均为 0。

## Operator profile 与硬件解释

- baseline：93 个 profile 行，其中 57 个 `ConvExSwish`；最大热点
  `ConvExSwish` 约 1.894 ms，MacUsage 约 18.25%。
- ReLU：86 个 profile 行，其中 50 个 `ConvRelu`、7 个 `ConvReluAdd`；
  最大 `ConvRelu` 热点约 1.233 ms，MacUsage 约 28.03%。
- 两模型检测头仍有 3 个 `ConvSigmoid`，因为 YOLO 输出概率需要 Sigmoid；
  ReLU 替换的是 backbone/neck 激活，不应错误理解为全网无 Sigmoid。
- `ConvExSwish` 包含非纯 MAC 的激活路径并伴随 LUT，ReLU profile 的对应层
  `LutNumber=0`，与参考资料的硬件解释一致。
- 当前 Runtime 表不直接输出 MappingEfficiency，故该字段标记
  `UNAVAILABLE_BY_RUNTIME_1_5_1`。已有 NPU Cycles/MacUsage 可用于定位低利用率层，
  但本阶段不修改 Cin/Cout/backbone。

## Correctness 和回归

- 固定 20 帧：Jaccard `0.508`，exact ratio `0.300`；两模型均识别到道路核心类
  `person`。
- `bicycle/motorcycle/car/bus/truck/traffic light`：固定样例未覆盖，**UNVERIFIED**。
- 没有完整标注集，不能声称“精度无损”或“mAP 不下降”。
- 真实 OV13855 实时回归：baseline 81/81、ReLU 80/80 帧处理成功；无
  preprocess/inference failure，Latest 队列水位不超过 1，worker 退出时 pending=0。
- 非法 `--frames 0` 退出 2；缺失视频退出 1，错误信息包含具体上下文。

## 验收矩阵

- Operator profile 与 Top Hot Ops：**VERIFIED**。
- 开源 ReLU 预编译候选在 ELF2 复现：**VERIFIED**。
- 同板、同固定输入、同 INT8/单核口径 A/B：**VERIFIED**。
- MacUsage/NPU Cycles 分析：**VERIFIED**。
- MappingEfficiency 原始字段：**UNVERIFIED（Runtime 未提供）**。
- 完整道路类别 correctness / mAP：**UNVERIFIED（固定样例与标注集不足）**。
- 生产默认模型切换：**NOT APPLICABLE**，本阶段决定保留实验候选。
