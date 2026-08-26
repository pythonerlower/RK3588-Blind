#!/usr/bin/env bash
# 最终启动入口（Phase 10）。
#
# 职责：
#   1. 检查摄像头 / 音频 / RKNN / MPP 依赖；
#   2. 应用 Phase 5 已验证的 balanced sysfs profile；
#   3. 启动 yolov5_phase9；
#   4. 在退出（无论成功或失败）时无条件恢复 stock 快照。
#
# 该脚本不复制任何 per-phase 测试编排；测试场景继续走 tools/bench.sh。

set -euo pipefail

# 中文说明：所有相对路径都相对仓库根目录，确保脚本在任意 cwd 下行为一致。
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
cd "${REPO_ROOT}"

CONFIG_FILE="${REPO_ROOT}/config/default.yaml"
if [[ ! -r "${CONFIG_FILE}" ]]; then
    echo "[ERROR] 缺少默认配置: ${CONFIG_FILE}" >&2
    exit 1
fi

# 中文说明：依赖检查。任何一项缺失立刻终止，避免运行时延迟报错。
check_binary() {
    local binary="$1"
    [[ -x "${binary}" ]] || { echo "[ERROR] 缺少可执行文件: ${binary}" >&2; exit 1; }
}

check_binary "/usr/bin/arecord"
check_binary "/usr/bin/amixer"
check_binary "/usr/bin/espeak-ng"
check_binary "/usr/bin/ffmpeg"

RUNTIME_BINARY="${REPO_ROOT}/build-phase9/yolov5_phase9"
check_binary "${RUNTIME_BINARY}"

YOLOV5_MODEL="/home/elf/threadcamera_end/weight/rk3588/yolov5s.rknn"
[[ -r "${YOLOV5_MODEL}" ]] || { echo "[ERROR] 缺少 YOLOv5 模型: ${YOLOV5_MODEL}" >&2; exit 1; }

CAMERA_NODE="/dev/video11"
[[ -e "${CAMERA_NODE}" ]] || { echo "[ERROR] 摄像头不可用: ${CAMERA_NODE}" >&2; exit 1; }

DEPS_ROOT="/home/elf/rk3588_blind_deps/phase6"
SHERPA_ROOT="${DEPS_ROOT}/sherpa-onnx-v1.12.23-linux-aarch64-shared-cpu"
[[ -r "${DEPS_ROOT}/silero_vad.onnx" ]] || { echo "[ERROR] 缺少 Silero VAD 模型: ${DEPS_ROOT}/silero_vad.onnx" >&2; exit 1; }
[[ -r "${SHERPA_ROOT}/lib/libsherpa-onnx-c-api.so" ]] || { echo "[ERROR] 缺少 sherpa-onnx runtime: ${SHERPA_ROOT}" >&2; exit 1; }

MIC_GAIN_KEEP=1
restore_profile() {
    # 中文说明：无论主程序以何种原因退出，都必须恢复启动前的 sysfs 快照。
    if [[ "${MIC_GAIN_KEEP}" -eq 1 ]] && [[ -x "${REPO_ROOT}/scripts/perf_profile.sh" ]]; then
        sudo -n "${REPO_ROOT}/scripts/perf_profile.sh" stock || echo "[WARN] perf_profile stock 恢复失败，请手动恢复" >&2
    fi
}
trap restore_profile EXIT INT TERM

# 中文说明：balanced 是 Phase 5 ELF2 三轮实测的最优解；只调整性能核频率和
# 220 μs CPUIdle state1，不动 NPU/DDR/CPUIdle 全锁频。
if [[ -x "${REPO_ROOT}/scripts/perf_profile.sh" ]]; then
    sudo -n "${REPO_ROOT}/scripts/perf_profile.sh" balanced || {
        echo "[ERROR] 无法应用 balanced sysfs profile" >&2
        exit 1
    }
    PERFORMANCE_CPUS="$(sudo -n "${REPO_ROOT}/scripts/perf_profile.sh" print-performance-cpus)" || {
        echo "[ERROR] 无法识别性能核 cpufreq policy" >&2
        exit 1
    }
else
    echo "[WARN] 缺少 scripts/perf_profile.sh，将以默认 governor 运行" >&2
    PERFORMANCE_CPUS="auto"
fi

# 中文说明：从配置推导最终 CLI。MIC 默认 keep，避免误触发硬件最大增益。
AUDIO_INPUT="plughw:CARD=rockchipnau8822,DEV=0"
AUDIO_OUTPUT="pulse"
MIC_GAIN_MODE="keep"
TTS_VOLUME=150
HALF_DUPLEX_MS=250

DURATION="${DURATION:-15}"

# 中文说明：headless 模式确保 benchmark 路径不被 GUI 污染；duration 默认 15 s。
set -x
exec "${RUNTIME_BINARY}" \
    "${YOLOV5_MODEL}" 1 \
    --preprocess rga \
    --queue latest \
    --io zero-copy \
    --worker-cpus "${PERFORMANCE_CPUS}" \
    --headless --no-video-output \
    --camera "${CAMERA_NODE}" \
    --duration "${DURATION}" \
    --audio --audio-capture --audio-input "${AUDIO_INPUT}" \
    --audio-output "${AUDIO_OUTPUT}" \
    --mic-gain "${MIC_GAIN_MODE}" \
    --tts-backend espeak --tts-voice cmn --tts-volume "${TTS_VOLUME}" \
    --safety-roi "0.25,0.45,0.75" \
    --key-classes "person,bicycle,car,motorcycle,bus,traffic light" \
    --half-duplex-guard-ms "${HALF_DUPLEX_MS}"
