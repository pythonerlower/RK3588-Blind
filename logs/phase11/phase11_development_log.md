# Phase 11 开发日志

## 基线

- 宿主机修改前：Phase 1–9 CTest 15/15 PASS。
- ELF2：Linux 5.10.209；OpenCV 4.5.4；GStreamer 1.20.1；MPP 1.3.9。
- 设备：`/dev/video11`；USB 稳定 by-id 指向 `/dev/video21`。
- root 密码登录被 sshd 拒绝；后续使用已验证的 `elf/elf`，没有改变 sshd 配置。

## 设计与实现

1. 新增 `CameraConfig/FrameMetadata/CameraRole`，外部路径、尺寸、FPS 全部校验。
2. 新增固定容量 `FramePairSynchronizer`，仅保存元数据，状态为 WAIT/MATCH/DROP。
3. 将线程池单个 Latest 槽扩展为 FRONT/NEAR 各一槽，以 round-robin 共享 worker。
4. USB 使用 `v4l2src → image/jpeg → jpegdec → videoconvert → NV12 → appsink`。
5. SceneState 与 SafetyEventEngine 分路；NEAR 禁用交通灯语义和未标定距离文案。
6. 新增 150 ms `MultiCameraEventFusion`、冷却去重和前方/近处/周围问询路由。
7. 新增 Phase11 benchmark、汇总器、故障 case 和日志字段。

## 调试问题 1：C++14 atomic 数组初始化失败

板端首次全量构建到 72% 时，GCC 11 报 `std::atomic` 复制构造被删除。根因是 C++14 下
`std::array<std::atomic<uint64_t>, 2>{{0, 0}}` 会进入复制初始化路径。改为具名
`CameraAtomicCounters{front, near}` 后，全目标编译通过。没有降低为普通整数。

## 调试问题 2：单 worker 双路功能正确但 FRONT P95 回退

NEAR=15 FPS 的 5 秒 smoke 中，FRONT 处理率降至约 22.8 FPS 并覆盖 27 帧。降到 5 FPS
后覆盖消失，但统一 benchmark 的 FRONT P95 仍从 60.739 ms 升到 81.265 ms（+33.794%）。
原因不是积压，而是单 worker 正在处理一个约 25 ms NEAR 任务时，下一帧 FRONT 必须等待。

启用现有共享池的 2 个 RKNN context 后，FRONT/NEAR 均零覆盖、零 starvation；最终统一
benchmark 为 60.556→62.048 ms（+2.464%），作为当时的 2-worker 中间配置。

最终三核实验将两路均提高到 30 FPS，三轮任务数约 155/155/155；NEAR Frame Age P95
由 37.969 ms 降至 29.695 ms。最终配置更新为 3 worker、FRONT 30、NEAR 30，统一
benchmark 的 FRONT P95 回退为 1.825%。

## 调试问题 3：板端部署副本缺少 config

统一 benchmark 第一次部署在复制 `config/default.yaml` 时立即失败。检查发现板端工程副本
没有 `config/`，不是配置解析或运行错误。只创建缺失目录并复制明确文件后恢复；宿主机
仓库与 `build-phase9` 回退产物未被删除。

## 实机结果

- ELF2 全目标构建：PASS；旧 phase2/3/5/6/7/8/9 和 phase11 均生成。
- 最终宿主机与板端 CTest：均为 17/17 PASS。
- 最终 benchmark：`PHASE11_PASS=1`，`PERF_PASS=1`。
- USB 缺失：5 次打开失败，FRONT 141 帧全部处理，进程 exit 0。
- TTS smoke：playback error/underrun 0，first audio 0.998 ms，进程 exit 0。
- 非法 `--pair-window-ms 0`：exit 1；`--help`：exit 0。
- 最终 `sudo -v && DURATION=3 ./scripts/start.sh`：exit 0；双摄 81/11 个 NPU
  task、MIC 49,664 样本、音频错误 0，退出后 stock 快照恢复并清除。

## 调试问题 4：一键启动的 sudo 与 EXIT trap

自动 SSH 首次运行时，`sudo -n` 因没有同一 PTY 的 sudo 时间戳而在修改 sysfs 前拒绝，
没有启动主程序，也没有留下 profile state。随后在同一 PTY 执行 `sudo -v`，与用户现场
启动语义一致。审查同时发现历史脚本末尾使用 `exec` 会替换 shell，使 `EXIT` trap 无法
负责恢复；删除 `exec` 后，成功路径明确输出 stock 回读确认且 state 文件被清除。

## 未验证/Backlog

- `--dual-display` 未在 VNC 人工验收，性能测试始终 headless。
- 未摆拍真实双路同时危险目标；事件融合使用确定性合成候选验证。
- USB 自动热插拔重连未实现；当前仅启动/运行期失败降级。

## 现场问题：自动播报封锁 ASR 与扬声器接口接触不良

- 原最终演示运行 804.7 秒，MIC 25,135 帧中 25,006 帧被 half-duplex 抑制；自动危险
  TTS 合成 229 次、队列水位达到 10，导致 VAD/ASR 均为 0。关闭 detection audio 的
  单变量实验得到 21 次 VAD/ASR，11 次命令匹配，确认 MIC/ASR 本身正常。
- 查询 TTS 仍无物理声音时，Pulse monitor 证明两路非零满幅且保持严格反相；程序统计
  合成 11 次、播放错误 0。用户按压 P19 扬声器接口后声音恢复，根因确认是机械接触不良。
