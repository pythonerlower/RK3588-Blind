# RKNN DMA 与旧 librga 的 handle、fill 和 cache 所有权问题

## 问题

在 ELF2 / RK3588 上把 RGA 输出直接写入 `rknn_create_mem()` 的输入 DMA 时，最初
所有帧都失败；后续固定帧 parity 又出现偶发 tensor 不一致。

## 调试过程

1. 跳过 `COLOR_FILL` 后普通 blit 仍失败，排除单一 fill 问题。
2. librga 日志明确指出一次 job 混用了 source handle 与 destination fd；把目标 fd
   `importbuffer_fd` 后，普通 blit 与 NPU 推理立即成功。
3. 恢复 fill 后内核报 `invalid function policy`；常量 tile 放大也暴露缩放比例和边缘
   采样问题。因此不在每帧对高地址 RKNN DMA 执行 fill，而是在 buffer 创建时一次
   初始化 114，后续只覆盖图像 ROI。
4. 为观察 DMA 内容而在 RGA 与 NPU 之间 CPU 读 `virt_addr`，反而造成偶发 ROI/tensor
   差异。删除读回后固定帧输出连续 10 次全字节一致。

## 原因

- librga 1.10.0 要求同一 RGA job 的 buffer 使用一致的 handle 模式；混用 handle/fd
  会在用户态直接拒绝，并可能把高地址 DMA 调度到不支持的 RGA 核。
- ELF2 旧 RGA driver 对高地址 DMA 的 `COLOR_FILL`/大比例缩放组合没有可用 policy。
- RKNN API 1.5.1 未暴露显式 DMA cache sync；设备链路中途 CPU 访问映射内存会破坏
  `RGA → NPU` 所有权与缓存一致性假设。

最终工程规则：每个 context 独占持久 DMA；目标 fd 初始化时 import 为持久 handle；
padding 只初始化一次；运行期严格执行同步 RGA 后直接 NPU，禁止 CPU 中途读写。

# Phase3 非交互 SSH 的 sudo 遥测凭据作用域问题

## 问题

Phase3 需要 root 读取 `/sys/kernel/debug/rknpu/load`。在 Codex 的非交互 SSH 命令中，
外层执行 `sudo -v` 后直接启动 `bench.sh --telemetry-sudo`，脚本内 `sudo -n` 仍提示
需要密码，导致本轮三个 case 在启动后立即被终止。

## 调试过程

1. 汇总器发现没有 METRIC、worker summary 和 NPU load，正确返回 FAIL，未把空数据
   当成三核验证成功。
2. 单独验证 `sudo -S -v` 后，同一 shell 的 `sudo -n true` 成功。
3. 再在同一 shell 启动后台进程后执行 `sudo -n true`，仍成功，排除“后台 app 使票据
   失效”的假设。
4. 比较调用层级后发现：直接执行脚本会创建新的 bash 进程；在无 TTY 配置下，它无法
   复用按父进程作用域建立的 timestamp。认证后在当前 shell `source tools/bench.sh`
   可稳定采集 root-only debugfs，重跑三组均通过。

## 原因

ELF2 的非交互 sudo timestamp 与调用进程作用域相关，而不是简单的用户全局缓存。
自动化脚本不能假定外层 `sudo -v` 一定能授权子 shell 内的 `sudo -n`。最终约定：人类
交互终端先 `sudo -v`；无 TTY 自动化则在已认证 shell 中 source benchmark，且任何
遥测缺失都必须标记 UNVERIFIED。
# 非交互 SSH 下 Phase4 NPU 遥测 sudo 凭据未复用

## 问题

Phase4 第二轮 A/B 立即无指标失败，但两个模型的单帧 operator profile 正常。

## 调试过程

读取 raw 的第一个错误状态，确认 `--telemetry-sudo` 的 `sudo -n true` 前置检查
失败；用 profile 成功排除模型、NPU 和固定视频故障。随后只改变权限启动方式，整段
bench 由 sudo 启动，结束后恢复产物所有权。

## 原因

非交互 SSH 中预先执行的 `sudo -v` 时间戳没有被脚本内 `sudo -n` 稳定命中。
这属于权限会话上下文问题，不是推理代码故障。修正后连续三轮和最终 fresh run
均 PASS。完整证据见 `logs/phase4/phase4_development_log.md`。

# Phase5 performance governor 下无条件预降 min 导致 stock 恢复误判

## 问题

Phase5 首轮 sysfs 单变量实验中，所有 profile 在恢复 stock 时失败，但回读的最终节点
又与快照一致。

## 调试过程

沿 raw 定位第一个错误状态：policy0 的 stock 为 performance、min=max=1.8 GHz，脚本
却无条件先请求 408 MHz。BSP 保持 1.8 GHz，严格回读因此报告失败。逐项对照快照确认
板卡没有遗留修改后，将预降频限制为“当前 min 高于目标 max”时才执行，并补充回归测试。
修复后 ELF2 所有节点恢复和回读成功，三轮 A/B 及最终验收的 `stock_restore_exit` 均为 0。

## 原因

恢复算法把仅用于解决 `min > target max` 的顺序约束扩大成无条件动作，忽略了
performance governor 对频率中间态的 BSP 限制。最终规则是：保存真实状态、只做必要
的顺序调整、每个目标值严格回读，不能用固定“默认频率”猜测板卡状态。
