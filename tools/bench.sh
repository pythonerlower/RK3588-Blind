#!/usr/bin/env bash
set -u
set -o pipefail

# Phase1/2 自动 A/B；Phase3 worker；Phase4 模型；Phase5 可恢复的系统单变量实验。
phase=""
duration=15
binary=""
binary_explicit=0
model="/home/elf/threadcamera_end/weight/rk3588/yolov5s.rknn"
relu_model="/home/elf/threadcamera_end/weight/rk3588/yolov5s_relu.rknn"
camera="/dev/video11"
input_video="/home/elf/threadcamera_end/build/output.avi"
profile_dir="models/build_logs"
telemetry_sudo=0
phase5_cases="stock,balanced,benchmark"

while (($# > 0)); do
    case "$1" in
        --phase) phase="${2-}"; shift 2 ;;
        --duration) duration="${2-}"; shift 2 ;;
        --binary) binary="${2-}"; binary_explicit=1; shift 2 ;;
        --model) model="${2-}"; shift 2 ;;
        --relu-model) relu_model="${2-}"; shift 2 ;;
        --camera) camera="${2-}"; shift 2 ;;
        --input-video) input_video="${2-}"; shift 2 ;;
        --profile-dir) profile_dir="${2-}"; shift 2 ;;
        --telemetry-sudo) telemetry_sudo=1; shift ;;
        --phase5-cases) phase5_cases="${2-}"; shift 2 ;;
        *) echo "[ERROR] 未知参数: $1" >&2; exit 2 ;;
    esac
done

if [[ "$phase" != "1" && "$phase" != "2" && "$phase" != "3" && "$phase" != "4" && "$phase" != "5" ]]; then
    echo "[ERROR] --phase 仅支持 1、2、3、4 或 5" >&2
    exit 2
fi
if ((binary_explicit == 0)); then
    if [[ "$phase" == "1" ]]; then
        binary="./build/yolov5_phase1"
    elif [[ "$phase" == "2" ]]; then
        binary="./build/yolov5_phase2"
    elif [[ "$phase" == "3" ]]; then
        binary="./build/yolov5_phase3"
    elif [[ "$phase" == "4" ]]; then
        # 板端按 Phase 隔离构建目录；普通 build 仍作为开发者本地默认回退。
        if [[ -x "./build-phase4/phase4_model_probe" ]]; then
            binary="./build-phase4/phase4_model_probe"
        else
            binary="./build/phase4_model_probe"
        fi
    else
        binary="./build-phase5/yolov5_phase5"
        [[ -x "$binary" ]] || binary="./build/yolov5_phase5"
    fi
fi
minimum_duration=6
if [[ "$phase" == "3" ]]; then minimum_duration=9; fi
if [[ "$phase" == "5" ]]; then minimum_duration=15; fi
if [[ ! "$duration" =~ ^[0-9]+$ ]] || ((duration < minimum_duration || duration > 86400)); then
    echo "[ERROR] --duration 必须是 ${minimum_duration}..86400 的整数" >&2
    exit 2
fi
if [[ ! -x "$binary" || ! -r "$model" ]]; then
    echo "[ERROR] binary/model 不可用: $binary $model" >&2
    exit 2
fi
if [[ "$phase" == "4" ]]; then
    if [[ ! -r "$relu_model" || ! -r "$input_video" ]]; then
        echo "[ERROR] ReLU model/固定视频不可用: $relu_model $input_video" >&2
        exit 2
    fi
else
    if [[ ! -e "$camera" ]]; then
        echo "[ERROR] camera 不可用: $camera" >&2
        exit 2
    fi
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

run_phase4_case() {
    local label="$1"
    local case_model="$2"
    echo "RUN_BEGIN label=$label model=$case_model fixed_input=$input_video" | tee -a "$raw"
    "$binary" "$case_model" --input-video "$input_video" \
        --frames 20 --warmup 3 --duration "$run_seconds" >>"$raw" 2>&1 &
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
    return "$app_exit"
}

run_phase4_profile() {
    local label="$1"
    local case_model="$2"
    local output_path="$3"
    echo "PROFILE_BEGIN label=$label output=$output_path" | tee -a "$raw"
    "$binary" "$case_model" --input-video "$input_video" \
        --frames 1 --warmup 1 --duration 0 \
        --profile-output "$output_path" >>"$raw" 2>&1
    local profile_exit=$?
    echo "PROFILE_END label=$label exit=$profile_exit" | tee -a "$raw"
    return "$profile_exit"
}

