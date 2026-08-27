#!/usr/bin/env bash
# Phase12 NPU矩阵：只改变每路推理FPS和worker数，其余变量固定。

set -u
set -o pipefail

duration="${PHASE12_DURATION:-8}"
output_dir="${PHASE12_OUTPUT_DIR:-logs/phase12/matrix}"
binary="${PHASE12_BINARY:-./build-phase11/yolov5_phase11}"
model="${PHASE12_MODEL:-/home/elf/threadcamera_end/weight/rk3588/yolov5s.rknn}"
front_camera="${PHASE12_FRONT_CAMERA:-/dev/video11}"
near_camera="${PHASE12_NEAR_CAMERA:-/dev/v4l/by-id/usb-DL-210722_Integrated_Camera-video-index0}"

if [[ ! "$duration" =~ ^[0-9]+$ ]] || ((duration < 5 || duration > 300)); then
    echo "[ERROR] PHASE12_DURATION必须是5..300秒" >&2
    exit 2
fi
if [[ ! -x "$binary" || ! -r "$model" || ! -e "$front_camera" || ! -e "$near_camera" ]]; then
    echo "[ERROR] binary/model/camera不可用" >&2
    exit 2
fi
if ! sudo -n true 2>/dev/null; then
    echo "[ERROR] 请先在同一终端执行sudo -v，NPU debugfs采样需要权限" >&2
    exit 1
fi
mkdir -p "$output_dir" || exit 1

# 中文说明：记录实际软件/BSP环境，避免把本轮数字外推到其他RK3588镜像。
{
    date --iso-8601=seconds
    uname -a
    "$binary" --help 2>&1 | head -1
    cat /sys/kernel/debug/rknpu/version 2>/dev/null || true
    cat /sys/class/devfreq/fdab0000.npu/cur_freq 2>/dev/null || true
} >"$output_dir/environment.log"

run_case() {
    local front_fps="$1"
    local near_fps="$2"
    local workers="$3"
    local label="F$(printf '%02d' "$front_fps")_N$(printf '%02d' "$near_fps")_W${workers}"
    local raw="$output_dir/${label}_raw.log"
    local load="$output_dir/${label}_npu_load.log"
    local telemetry="$output_dir/${label}_telemetry.csv"

    : >"$raw"
    : >"$load"
    : >"$telemetry"
    echo "CASE_BEGIN label=$label front_fps=$front_fps near_fps=$near_fps workers=$workers"
    "$binary" "$model" "$workers" \
        --preprocess rga --queue latest --io zero-copy \
        --headless --no-video-output --no-audio --no-audio-capture \
        --camera "$front_camera" --near-camera "$near_camera" \
        --infer-fps-front "$front_fps" --infer-fps-near "$near_fps" \
        --pair-window-ms 33 --pair-queue-size 4 \
        --event-fusion-window-ms 150 --duration "$duration" >"$raw" 2>&1 &
    local app_pid=$!
    python3 tools/telemetry.py --pid "$app_pid" --output "$telemetry" --label "$label" &
    local telemetry_pid=$!
    while kill -0 "$app_pid" 2>/dev/null; do
        # date输出CLOCK_REALTIME，仅用于给低频debugfs采样排序，不冒充单调时钟。
        printf 'wall_time_ns=%s ' "$(date +%s%N)"
        sudo -n cat /sys/kernel/debug/rknpu/load 2>/dev/null || echo "NPU_LOAD_READ_FAILED"
        sleep 0.2
    done >"$load"
    wait "$app_pid"
    local app_rc=$?
    wait "$telemetry_pid" 2>/dev/null || true
    echo "CASE_END label=$label exit=$app_rc"
    return "$app_rc"
}

# 交错worker顺序，降低固定的温升顺序偏差。
matrix=(
    "5 5 1" "5 5 2" "5 5 3"
    "15 15 2" "15 15 3" "15 15 1"
    "30 5 3" "30 5 1" "30 5 2"
    "30 15 1" "30 15 3" "30 15 2"
    "30 30 2" "30 30 1" "30 30 3"
)

failures=0
for item in "${matrix[@]}"; do
    read -r front_fps near_fps workers <<<"$item"
    run_case "$front_fps" "$near_fps" "$workers" || failures=$((failures + 1))
done

echo "MATRIX_END cases=${#matrix[@]} failures=$failures"
((failures == 0))
