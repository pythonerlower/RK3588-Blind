# Phase 6 开发与调试记录

## 设计

```text
ALSA MIC 16k/mono/S16_LE
  → 非阻塞 capture thread
  → 32 帧 Drop-Oldest PCM queue
  → sherpa-onnx Silero VAD
  → SenseVoice INT8 CPU worker
  → AsrResult / 5 类固定命令

AudioMessage{text, priority, timestamp}
  → bounded playback queue
  → libespeak-ng retrieval callback
  → 长期 ALSA pulse handle
```

- capture 不调用 VAD/ASR；队列满时覆盖最旧帧并记录序号缺口，ASR 慢不会反压 MIC。
- 消费端发现 PCM sequence 不连续时重置 VAD，禁止把断裂音频拼成伪语句。
- eSpeak 使用库 API，不拼 shell 命令；播放 worker 在进程生命周期内只打开一次设备。
- Phase6 使用独立 `yolov5_phase6` 目标，Phase5 可执行仍为可恢复基线。
- `AudioMessage` 本阶段只包含计划要求的三个字段；抢占、TTL、event_id 留给 Phase7。

## 上游与板端依赖

- VoiceEdgeMonitor 架构参考提交：`c7db316756fd8786e9cd211e6e92814f2276ef08`；仅参考
  ALSA/有界队列/线程解耦思想，没有复制其源码。
- sherpa-onnx：`v1.12.23` / `7e227a529be6c383134a358c5744d0eb1cb5ae1f`。
- SenseVoice：`sherpa-onnx-sense-voice-zh-en-ja-ko-yue-int8-2024-07-17`。
- VAD：官方 `silero_vad.onnx`。
- ELF2 外部资源：`/home/elf/rk3588_blind_deps/phase6`，不提交模型和运行库。
- ALSA capture 稳定名：`plughw:CARD=rockchipnau8822,DEV=0`；playback 使用共享
  `pulse` sink，避免与桌面 PulseAudio 争抢硬件 PCM。

下载物 SHA-256：

```text
runtime tar.bz2  6cfdc6d905cc2a3d972b433c103c937120f6d555c233f9660b71b63941456311
SenseVoice INT8  7d1efa2138a65b0b488df37f8b89e3d91a60676e416f515b952358d83dfd347e
silero_vad.onnx  9e2449e1087496d8d4caba907f23e0bd3f78d91fa552479bb9c23ac09cbb1fd6
libasound2-dev   60a1144510d7a4b99d647eb9f9852519e89b69692fb377be580c241a247b11e2
v1.12.23 c-api.h e89d4b3c3b1c580bccea132654b077aca939d5301f6fefb7c003eaa47dba618e
```

## 调试闭环

### ELF2 APT DNS 失败

板端无法解析 `ports.ubuntu.com`，在线安装 `libasound2-dev` 在下载前失败，dpkg 未改变。
宿主机从 Ubuntu 官方源下载与板上 `libasound2 1.2.6.1-1ubuntu1` 完全匹配的 ARM64 包，
核对 Package/Version/Architecture/Depends 和 SHA-256 后离线安装，避免顺带升级运行库。

### eSpeak 中文 voice 初始化失败

`espeak_SetVoiceByName("zh")` 返回 `EE_NOT_FOUND(2)`。`--voices=zh` 中 `zh` 实际指向
未安装的 MBROLA `mb/mb-cn1`；板上内置普通话 voice 是 `cmn`。改用 `cmn` 后初始化通过。

### playback 设备 EBUSY

直接打开 `plughw:CARD=rockchipnau8822,DEV=0` 返回 `EBUSY(-16)`。`fuser` 和 `pactl`
确认 PulseAudio 管理 NAU8822，`aplay -D pulse` 静音 probe 成功。播放端改用长期
`pulse` handle；MIC 仍用稳定硬件 CARD 名。

### capture 配置成功但零帧

首轮 25 秒闭环中 `AUDIO_CAPTURE_CONFIG` 成功且无错误，但 `captured_frames=0`。根因是
NONBLOCK capture 在 `snd_pcm_prepare()` 后尚未自动 RUNNING，线程先 wait 会永远等不到
首 period。补充并检查 `snd_pcm_start()` 后，20 秒采到 320,512 样本且零 overrun。

### 声学回采命令准确率不足

扬声器→MIC 回采能稳定触发 VAD/ASR，但 eSpeak 声学链路把 4 条命令合并/误识别，不能
作为命令准确率证据。按 Plan 允许的预置短 WAV 路径，使用 16 kHz mono S16_LE 文件
逐条复现；5 条中 3 条正确归类。没有为另外两条近音错句添加过拟合别名。
