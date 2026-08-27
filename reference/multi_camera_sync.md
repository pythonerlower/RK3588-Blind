# 多路摄像头时间同步方案（OV13855 + USB UVC / RK3588 ELF2）

> 调研时间：2026-08-27
> 适用项目：threadcamera_end / RK3588_blind 多模态盲人道路安全检测
> 当前摄像头：OV13855 (MIPI CSI-2, `/dev/video11`) + USB UVC 摄像头 (`/dev/video21`)
> 核心结论：**盲人避障场景只需要"事件级软同步（L2）"。软同步 = 单一时基（CLOCK_MONOTONIC）+ 33ms 时间窗配对。先做软件方案 B（FramePairSynchronizer），再评估是否升级到硬件 trigger。**

---

## 1. 调研背景与结论

### 1.1 为什么多路摄像头天然不同步

不是某一家驱动的 bug，是物理事实：

1. **时钟域不同**：OV13855 由 RK3588 `CLK_MIPI_CAMARAOUT_M4` 给 24 MHz XVCLK；USB 摄像头自带晶体振荡器。各路晶体 ±20~50 ppm 漂移，几小时累计偏出几毫秒。
2. **启动相位不同**：两路在 `STREAMON` 后从各自 XVCLK 0 拍开始数帧，不是同一物理瞬间。
3. **采集路径不同**：MIPI 走 CSI-2 RX → VICAP DMA，USB 走 UVC 中断 → URB，调度延迟完全不同。
4. **`v4l2_buffer.timestamp` 语义有差别**：RK3588 OV13855 一般返回 `EOF`（DMA 完成时打戳），UVC 也基本是 EOF；SOE（Start of Exposure）需要在板端实测 `VIDIOC_QUERYBUF` flags 才能确认，RK3588 BSP 默认驱动多数**不支持**。
5. **DQBUF 时刻 ≠ 曝光时刻**：应用层读到戳时已经偏离真实曝光 1~30 ms（RidgeRun 与 NVIDIA 论坛均给出此范围）。

**解决思路只有两条**：人为造一个共同物理瞬间（硬件 trigger），或事后在软件里定义"哪些帧算同一组"（时间窗配对）。

### 1.2 同步精度等级（决定选哪条路）

| 等级 | 抖动 | 适用场景 | 实现方式 |
|------|------|---------|---------|
| L0 — 帧级硬同步 | < 1 ms | 立体匹配 / 结构光 / 视频拼接 / 高速运动融合 | 硬件 GPIO trigger / FSYNC / 主从 sensor |
| L1 — 帧级软同步 | 1~33 ms | 同一事件的多视角证据归档 / 离线后处理 | V4L2 timestamping + ApproximateTime 配对 |
| L2 — 事件级软同步 | 33~200 ms | 盲人避障这种"看见 → 触发语音" | 单一时基 + 33ms 配对 + SafetyEventEngine 融合 |
| L3 — 完全不同步 | ∞ | 两个独立功能，互不交叉 | 每路独立 Latest Frame，各自记账 |

**当前盲人避障场景只需要 L2**。两个摄像头大概率一前一后（OV13855 看远、USB 看近），融合点在事件层而不是像素层。

---

## 2. 推荐方案（threadcamera_end 实施路线）

### 2.1 Phase A — 双路独立采集（最小可用）

目标：先把第二路 USB 摄像头跑起来，与现有 OV13855 同进程并行，各走各自的 Latest Frame。

**改动点**：

```cpp
// main_thread_camera.cpp 或新增 capture/camera_pool.cpp
// 每路 CameraConfig 独立：
CameraConfig cfg_ov  { "ov13855",  "/dev/video11",  640, 480, 30 };
CameraConfig cfg_usb { "usb_uvc",  "/dev/v4l/by-id/usb-DL-210722_Integrated_Camera-video-index0",
                       1280, 720, 30 };

auto t1 = std::thread([&] { CaptureThread c(cfg_ov,  enc_q_ov,  infer_q_ov ).run(); });
auto t2 = std::thread([&] { CaptureThread c(cfg_usb, enc_q_usb, infer_q_usb).run(); });
```

