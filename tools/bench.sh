#!/usr/bin/env bash
set -u
set -o pipefail

# Phase 1 自动 A/B：A=OpenCV+FIFO，B=RGA+Latest Frame；默认关闭显示、音频和录像。
phase=""
duration=15
binary="./build/yolov5_phase1"
model="/home/elf/threadcamera_end/weight/rk3588/yolov5s.rknn"
camera="/dev/video11"

while (($# > 0)); do
    case "$1" in
        --phase) phase="${2-}"; shift 2 ;;
        --duration) duration="${2-}"; shift 2 ;;
        --binary) binary="${2-}"; shift 2 ;;
        --model) model="${2-}"; shift 2 ;;
        --camera) camera="${2-}"; shift 2 ;;
        *) echo "[ERROR] 未知参数: $1" >&2; exit 2 ;;
    esac
done

if [[ "$phase" != "1" ]]; then
    echo "[ERROR] 当前脚本仅实现 --phase 1" >&2
    exit 2
fi
if [[ ! "$duration" =~ ^[0-9]+$ ]] || ((duration < 6 || duration > 86400)); then
    echo "[ERROR] --duration 必须是 6..86400 的整数" >&2
    exit 2
fi
if [[ ! -x "$binary" || ! -r "$model" || ! -e "$camera" ]]; then
    echo "[ERROR] binary/model/camera 不可用: $binary $model $camera" >&2
    exit 2
fi

mkdir -p reports || exit 1
raw="reports/phase1_raw.log"
telemetry="reports/phase1_telemetry.csv"
metrics="reports/phase1_metrics.csv"
summary="reports/phase1_summary.txt"
: >"$raw" || exit 1
: >"$telemetry" || exit 1

run_seconds=$((duration / 2))

run_case() {
    local label="$1"
    local preprocess="$2"
    local queue="$3"
    echo "RUN_BEGIN label=$label preprocess=$preprocess queue=$queue" | tee -a "$raw"
    "$binary" "$model" 3 \
        --preprocess "$preprocess" --queue "$queue" \
        --headless --no-audio --no-video-output \
        --camera "$camera" --duration "$run_seconds" >>"$raw" 2>&1 &
    local app_pid=$!
    python3 tools/telemetry.py --pid "$app_pid" --output "$telemetry" --label "$label" &
    local telemetry_pid=$!
    wait "$app_pid"
    local app_exit=$?
    wait "$telemetry_pid" 2>/dev/null || true
    echo "RUN_END label=$label exit=$app_exit" | tee -a "$raw"
}

run_case A opencv fifo
run_case B rga latest

python3 tools/summarize_phase1.py \
    --raw "$raw" --telemetry "$telemetry" --csv "$metrics" --summary "$summary"
