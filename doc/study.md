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

# Phase6 eSpeak `zh` voice 可枚举但库初始化失败

## 问题

`espeak-ng --voices=zh` 能列出中文条目，但 `espeak_SetVoiceByName("zh")` 返回
`EE_NOT_FOUND(2)`，persistent playback 无法启动。

## 调试过程

把 voice/rate/volume 三步返回码拆开，确认第一个错误状态就是 voice；检查列表发现
`zh` 指向 MBROLA `mb/mb-cn1`，而板上没有该数据，内置普通话条目是 `cmn`。只把默认
voice 改为 `cmn` 后，同一 API 初始化和连续三句播放通过。

## 原因

CLI 的 voice 索引存在不代表外部 MBROLA 数据已安装。嵌入式部署必须以库 API 返回值
为准，并记录具体失败步骤，不能只依据枚举输出假定资源完整。

# Phase6 PulseAudio 占用硬件 PCM 导致 playback EBUSY

## 问题

eSpeak 修复后，直接打开 NAU8822 playback 返回 `EBUSY(-16)`。

## 调试过程

`fuser /dev/snd/*` 与 `pactl info` 确认 PulseAudio 长期管理 NAU8822；1 秒
`aplay -D pulse` 静音 probe 正常。改为共享 `pulse` 逻辑设备后，长期持有 handle 并
连续播放，无 underrun/device busy。

## 原因

稳定 CARD 名适合 MIC capture，但桌面输出已由 PulseAudio 管理，绕过服务打开硬件 PCM
会竞争设备。稳定标识和正确所有权边界必须同时满足。

# Phase6 NONBLOCK ALSA capture 未 start 导致零帧

## 问题

MIC hw_params 配置成功且无 read error，25 秒结束却仍是 `captured_frames=0`。

## 调试过程

日志排除设备打开、格式和恢复错误；沿 ALSA 状态机确认 NONBLOCK capture 在 prepare 后
尚未 RUNNING，线程先 wait，首 period 永远不会到达。增加并检查 `snd_pcm_start()` 后，
同样闭环采到 320,512 个样本，VAD/ASR 随即触发。

## 原因

把阻塞读路径“首读自动启动”的经验错误套到非阻塞 wait-first 状态机。设备代码必须显式
驱动并验证 PREPARED→RUNNING 迁移，不能假设硬件会自行开始。

# Phase6 扬声器回采不能作为固定命令准确率基准

## 问题

扬声器播放固定命令能触发 MIC/VAD/ASR，但多条 eSpeak 口令被合并或识别成近音错句。

## 调试过程

先关闭视觉检测播报隔离变量，单条“前面有什么”仍丢失前缀；再用直接 16 kHz WAV 绕过
扬声器、房间回声和 MIC 增益，SenseVoice 能稳定识别，5 条中 3 条正确归类。

## 原因

声学回采叠加 eSpeak 音质、扬声器频响、MIC 增益和无 AEC 环境，不能隔离 ASR/路由行为。
最终将真实回采用于设备链路验证，将预置 WAV 用于可重复命令验证，并区分两类证据。

# Phase7 half-duplex 验收中外部声学注入不稳定

## 问题

外部播放器成功向 PulseAudio 播放问询，但 MIC/VAD 有时完整触发、有时完全不触发，不能
作为 Phase7 自动硬门。

## 调试过程

先发现固定 3 秒注入仍处于 TTS mute 窗口，改为等待 `LISTENING`；再单变量提高 WAV
幅度并切换到 Phase6 验证过的 `aplay -D pulse`。链路曾完整通过，但相同配置复测失败，
确认声学环境而非路由代码具有非确定性。停止继续调参，建立固定 WAV 直入 VAD/ASR 后
立即 Router/TTS 的同进程 smoke。

## 原因

无 AEC 的板载扬声器→房间→MIC 回采受声学耦合、增益和瞬时环境影响；播放成功不等于
VAD 输入稳定。最终以固定 WAV 验证命令语义闭环，以真实 TTS+MIC 并发验证 half-duplex，
两类证据分离后最终 benchmark 稳定 PASS。

# Phase8 MPP 1.3.9 空 header packet 导致编码初始化 SIGSEGV

## 问题

Phase8 首次调用 `MPP_ENC_GET_HDR_SYNC` 时，程序在摄像头打开前崩溃，输出文件为 0 字节。

