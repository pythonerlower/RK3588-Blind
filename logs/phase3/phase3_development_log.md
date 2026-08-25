# Phase3 开发与调试记录 — 2026-08-25

## 目标与边界

工作模式为 `PERFORMANCE EXPERIMENT`。固定 Phase2 的 OV13855 NV12、RGA、persistent
RKNN input DMA、Latest Frame 和模型，只改变 worker/context 数与任务调度。没有混入
`rknn_dup_context`、模型、governor、DDR 或算子融合，避免多个变量污染结论。

## 实现

1. `rknn_set_core_mask()` 改为强契约：worker0/1/2 分别绑定 Core0/1/2；API 失败时
   初始化失败，禁止静默降级 AUTO 后输出伪三核数据。
2. 每帧 `METRIC` 增加 `worker_id/core_id`；退出前输出每 worker 的绑定状态、任务数、
   pending 水位和平均推理耗时。
3. Latest Frame 继续使用共享单槽，空闲 worker 自然优先领取；FIFO 从固定 round-robin
   改为 `正在执行 + 已排队` 最少的 worker 优先，同负载时轮换起点。
4. 调度选择与负载预占由同一个 dispatch mutex 保护；锁顺序固定为
   `dispatch -> worker queue`，消费侧不获取 dispatch 锁，避免选择竞态和锁反转。
5. `bench.sh --phase 3 --duration 15` 固定其他变量，依次运行 1/2/3 worker；汇总器
   分开报告单 context latency 与聚合 FPS，并解析 debugfs 三核负载。
6. 当聚合吞吐与最优值相差不超过 2% 时选择更少 worker，减少 context/RSS/调度成本。
   三轮均选择 1，因此默认 worker 数从 3 改为 1，CLI 仍允许显式选择 1..3。
7. 历史参考中的 `SubmitBatchTask()` 会复制同帧给所有 worker；生产代码在 Phase1 已
   移除该接口，Phase3 检查确认实时路径每帧只提交一次，没有重新引入 batch duplicate。

## 调试闭环

### 板端 `-Werror` 首次构建失败

- 现象：Phase3 新目标构建失败，报告两个 signed/unsigned 比较和一个未使用全局变量。
- 根因：Phase3 目标启用严格告警门，暴露了 `main_thread_camera.cpp` 的既有告警，
  与 RKNN 调度实现无关。
- 最小修复：容量常量改为 `size_t`、vector 循环索引改为 `size_t`、删除死变量。
- 结果：ELF2 完整构建成功，未降低 `-Werror`，板端 4/4 测试通过。

### 非交互 SSH 下 sudo NPU 遥测未启动

- 现象：第二轮首次尝试在 app 启动后发现 `sudo -n` 无凭据，三个 case 均未运行，
  汇总器正确返回 FAIL，没有产生伪性能结果。
- 单一假设：ELF2 sudo timestamp 在无 TTY 时按父进程作用域缓存；外层 shell 的
  `sudo -v` 票据不能被新启动的 `bench.sh` bash 进程使用。
- 最小实验：同一 shell 中验证 `sudo -S -v -> sudo -n true -> 后台进程 -> sudo -n true`
  均成功，支持该假设。
- 修复：Codex 的非交互 SSH 验证在认证后的同一 shell 中 `source tools/bench.sh`；普通
  交互终端仍按 `sudo -v` 后直接执行脚本。重跑第二轮后 PASS。

### 完成审查发现调度扫描可能跳过 worker

- 现象：纯函数中使用会被更新的 `selected` 计算下一次扫描下标；某些负载排列会重复
  访问已检查位置并跳过真正最小值。现有测试数据没有覆盖该排列。
- 根因：把“最终选择结果”和“本轮固定扫描起点”错误复用了同一变量。
- 修复：增加不可变 `start`，所有索引只由 `start + offset` 计算；新增会在旧实现失败的
  `pending={0,0,3}, start=2` 回归测试。同步让 Phase3 benchmark 显式传
  `--io zero-copy`，不再依赖程序默认值。
- 结果：宿主机和 ELF2 4/4 测试重新通过；当前代码的最终实机 benchmark 重新 PASS。

## 结论

三轮独立实验和最终 fresh benchmark 均 PASS。三核绑定与真实负载成立，但单路 30 FPS
输入已被 1 worker 满足；多 context 只摊薄每核负载并增加尾延迟，因此默认选择 1。
