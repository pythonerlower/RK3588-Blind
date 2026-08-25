# Phase4 开发与调试日志

## 目标与设计

Phase4 属于性能实验，不修改模型结构、不训练、不采集训练数据。新增独立
`phase4_model_probe`，把固定视频帧解码和 OpenCV letterbox 放在计时区外，循环同一
批 RGB 输入，只测 RKNN 输入提交、推理和输出复制。`RKNN_FLAG_COLLECT_PERF_MASK`
只在独立 profile 进程显式开启，避免污染正常 latency A/B 和生产实时路径。

## 实现

- `Yolov5Model::QueryPerformance()` 防御性复制 Runtime 持有的 profile 字符串，限制
  最大 16 MiB，并检查所有 `rknn_query` 返回值。
- 探针限制固定帧数、预热次数和运行时长；视频缺失、帧不足、格式异常、推理失败、
  后处理失败和 profile 写入失败均返回非零。
- `bench.sh --phase 4` 分离正常 benchmark 与 profile run，并保存 raw、telemetry、
  metrics、summary。
- 汇总器比较 P50/P95/FPS、NPU load、类别多重集 Jaccard，解析真实 RKNN 1.5.1
  算子表并自动输出 Top 10。

## 调试闭环：非交互 SSH 下 sudo 时间戳未命中

### 问题

第二次重复实验立即 FAIL，两个模型都没有 benchmark 指标，但单帧 profile 正常。

### 调试过程

1. 读取 `reports/phase4_raw.log` 的第一个错误状态，而不是修改模型代码。
2. 日志显示两个 case 均在 `sudo -n true` 前置检查失败，探针未真正进入 benchmark。
3. 由同一轮 profile 成功、模型可初始化排除模型损坏、NPU 故障和固定视频缺失。
4. 将整段 bench 以 sudo 启动，使 debugfs 遥测无需依赖非交互会话的 sudo 时间戳；
   运行后恢复 `reports/` 和 `models/build_logs/` 的 `elf:elf` 所有权。

### 根因

通过管道执行的 `sudo -v` 凭据没有被脚本内后续 `sudo -n` 稳定复用。该失败属于
非交互 SSH 权限上下文，不是 Phase4 推理行为回归。修正启动方式后第二、三轮及最终
fresh run 均 PASS。