## 调试过程

保留现场并用 gdb 获取所有线程调用栈：MPP worker 在
`memcpy → mpp_packet_copy → mpp_enc_proc_cfg` 收到 SIGSEGV，主线程阻塞于同步 header
control。由此把第一个错误状态定位到 SPS/PPS 输出 packet，而不是 RKNN、RGA、摄像头或
编码帧。只改变一个变量：为 header packet 分配 DRM backing buffer，并改用
`mpp_packet_init_with_buffer`。相同命令随后编码 80/80 帧，ffprobe 确认 H.264
640×480@30；最终三组 benchmark 和 PC RTP 接收均通过。

## 原因

ELF2 的 Rockchip MPP 1.3.9 在 `MPP_ENC_GET_HDR_SYNC` 中把 SPS/PPS 复制到调用方 packet，
不能使用空 backing address。较新接口示例中可见的空 packet 用法不能直接假设兼容旧 BSP。
嵌入式媒体 API 必须按目标板 ABI 实测，并把 packet/buffer 的创建者与释放者显式绑定。

# Phase8 分离式 PC RTP 探针因审批延迟产生 0 包假失败

## 问题

板端报告 stream error=0，但两次 PC 探针均收到 0 个 UDP 包。

## 调试过程

依次确认 ens38/eth0 地址与路由正确、UFW inactive、iptables INPUT ACCEPT；最小 UDP 的
分离调用仍无结果。复盘执行时间发现监听和 SSH 分属两个审批调用，短监听窗口被审批、
构建和建连耗尽。保持生产代码不变，把“启动监听→运行已构建板端程序→等待探针”放入
同一命令，立即收到 1,037 个包/141 帧；最终收到 3,425 个包/440 帧且零序列缺口。

## 原因

根因是验证工具跨调用的时序竞态，不是 RTP/GStreamer 或网络故障。实时系统测试必须把
生产者和消费者的就绪顺序纳入夹具契约，不能只比较各自退出码。

# Phase9 符号声卡名被 `atoi` 解析为 0 导致麦克风增益伪成功

## 问题

Phase9 需要最大化 NAU8822 采集增益才能稳定取得可听、可识别的人声。旧实现从
`plughw:CARD=rockchipnau8822,DEV=0` 提取字符串后直接调用 `atoi`，得到 card 0；同时
忽略 `amixer` 子进程退出状态，因此即使没有修改真实 card 1 也会继续启动。

## 调试过程

1. 用 `arecord -l` 确认 NAU8822 是 card 1。
2. 读取 ALSA control 元数据，确认 `ADC Volume` 为 0..255，`PGA Volume` 为 0..63；
   解释了 `PGA 255` 最终仍显示 63 的原因。
3. 分离采集/播放链路，确认 Pulse、Speaker、PCM 均已到播放上限，ADC/PGA 只影响采集。
4. 删除 shell 子进程路径，使用 ALSA control API 按符号名解析 card、设置所有通道并回读。
5. ELF2 fresh smoke 输出 `card=1` 和 ADC/PGA 前后值，采集 49,152 样本且错误计数为 0。

## 原因

根因是把符号 ALSA card ID 当成十进制文本解析，同时没有传播外部命令失败，形成了静默
伪成功。最终规则：设备身份必须由 ALSA API 解析；硬件控制值从目标板 control 元数据
取得；写入后逐通道回读；默认不修改全局 mixer，只有显式配置才改变系统状态。

# Phase9 P19 跨接 LSPKOUT/RSPKOUT 时同相双声道产生差分抵消

## 问题

TTS PCM 峰值、Pulse sink、Speaker 和 PCM mixer 都已到上限，程序也没有 playback
error，但 P19 扬声器声音仍极小；`pulse` 和 `plughw` 播放普通单声道 WAV 表现相同。

## 调试过程

1. 参考工程确认 eSpeak→aplay 能出声，但其 mono remix 依赖插件隐式行为。
2. 查 ELF2 V1.2 原理图，发现 P19 两端分别连接 LSPKOUT 与 RSPKOUT，负载不是对地单端。
3. 当前 persistent PCM 明确配置 1 channel；若插件复制为 L=R，扬声器两端电压 L-R
   接近 0，完全解释“软件指标正常但物理声音极小”。
4. 只改变声道映射：双声道交错输出 L=S、R=-S；板端 ALSA 接受配置，所有场景通过。

