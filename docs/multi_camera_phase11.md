# Phase 11：异构双摄事件级软同步

## 1. 目标与边界

OV13855（FRONT）继续负责前向道路语义，Microdia USB UVC（NEAR）补充脚下前方近场。
两颗摄像头没有共同触发与共同曝光时钟，因此本项目不宣称双目、深度或曝光同步；融合
单位是安全事件，而不是像素或检测框实例。

## 2. 数据流

```text
OV13855 NV12 ─→ FRONT Capture ─→ Latest[FRONT] ─┐
                                                ├→ shared 3-worker RKNN pool
USB MJPEG ─→ jpegdec/NV12 ─→ NEAR Capture ─→ Latest[NEAR] ─┘
        │
        └→ CLOCK_MONOTONIC metadata → FramePairSynchronizer（仅诊断）

Detection(FRONT/NEAR)
→ SceneState[FRONT/NEAR]
→ MultiCameraEventFusion(150 ms)
→ Priority TTS / ASR query
```

每路只有一个待处理槽。NPU 忙时覆盖同一路旧帧，两路通过 round-robin 领取 worker，
不会建立无界 FIFO。最终 ELF2 配置是 FRONT/NEAR 均为 30 FPS 上限、共享三个 RKNN
context；三轮 A/B 证明三核均衡并降低 NEAR Frame Age P95。

## 3. 时间语义

- `host_pts_ns`：成功取帧后立即调用 `clock_gettime(CLOCK_MONOTONIC)`；用于软件配对。
- `driver_pts_ns`：OpenCV/GStreamer 路径当前无法可靠取得，保留字段并输出 0。
- 相同 `frame_id` 不表示同一曝光时刻；两个 DQBUF/应用取帧时刻接近也不表示曝光同步。
- 33 ms 最近邻配对只量化到达时差。SafetyEventEngine 不等待配对结果。
- 150 ms 事件窗允许两路风险升级为一次融合播报；同类事件继续受 cooldown 去重。

## 4. 摄像头职责

- FRONT：道路车辆、行人、交通灯和原有 ROI 风险；保留 OV13855 标定距离。
- NEAR：当前模型已有类别在底部/中央 ROI 的近场风险；未独立标定时只说“近处有障碍”，
  不输出米数。
- 当前 YOLOv5 未训练台阶、坑洞、路沿或可行走区域，禁止宣传这些能力。

## 5. 故障降级

NEAR 是 optional。by-id 不存在或连续 5 次打开失败时，NEAR 线程输出 WARN 后退出；
FRONT、NPU、SafetyEvent 与音频继续运行。自动热插拔重连没有实现，列为 Backlog。

## 6. ELF2 实测

统一命令：

```bash
# 中文说明：三组 5 秒性能 case + 独立 USB 缺失 smoke。
./tools/bench.sh --phase 11 --duration 15 \
  --binary ./build-phase11/yolov5_phase11
```

| Case | FRONT processed | NEAR processed/captured | FRONT E2E P95 |
|---|---:|---:|---:|
| SINGLE_FINAL | 140 | 0 | 60.682 ms |
| DUAL_CAPTURE | 141 | 0 / 141 | 60.689 ms |
| DUAL_AI_FUSION | 141 | 142 / 142 | 61.790 ms |
| FALLBACK | 141 | 0 | 60.588 ms |

双路 AI 相对单摄 FRONT P95 回退 1.825%，低于 15% 门。同步 `P95=30.265 ms`，
三核任务均衡且两路均接近 28 FPS。原始证据见 `logs/phase11/`。

## 7. 当前局限

- USB MJPEG→软件 `jpegdec`→NV12 在最终环境实测可接近 30 FPS。
- 没有硬件 trigger、曝光 SOF 或跨 Sensor 标定。
- 融合规则和三类查询已通过确定性场景测试；真实道路双风险摆拍未完成。
- Debug `--dual-display` 已编译，但本轮 headless 性能验收未在 VNC 人工观察。

最终启动应保持桌面用户权限以访问 PulseAudio：先执行 `sudo -v`，再执行
`./scripts/start.sh`；脚本只通过 `sudo -n` 修改/恢复 sysfs，并在 EXIT trap 回读 stock。
