#!/usr/bin/env bash
set -u
set -o pipefail

# Phase1/2 自动 A/B；Phase3 固定 RGA+zero-copy+Latest，只改变 worker 数量。
phase=""
duration=15
binary=""
binary_explicit=0
model="/home/elf/threadcamera_end/weight/rk3588/yolov5s.rknn"
camera="/dev/video11"
telemetry_sudo=0

while (($# > 0)); do
    case "$1" in
        --phase) phase="${2-}"; shift 2 ;;
        --duration) duration="${2-}"; shift 2 ;;
        --binary) binary="${2-}"; binary_explicit=1; shift 2 ;;
        --model) model="${2-}"; shift 2 ;;
        --camera) camera="${2-}"; shift 2 ;;
        --telemetry-sudo) telemetry_sudo=1; shift ;;
        *) echo "[ERROR] 未知参数: $1" >&2; exit 2 ;;
    esac
done

if [[ "$phase" != "1" && "$phase" != "2" && "$phase" != "3" ]]; then
    echo "[ERROR] --phase 仅支持 1、2 或 3" >&2
    exit 2
fi
if ((binary_explicit == 0)); then
    if [[ "$phase" == "1" ]]; then
        binary="./build/yolov5_phase1"
    elif [[ "$phase" == "2" ]]; then
        binary="./build/yolov5_phase2"
    else
        binary="./build/yolov5_phase3"
    fi
fi
minimum_duration=6
if [[ "$phase" == "3" ]]; then minimum_duration=9; fi
if [[ ! "$duration" =~ ^[0-9]+$ ]] || ((duration < minimum_duration || duration > 86400)); then
    echo "[ERROR] --duration 必须是 ${minimum_duration}..86400 的整数" >&2
    exit 2
fi
if [[ ! -x "$binary" || ! -r "$model" || ! -e "$camera" ]]; then
    echo "[ERROR] binary/model/camera 不可用: $binary $model $camera" >&2
    exit 2
fi

mkdir -p reports || exit 1
raw="reports/phase${phase}_raw.log"
telemetry="reports/phase${phase}_telemetry.csv"
metrics="reports/phase${phase}_metrics.csv"
summary="reports/phase${phase}_summary.txt"
: >"$raw" || exit 1
: >"$telemetry" || exit 1

run_seconds=$((duration / 2))
if [[ "$phase" == "3" ]]; then run_seconds=$((duration / 3)); fi

run_case() {
    local label="$1"
    local preprocess="$2"
    local queue="$3"
    local io_mode="$4"
    local worker_count="${5-3}"
    local io_args=()
    if [[ "$phase" == "2" || "$phase" == "3" ]]; then
        io_args=(--io "$io_mode")
    fi
    echo "RUN_BEGIN label=$label preprocess=$preprocess queue=$queue io=$io_mode workers=$worker_count" | tee -a "$raw"
    "$binary" "$model" "$worker_count" \
        --preprocess "$preprocess" --queue "$queue" "${io_args[@]}" \
        --headless --no-audio --no-video-output \
        --camera "$camera" --duration "$run_seconds" >>"$raw" 2>&1 &
    local app_pid=$!
    if ((telemetry_sudo != 0)); then
        if ! sudo -n true 2>/dev/null; then
            echo "[ERROR] --telemetry-sudo 需要预先建立 sudo 凭据缓存" | tee -a "$raw"
            kill "$app_pid" 2>/dev/null || true
            wait "$app_pid" 2>/dev/null || true
            return 1
        fi
        sudo -n python3 tools/telemetry.py \
            --pid "$app_pid" --output "$telemetry" --label "$label" &
    else
        python3 tools/telemetry.py --pid "$app_pid" --output "$telemetry" --label "$label" &
    fi
    local telemetry_pid=$!
    wait "$app_pid"
    local app_exit=$?
    wait "$telemetry_pid" 2>/dev/null || true
    echo "RUN_END label=$label exit=$app_exit" | tee -a "$raw"
}

if [[ "$phase" == "1" ]]; then
    run_case A opencv fifo copy
    run_case B rga latest copy
    python3 tools/summarize_phase1.py \
        --raw "$raw" --telemetry "$telemetry" --csv "$metrics" --summary "$summary"
elif [[ "$phase" == "2" ]]; then
    parity_binary="$(dirname "$binary")/zero_copy_parity_smoke"
    if [[ ! -x "$parity_binary" ]]; then
        echo "[ERROR] 缺少固定帧 parity 程序: $parity_binary" >&2
        exit 1
    fi
    "$parity_binary" "$model" >>"$raw" 2>&1
    parity_exit=$?
    echo "PARITY_EXIT=$parity_exit" | tee -a "$raw"
    run_case A rga latest copy
    run_case B rga latest zero-copy
    python3 tools/summarize_phase2.py \
        --raw "$raw" --telemetry "$telemetry" --csv "$metrics" --summary "$summary"
else
    run_case W1 rga latest zero-copy 1
    run_case W2 rga latest zero-copy 2
    run_case W3 rga latest zero-copy 3
    python3 tools/summarize_phase3.py \
        --raw "$raw" --telemetry "$telemetry" --csv "$metrics" --summary "$summary"
fi