## 原因

把 P19 误当普通单端扬声器，忽略了原理图定义的差分负载。嵌入式音频不能只验证 PCM
写入成功和数字幅度，还必须检查 codec 输出拓扑。最终规则：P19 播放固定使用显式反相
双声道；禁止依赖 mono→stereo 插件默认策略；对最小负数反相必须饱和以避免溢出。

用户最终确认差分 TTS 清晰可听；60 秒真人交互的视觉、MIC、ASR、路由和 TTS 均正常
退出，证明该修复不仅对 scenario smoke 生效，也覆盖 Phase9 主程序的共享 AudioService。

# Phase11 单 worker 无积压但 FRONT P95 仍回退

## 问题

双摄 Latest Frame 已经做到零 starvation；NEAR 从 15 FPS 降至 5 FPS 后也不再覆盖任务，
但 FRONT E2E P95 仍由 60.739 ms 升至 81.265 ms，超过 15% 门。

## 调试过程

先区分吞吐与尾延迟：检查每路 submitted/processed/overwritten 和 worker pending，确认不是
FIFO 积压。逐帧观察 queue_wait，发现 NEAR 占用单 worker 的约 25 ms 时，随后 FRONT 必须
等待。保持摄像头、模型和 cadence 不变，只把现有共享池从 1 worker 改为 2 worker；两路
零覆盖、零 starvation，两个 context 各处理 80 项，FRONT P95 变为 62.048 ms。

## 原因

根因是单服务台串行调度的阻塞尾延迟，不是队列容量或公平性错误。Latest Frame 能限制
陈旧数据和内存水位，但不能消除正在执行任务的不可抢占时间。该轮先采用共享 2-context
pool + FRONT 30 / NEAR 5，将 FRONT P95 回退收敛到 2.464%；后续 Phase11 三核实验又
将最终配置更新为 3-context + 双路30 FPS，并保持 FRONT P95 回退仅 1.825%。

# Phase11 一键启动使用 exec 导致 EXIT 恢复契约失效

## 问题

`scripts/start.sh` 声明通过 `trap restore_profile EXIT` 恢复 stock，但末尾用 `exec` 启动
主程序；shell 被替换后，原 shell 的 EXIT trap 不再承担正常退出恢复。

## 调试过程

先在无 sudo 时间戳的 SSH 中验证失败路径，`sudo -n` 在写 sysfs 前拒绝且没有残留 state。
随后删除 `exec`，在同一 PTY 先 `sudo -v` 再运行 3 秒完整入口。主程序双摄、MIC、NPU
正常退出，脚本随后输出 stock 完整恢复与回读确认，state 文件清除。

## 原因

根因是把“进程替换”误当成普通子进程启动，破坏了 shell 的资源清理所有权。凡依赖
trap 回滚 sysfs、挂载或临时状态的脚本，不能在清理点之前 `exec`；外层 shell 必须保留
到子进程退出并传播其退出码。

# Phase11 TTS 数字链路正常但 P19 扬声器接口接触不良

## 问题

ASR 能识别命令且 TTS 消息 `accepted=1`，但扬声器完全无声，容易误判为 eSpeak、Pulse
或差分声道映射回归。

## 调试过程

1. 停止诊断程序取得最终统计：11 次合成、播放错误 0、首音频约 5.5 ms。
2. 检查 Pulse：NAU8822 为默认 RUNNING sink，未静音、音量 100%，sink-input 为
   2 声道 22050 Hz；Speaker/PCM mixer 均为 100%。
3. 固定 TTS 同时从 Pulse monitor 回录：两声道峰值约 0 dBFS、RMS -25.44 dBFS。
4. 对回录做声道分析：L+R RMS 约 -140 dBFS，L-R RMS -25.44 dBFS，证明
   `L=S, R=-S` 差分映射完整通过 Pulse。
5. 用户实测轻压 P19 扬声器接口即可恢复声音，`speaker-test` 与回录文件均可用于复现。

## 原因

根因是扬声器接口机械接触不良，不是程序、Pulse、NAU8822 mixer 或差分 PCM 算法。
嵌入式音频验收除数字指标外必须加入连接器轻触/应力检查；当 Pulse monitor 已证明幅值和
相位正确时，不应继续用软件增益或随机改声道掩盖物理接触故障。