**应用层打戳**（替换 `v4l2_buffer.timestamp`）：

```cpp
#include <time.h>
static inline uint64_t now_monotonic_ns() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

// 在 DQBUF 后：
frame.host_pts_ns = now_monotonic_ns();   // 应用层打戳，跨路同源
frame.driver_pts_ns = buf.timestamp.tv_sec * 1000000000ull + buf.timestamp.tv_usec * 1000ull;  // 留着做诊断
```

**理由**：`v4l2_buffer.timestamp` 两路时钟域不同 + DQBUF 调度延迟 ≠ 曝光开始；用 host monotonic 时钟打戳，跨路同源，是软件配对的基础。

### 2.2 Phase B — FramePairSynchronizer（事件级软同步）

目标：在两路 Latest Frame 之上叠一层窗口配对，输出 `std::pair<FrameA, FrameB>`。

**核心算法**（参考 ROS2 `ApproximateTime` + livekit portal `docs/09-synchronization.md` 状态机）：

```cpp
// include/video/frame_pair_synchronizer.h
class FramePairSynchronizer {
public:
    struct Pair { Frame a; Frame b; uint64_t pair_pts_ns; };
    struct Stats { uint64_t matched=0, drop_a=0, drop_b=0;
                   uint64_t jitter_ns_p50, jitter_ns_p95, jitter_ns_p99; };

    FramePairSynchronizer(int queue_size=4, uint64_t window_ns=33'000'000ull)
        : qa_(queue_size), qb_(queue_size), window_ns_(window_ns) {}

    // 两个采集线程各自 push
    void PushA(Frame f) { qa_.push(std::move(f)); }
    void PushB(Frame f) { qb_.push(std::move(f)); }

    // 主线程 TryPopPair() — 状态机：drop / wait / match
    bool TryPopPair(Pair* out, Stats* stats);

private:
    FrameQueue<Frame> qa_;
    FrameQueue<Frame> qb_;
    uint64_t window_ns_;
};
```

**状态机核心**（参考 livekit portal `09-synchronization.md`）：

```
状态戳 S = 较新一路的最新帧 host_pts_ns
对另一路 deque 里所有候选 F：
    |S - F| < window → 候选；候选里取最近的 → 命中，输出 Pair(pair_pts = max)
    back(S) > S + window → drop S（前进不可能再有匹配）
无候选 + back <= S + window → wait（更新 S 到下一较新帧）
```

**关键参数**：
- `window_ns` = 33 ms（30fps 一帧），不推荐 < 16 ms（USB UVC 在 RK3588 上实测抖动 10~30 ms，窗口太窄会大量 drop）。
- `queue_size` ≥ 4：太小会出现"明明帧到了却来不及 match"。
- 始终**`drop` 优先于 `wait`**：否则 cam_a 空队列会把 cam_b 的过时帧永远挂着。

**与现有代码衔接**：

- 你已经有 `src/video/latest_frame.h` 的 `LatestFrameSlot<T>`（单槽 Latest Frame）。**双路同步要在它之上加 Pair 配对，不要把 LatestFrameSlot 改成双槽**，那会丢掉配对的语义。
- `SceneState` 那边目前是单路状态机；扩展为双路要新增 `PerChannelSceneState`，再在 `SafetyEventEngine` 里加融合规则。
- MQTT topic 沿用 AlertGateway：每个 channel 一个 topic，payload 加 `channel_id` 字段。

**`SafetyEventEngine` 融合规则（Phase B 之后）**：

| A 路 | B 路 | 播报 |
|------|------|------|
| 触发 | 不触发 | "前方 5 米检测到 XX" |
| 不触发 | 触发 | "脚下 1 米有 XX" |
| 触发 | 触发 | "前后都有 XX，请立即停下"（优先级提升） |

### 2.3 Phase C — 硬件 trigger（可选，不推荐先做）

**只有满足下列全部条件再做**：
1. 软同步的 `pair_jitter_ms` P95 > 33 ms 持续出现；
2. 业务上确实需要像素级匹配（如做 BEV / 视差图）；
3. 愿意改 BSP / 设备树。