run_phase5_case() {
    local case_name="$1"
    local affinity_args=(--worker-cpus none)
    local performance_cpus=""
    echo "PROFILE_BEGIN label=$case_name profile=$case_name" | tee -a "$raw"
    if ! scripts/perf_profile.sh "$case_name" >>"$raw" 2>&1; then
        echo "PROFILE_END label=$case_name exit=1" | tee -a "$raw"
        return 1
    fi
    echo "PROFILE_END label=$case_name exit=0" | tee -a "$raw"
    if [[ "$case_name" == "affinity-a76" || "$case_name" == "affinity-a76-cpuidle" || "$case_name" == "balanced" || "$case_name" == "benchmark" ]]; then
        performance_cpus="$(scripts/perf_profile.sh print-performance-cpus)" || return 1
        affinity_args=(--worker-cpus "$performance_cpus")
    fi
    echo "RUN_BEGIN label=$case_name profile=$case_name worker_cpus=${affinity_args[1]}" | tee -a "$raw"
    "$binary" "$model" 1 --preprocess rga --queue latest --io zero-copy \
        "${affinity_args[@]}" --headless --no-audio --no-video-output \
        --camera "$camera" --duration "$run_seconds" >>"$raw" 2>&1 &
    local app_pid=$!
    python3 tools/telemetry.py --pid "$app_pid" --output "$telemetry" --label "$case_name" &
    local telemetry_pid=$!
    wait "$app_pid"
    local app_exit=$?
    wait "$telemetry_pid" 2>/dev/null || true
    echo "RUN_END label=$case_name exit=$app_exit" | tee -a "$raw"
    return "$app_exit"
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
elif [[ "$phase" == "3" ]]; then
    run_case W1 rga latest zero-copy 1
    run_case W2 rga latest zero-copy 2
    run_case W3 rga latest zero-copy 3
    python3 tools/summarize_phase3.py \
        --raw "$raw" --telemetry "$telemetry" --csv "$metrics" --summary "$summary"
elif [[ "$phase" == "4" ]]; then
    # profile 单独运行，避免 RKNN_FLAG_COLLECT_PERF_MASK 污染 latency A/B。
    mkdir -p "$profile_dir/baseline" "$profile_dir/relu" || exit 1
    run_phase4_case SILU "$model" || true
    run_phase4_case RELU "$relu_model" || true
    run_phase4_profile SILU "$model" "$profile_dir/baseline/operator_profile.txt" || true
    run_phase4_profile RELU "$relu_model" "$profile_dir/relu/operator_profile.txt" || true
    python3 tools/summarize_phase4.py \
        --raw "$raw" --telemetry "$telemetry" --csv "$metrics" --summary "$summary" \
        --baseline-profile "$profile_dir/baseline/operator_profile.txt" \
        --relu-profile "$profile_dir/relu/operator_profile.txt"
else
    if ((EUID != 0)); then
        echo "[ERROR] Phase5 修改 sysfs，必须以 root 运行整个 benchmark" >&2
        exit 1
    fi
    IFS=',' read -r -a phase5_case_array <<<"$phase5_cases"
    if ((${#phase5_case_array[@]} == 0)); then
        echo "[ERROR] --phase5-cases 不得为空" >&2
        exit 2
    fi
    for case_name in "${phase5_case_array[@]}"; do
        case "$case_name" in
            stock|a76-performance|npu-performance|cpu-npu-performance|all-cpu-npu-performance|affinity-a76|affinity-a76-cpuidle|ddr-performance|cpuidle-latency|iowait-boost|balanced|benchmark) ;;
            *) echo "[ERROR] 非法 Phase5 case: $case_name" >&2; exit 2 ;;
        esac
    done
    run_seconds=$((duration / ${#phase5_case_array[@]}))
    ((run_seconds >= 5)) || { echo "[ERROR] 每个 Phase5 case 至少需要 5 秒" >&2; exit 2; }
    phase5_state="${RK3588_PROFILE_STATE-/run/rk3588_blind/perf_profile.state}"
    cleanup_phase5() {
        if [[ -s "$phase5_state" ]]; then
            scripts/perf_profile.sh stock >>"$raw" 2>&1
            local restore_exit=$?
            echo "PROFILE_RESTORE exit=$restore_exit" | tee -a "$raw"
            return "$restore_exit"
        fi
        echo "PROFILE_RESTORE exit=0" | tee -a "$raw"
    }
    handle_phase5_signal() {
        cleanup_phase5 || true
        trap - EXIT INT TERM
        exit 130
    }
    trap cleanup_phase5 EXIT
    trap handle_phase5_signal INT TERM
    if [[ -s "$phase5_state" ]]; then
        cleanup_phase5 || exit 1
    fi
    for case_name in "${phase5_case_array[@]}"; do
        run_phase5_case "$case_name" || true
    done
    if ! cleanup_phase5; then
        trap - EXIT INT TERM
        exit 1
    fi
    trap - EXIT INT TERM
    python3 tools/summarize_phase5.py \
        --raw "$raw" --telemetry "$telemetry" --csv "$metrics" --summary "$summary" \
        --cases "$phase5_cases"
fi
