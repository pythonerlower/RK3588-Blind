# Phase 9 Final Integration Notes — 2026-08-26

## Phase 9 定位

Phase 9 是 Phase 1–8 的最终集成阶段，目标不是继续叠加新模型，而是把
ELF2 上已经实测有效的能力串成一个完整的多模态盲人道路安全系统，作为
Phase 10 工程收口的事实基础。

## 代码与配置

- 新增运行时配置契约 `src/runtime/phase9_config.{h,cpp}`：
  - 解析 `--safety-roi`、`--key-classes`、`--mic-gain`、`--tts-volume`
    等 CLI 文本，不访问硬件，纯逻辑、可在宿主机单元测试覆盖。
  - 复用项目既有的 `ParseFloatInRange` 边界、字符串合法性、唯一性约束。
- 新增 `src/audio/pcm_channel_mapper.{h,cpp}`：把单声道 eSpeak WAV 转为
  左右反相的立体声信号，适配 ELF2 V1.2 原理图上 P19 的 LSPKOUT/RSPKOUT
  差分负载；写入 persistent ALSA 时按 frame × channels 计算 offset。
- 调整 `src/main_thread_camera.cpp`：
  - 默认启用 Phase 6/7/8 runtime；保留 headless/display/duration 等既有参数。
  - 增加 `--mic-gain keep|max`（默认 keep），`--tts-volume 0..200`（默认 150）。
  - 移除运行期 `popen(amixer)` 路径，MIC 增益改由 ALSA control API 解析真实
    card 号并回读 ADC/PGA，任一步失败即阻止音频服务启动。
- 新增 `scripts/setup_mic_gain.sh`：固定宽度输入校验、NAU8822 身份检查、
  `PGA` 真实上限 63、严格退出 + 回读。
- 新增单元测试 `tests/phase9_unit_tests.cpp`：覆盖配置解析的合法/非法边界。
- 新增 `tools/summarize_phase9.py` 与 `tests/test_summarize_phase9.py`：
  对 BASELINE / CURRENT / FINAL 三组运行进行 CORE / PERF / MULTIMODAL /
  MEDIA / PROFILE_RESTORE / FINAL_PASS 判定。

## 验收证据（详见 `logs/phase9/phase9_verification.md`）

- 宿主机纯逻辑测试 15/15、ELF2 板端 ctest 15/15 通过。
- 3s 视觉 smoke：81 帧处理 0 失败，inference_avg_ms ≈ 25.456，E2E P95 ≈ 60 ms。
- 15 s 多模态测试：441 帧 0 失败；Audio 241,152 样本，overrun/error/PCM
  drop/ASR failure 均为 0；233 half-duplex 抑制；Safety 2 DANGER 触发。
- 15 s 最终集成测试：441 帧 0 失败；Media 441 编码帧 3.6 MB H.264，30.017
  fps，1.984 Mbps；ffprobe 验证 640×480 h264；自激 0；underrun 自动恢复。

## 关键教训

1. 采集与播放是两条独立的硬件链路，混在同一 ALSA mixer 上调增益只能解释
   现象一半的音量损失。
2. 使用 persistent ALSA 时必须按硬件原理图确认负载类型；P19 这种差分
   输出与单端 GND 输出对波形要求完全不同。
3. 历史脚本里未检查 `pclose()` 的 `popen(amixer)` 会出现“日志显示成功、
   实际控制错声卡”的伪成功，必须由 C/C++ 直接调用 ALSA control API。
4. 任何配置默认值都不应默认打开“最大增益”或“最高音量”，必须保留
   `--keep`/受限 range 给现场 A/B 使用。

## 下一步

Phase 10 在此分支基础上独立推进，目标：

- 把当前可执行配置与启动方式收口为 `config/default.yaml` 与 `scripts/start.sh`。
- 输出 `docs/architecture.md`、`docs/benchmark.md`、
  `docs/open_source_adoption.md`，统一引用各 phase 验证证据。
- 更新 `README.md` 与 `docs/PROJECT_STATE.md`，把当前 goal 标记为 Phase 9
  done、Next Step 指向 Phase 10 工程收口。