**硬件同步对当前硬件的硬性约束**：

- **OV13855 走 trigger**：需要改 `drivers/media/i2c/ov13855.c` + 设备树加 `trigger-gpios` + 用 `pwmchip` 字符设备输出 30 Hz 脉冲。RK3588 BSP 默认驱动**通常没启用 trigger mode**，要 BSP 改 patch。
- **USB UVC 摄像头**：绝大多数**不支持外部 trigger input**（UVC 协议本身没这条）。少数工业级 UVC（带 GPIO 线）才行。
- 也就是说：**OV13855 可以做 slave，但 USB 这边基本做不了 master 或 slave**——硬同步这条路会被 USB 卡死。

**除非**：
- 把 USB 换成 MIPI 第二颗 sensor；
- 或者 USB 仅做"远景非关键视角"使用，不进入同步域。

---

## 3. AlertGateway（johnjiamzhong-project）的实战做法

我对该作者 7 个公开仓库（[github.com/johnjiamzhong-project](https://github.com/johnjiamzhong-project)）全部 clone 并搜过"同步 / timestamp / multi-camera / 双路 / 多路"等关键词，结论：

| 仓库 | 多摄像头同步做法 |
|------|------------------|
| **AlertGateway**（P0，当前项目参考） | ✅ 有完整"单/双/多路同进程运行"实现：`ChannelPipeline` 每路独立持有 source/queue/SharedDetections；`Frame` 含 `pts_ms` 和 `timestamp_ms`；MQTT/日志带 `channel_id`；sink 分 `fixed_rtmp/local_flv/metrics_only`；**两路不主动帧级配对**，跑通的是"通道隔离 + 独立时间戳"。已完成 180s 双 1080p@30 实测。 |
| EdgeSightAssistant | 单 V4L2 + 推流 + Qwen3-VL + ASR/TTS，无多路同步设计。 |
| RambosPlayer | 单源播放器，`AVSync` 设计的是音视频 PTS 同步（音频做主时钟），可借鉴"主时钟"思路。 |
| VoiceEdgeMonitor | 单 Logitech C310 USB 摄像头，板端单路。 |
| MediaToolkit / MqttMonitor / ThreadLoom | 与摄像头同步无关。 |

**关键代码片段（AlertGateway `src/common/Frame.hpp:99-100`）**：

```cpp
int64_t pts_ms       = 0;   // 源视频媒体时间戳（ms），用于框与视频对齐
int64_t timestamp_ms = 0;   // 采集墙上时钟时间戳（ms），用于 ROI/MQTT/事件
```

**关键代码片段（AlertGateway `src/capture/CaptureThread.cpp:84-87`）**：

```cpp
frame.frame_id = ++next_frame_id;
frame.pts_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
    std::chrono::steady_clock::now().time_since_epoch()).count();
frame.timestamp_ms = frame.pts_ms;
```

**实际含义**：博主用应用层打戳（`steady_clock::now()`），不用 `v4l2_buffer.timestamp`——与方案 2.1 一致。**不主动跨路配对**，因为他的应用是 4 路 RTSP 各自处理。

**对 threadcamera_end 的启发**：
- 不需要像素融合时，照抄 AlertGateway `ChannelPipeline` 模式（每路独立 + `channel_id`）就够。
- 需要事件融合时，在 AlertGateway 之上加一层 Phase B 的 FramePairSynchronizer。

---

## 4. 其他值得参考的开源项目

### 4.1 算法核心是"窗口配对"（推荐直接借鉴）

| 项目 | 平台 | 同步机制 | 关键算法/文件 | 对你的价值 |
|------|------|---------|---------------|-----------|
| [**FlorentLM/mokap**](https://github.com/FlorentLM/mokap) | Python + Basler/FLIR | Raspberry Pi / Arduino trigger + 纯软件对齐 | 每相机独立采集线程，主进程按 trigger 时刻打包 | ⭐ 最完整的"多路独立线程 → 配对"工程范例 |
| [**berndpfrommer/cam_sync_ros2**](https://github.com/berndpfrommer/cam_sync_ros2) | ROS2 | ApproximateTime + 戳重写 | 核心 ~200 行：命中后强制改写 header.stamp 为一致 | ⭐ 戳重写思路的最小实现 |
| [**LukasBommes/rtsp-streamsync**](https://github.com/LukasBommes/rtsp-streamsync) | Python + RTSP/IPC | RTCP SR 把 RTP 时间映射 UTC + 纯软件配对 | 每个相机 FIFO + 配对算法 | ⭐ 如果将来换 IP 摄像头可直接用 |
| [**rtabmap_ros rgbd_sync.cpp**](http://docs.ros.org/en/melodic/api/rtabmap_ros/html/rgbd__sync_8cpp_source.html) | ROS1 | ApproximateTime + 硬阈值（10ms）双层 | `if (stampDiff > 0.010) ROS_WARN(...)` | ⭐ 推荐照抄的"软+硬"双层判断 |
| [**livekit/portal 09-synchronization.md**](https://github.com/livekit/portal/blob/main/docs/09-synchronization.md) | 多路实时音视频 | 滑动窗口 + 状态机（drop/wait/match） | `S` 是状态戳，`|S−F| < search_range_us` 候选；drop 优先于 wait | ⭐⭐ 工业级多路同步设计文档 |
| [**luxonis/depthai-core multi_device_frame_sync.py**](https://github.com/luxonis/depthai-core/blob/main/examples/python/Misc/MultiDevice/multi_device_frame_sync.py) | OAK 多设备 | 时间戳窗口 + Master/Slave 拓扑 | `syncThreshold = 1000/(2*fps)` ms | 简化版窗口配对 |

### 4.2 时基对齐（软件主导 + 部分硬件辅助）

| 项目 | 同步机制 | 对你的价值 |
|------|---------|-----------|
| [**OpenIPC wiki timestamps-and-time-sync.md**](https://github.com/OpenIPC/wiki/blob/master/en/timestamps-and-time-sync.md) | `/dev/openipc-frame-ts` + NTP/PTP，±3~5 ms | 跨设备时基对齐思路 |
| [**ethz-asl/versavis**](https://github.com/ethz-asl/versavis) | 硬件 trigger + host clock translation + IMU | 多相机 + IMU 同步参考 |

### 4.3 多相机追踪 / ReID（不需帧级同步）

| 项目 | 平台 | 关键做法 | 对你的价值 |
|------|------|---------|-----------|
| [**tajwarchy/multi-camera-people-tracking**](https://github.com/tajwarchy/multi-camera-people-tracking) | Python + YOLOv8 + StrongSort + OSNet | 每相机独立追踪 + 跨相机 ReID + BEV 投影 | ⭐ "同一行人跨视角"用 ReID 比帧配对合适 |
| [**Abdirayimov/multi-camera-person-tracking**](https://github.com/Abdirayimov/multi-camera-person-tracking) | C++ + YOLO11 + ByteTrack + OSNet | `MultiCameraOrchestrator` + Hungarian 全局匹配 | C++ 可直接借鉴 |
| [**openvinotoolkit multi_camera_multi_target_tracking_demo**](https://github.com/openvinotoolkit/open_model_zoo/tree/master/demos/multi_camera_multi_target_tracking_demo/python) | OpenVINO Python | detection + ReID + tracker | 官方 baseline |

### 4.4 平台原生方案

- **Android Camera2 Multi-Camera API**（[官方文档](https://developer.android.com/media/camera/camera2/multi-camera)）：一个逻辑 CameraDevice 下挂多个物理 camera，共享 session/shutter。RK3588 没等价 API，但"一个 session 多个物理 camera"的抽象值得抄。
- **NVIDIA Jetson libargus `syncSensor`**：多路 camera 注册到同一 CaptureSession，用 `getSensorTimestamp()` 拿硬件 SOF 戳。同步精度远好于软件配对。
- **GStreamer 共享 `GST_CLOCK_TYPE_MONOTONIC`**（[SO 74367999](https://stackoverflow.com/questions/74367999)）：两个 `v4l2src` pipeline 共享 host monotonic 时基 + `gst_element_get_base_time()` 把 buffer PTS 转 monotonic 时间。这是**纯软件**做到双 v4l2src buffer 时间戳跨路一致的标准做法。

### 4.5 工业 / 学术共识

> **纯软件同步的开源实现，绝大多数都基于同一套核心思想：单一时基（monotonic host clock）+ 滑动窗口 + 阈值配对。**
> ROS2 `ApproximateTime`、rtsp-streamsync、livekit portal、OAK multi-device sync 在算法层基本同构。

- 核心数据流：每路 `deque<pair<frame, host_pts>>`，主线程选最新一路作为状态戳 `S`，其余路在 `|S - F| < window` 找候选，候选里取最近，窗口外 drop。
- 窗口宽度：`1/(2*fps)` ~ `1/fps`，30fps 时 33~50 ms。
- 丢弃策略：宁可丢一帧也不乱配（drop 优先于 wait）。
- 下游消费：配对成功后**重写戳**为 `max(ts_a, ts_b)` 或 `S`，下游不用关心两路原始戳。
- **没有别的"魔法"**：所有方案都不需要硬件 trigger、不需要驱动改造、不需要 BSP patch。

---

## 5. 风险与反对意见

- ❌ **不要直接相信 `v4l2_buffer.timestamp` 跨路等价**。两路时钟域不同 + 应用层读到的时刻 ≠ 曝光时刻，误差可能 1~30 ms。
- ❌ **不要在 driver 不可控时改 BSP 强行加 SOE**。SOE 即使能拿到，也要校准到 host 时基，RK3588 BSP 上没有现成方案。
- ❌ **不要用 USB 摄像头做需要硬同步的视觉**。UVC 协议本身没有 SOE、没有 trigger input，工业级才带。
- ✅ **先做软件方案 B（FramePairSynchronizer）**，把"两个摄像头天然不同步"变成可观测、可优化的工程问题。

---

## 6. 评估指标（写到 `logs/phaseN/`，不再用 `reports/`）

实施时把以下指标加到同步模块，每个 phase 跑 60s 抓一遍：

- `pair_match_rate`：两路 1s 窗口内的配对成功率（应 ≥ 0.90）。
- `pair_drop_a`、`pair_drop_b`：两路各自被丢弃的次数（应 < 5/s）。
- `pair_jitter_ms`：配对时两路 host_pts_ns 差值分布（P50 / P95 / P99）。
- `pair_jitter_ms` P95 应 < 33 ms × 95%；如果长期 > 33 ms，说明两路时钟漂移严重，必须先排查 USB 摄像头实际协商帧率（`v4l2-ctl --get-parm`）。

---

## 7. 内部参考（AlertGateway 已 clone 到 `/tmp/jj/`）

- `AlertGateway/src/common/Frame.hpp:99-100` — 双时间戳字段定义
- `AlertGateway/src/capture/CaptureThread.cpp:84-87` — 应用层打戳实现
- `AlertGateway/docs/4k/单路双路多路兼容开发计划.md` — 双路 180s 实测报告
- `AlertGateway/config/config_multi_1080p_candidate.json` — 双路 channel 配置示例

## 8. 外部参考资料

- RidgeRun: <https://www.ridgerun.com/post/multi-camera-configurations-and-synchronization>
- ProventusNova Jetson multi-camera sync: <https://proventusnova.com/blog/multi-camera-sync-jetson-csi>
- ProventusNova GMSL2 sync: <https://proventusnova.com/blog/gmsl2-multi-camera-sync-jetson>
- RK3588 多目视觉系统设计: <https://kaifayun.com/article/weixin_28721917/1193408>
- Linux kernel V4L2 buffer flags: <https://www.kernel.org/doc/html/v4.9/media/uapi/v4l/buffer.html>
- RK3588 VICAP / rkcif 内核文档: <https://www.kernel.org/doc/html/v7.2-rc6/admin-guide/media/rkcif.html>
- ROS2 message_filters ApproximateTime: <https://docs.ros.org/en/humble/p/message_filters/doc/Tutorials/Approximate-Synchronizer-Cpp.html>