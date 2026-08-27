#!/usr/bin/env bash
set -u
set -o pipefail

# Phase1/2 自动 A/B；Phase3 worker；Phase4 模型；Phase5 系统实验；Phase6/7 多模态；Phase8 媒体；Phase9 最终集成。
phase=""
duration=15
binary=""
binary_explicit=0
model="/home/elf/threadcamera_end/weight/rk3588/yolov5s.rknn"
relu_model="/home/elf/threadcamera_end/weight/rk3588/yolov5s_relu.rknn"
camera="/dev/video11"
near_camera="/dev/v4l/by-id/usb-DL-210722_Integrated_Camera-video-index0"
input_video="/home/elf/threadcamera_end/build/output.avi"
profile_dir="models/build_logs"
telemetry_sudo=0
phase5_cases="stock,balanced,benchmark"
phase6_deps="/home/elf/rk3588_blind_deps/phase6"
vad_model=""
asr_model=""
asr_tokens=""
audio_input="plughw:CARD=rockchipnau8822,DEV=0"
audio_output="pulse"
phase8_stream="192.168.137.100:5004"

while (($# > 0)); do
    case "$1" in
        --phase) phase="${2-}"; shift 2 ;;
        --duration) duration="${2-}"; shift 2 ;;
        --binary) binary="${2-}"; binary_explicit=1; shift 2 ;;
        --model) model="${2-}"; shift 2 ;;
        --relu-model) relu_model="${2-}"; shift 2 ;;
        --camera) camera="${2-}"; shift 2 ;;
        --near-camera) near_camera="${2-}"; shift 2 ;;
        --input-video) input_video="${2-}"; shift 2 ;;
        --profile-dir) profile_dir="${2-}"; shift 2 ;;
        --telemetry-sudo) telemetry_sudo=1; shift ;;
        --phase5-cases) phase5_cases="${2-}"; shift 2 ;;
        --phase6-deps) phase6_deps="${2-}"; shift 2 ;;
        --vad-model) vad_model="${2-}"; shift 2 ;;
        --asr-model) asr_model="${2-}"; shift 2 ;;
        --asr-tokens) asr_tokens="${2-}"; shift 2 ;;
        --audio-input) audio_input="${2-}"; shift 2 ;;
        --audio-output) audio_output="${2-}"; shift 2 ;;
        --stream-target) phase8_stream="${2-}"; shift 2 ;;
        *) echo "[ERROR] 未知参数: $1" >&2; exit 2 ;;
    esac
done

if [[ "$phase" == "9" ]]; then phase="final"; fi
if [[ "$phase" != "1" && "$phase" != "2" && "$phase" != "3" && "$phase" != "4" && "$phase" != "5" && "$phase" != "6" && "$phase" != "7" && "$phase" != "8" && "$phase" != "11" && "$phase" != "final" ]]; then
    echo "[ERROR] --phase 仅支持 1..9、11 或 final" >&2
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
    elif [[ "$phase" == "5" ]]; then
        binary="./build-phase5/yolov5_phase5"
        [[ -x "$binary" ]] || binary="./build/yolov5_phase5"
    elif [[ "$phase" == "6" ]]; then
        binary="./build-phase6/yolov5_phase6"
        [[ -x "$binary" ]] || binary="./build/yolov5_phase6"
    elif [[ "$phase" == "7" ]]; then
        binary="./build-phase7/yolov5_phase7"
        [[ -x "$binary" ]] || binary="./build/yolov5_phase7"
    elif [[ "$phase" == "8" ]]; then
        binary="./build-phase8/yolov5_phase8"
        [[ -x "$binary" ]] || binary="./build/yolov5_phase8"
    elif [[ "$phase" == "11" ]]; then
        binary="./build-phase11/yolov5_phase11"
        [[ -x "$binary" ]] || binary="./build/yolov5_phase11"
    else
        binary="./build-phase9/yolov5_phase9"
        [[ -x "$binary" ]] || binary="./build/yolov5_phase9"
    fi
fi
minimum_duration=6
if [[ "$phase" == "3" ]]; then minimum_duration=9; fi
if [[ "$phase" == "5" ]]; then minimum_duration=15; fi
if [[ "$phase" == "6" ]]; then minimum_duration=15; fi
if [[ "$phase" == "7" ]]; then minimum_duration=15; fi
if [[ "$phase" == "8" ]]; then minimum_duration=15; fi
if [[ "$phase" == "final" ]]; then minimum_duration=15; fi
if [[ "$phase" == "11" ]]; then minimum_duration=15; fi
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
if [[ "$phase" == "11" && ! -e "$near_camera" ]]; then
    echo "[ERROR] Phase11 NEAR camera 不可用: $near_camera" >&2
    exit 2
fi

if [[ "$phase" == "6" || "$phase" == "7" || "$phase" == "final" ]]; then
    [[ -n "$vad_model" ]] || vad_model="$phase6_deps/silero_vad.onnx"
    [[ -n "$asr_model" ]] || asr_model="$phase6_deps/sherpa-onnx-sense-voice-zh-en-ja-ko-yue-int8-2024-07-17/model.int8.onnx"
    [[ -n "$asr_tokens" ]] || asr_tokens="$phase6_deps/sherpa-onnx-sense-voice-zh-en-ja-ko-yue-int8-2024-07-17/tokens.txt"
    phase6_file_smoke="$(dirname "$binary")/phase6_audio_file_smoke"
    if [[ ! -x "$phase6_file_smoke" || ! -r "$vad_model" || ! -r "$asr_model" || ! -r "$asr_tokens" ]]; then
        echo "[ERROR] Phase6 工具/模型不可用: $phase6_file_smoke $vad_model $asr_model $asr_tokens" >&2
        exit 1
    fi
    command -v espeak-ng >/dev/null 2>&1 || { echo "[ERROR] Phase6 缺少 espeak-ng" >&2; exit 1; }
    command -v ffmpeg >/dev/null 2>&1 || { echo "[ERROR] Phase6 缺少 ffmpeg" >&2; exit 1; }
    if [[ "$phase" == "7" || "$phase" == "final" ]]; then
        phase7_scenario_smoke="$(dirname "$binary")/phase7_scenario_smoke"
        [[ -x "$phase7_scenario_smoke" ]] || {
            echo "[ERROR] Phase7 场景烟测程序不可用: $phase7_scenario_smoke" >&2
            exit 1
        }
    fi
fi

mkdir -p reports || exit 1
report_phase="$phase"
[[ "$phase" == "final" ]] && report_phase="9"
raw="reports/phase${report_phase}_raw.log"
telemetry="reports/phase${report_phase}_telemetry.csv"
metrics="reports/phase${report_phase}_metrics.csv"
summary="reports/phase${report_phase}_summary.txt"
sync_csv="reports/phase${report_phase}_sync.csv"
events_log="reports/phase${report_phase}_events.log"
: >"$raw" || exit 1
: >"$telemetry" || exit 1

run_seconds=$((duration / 2))
if [[ "$phase" == "3" ]]; then run_seconds=$((duration / 3)); fi
if [[ "$phase" == "6" ]]; then run_seconds=$duration; fi
if [[ "$phase" == "7" ]]; then run_seconds=$duration; fi
if [[ "$phase" == "8" ]]; then run_seconds=$duration; fi
if [[ "$phase" == "final" ]]; then run_seconds=$duration; fi
if [[ "$phase" == "11" ]]; then
    run_seconds=$((duration / 3))
    ((run_seconds >= 5)) || { echo "[ERROR] Phase11 每个性能 case 至少需要 5 秒" >&2; exit 2; }
fi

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

run_phase11_case() {
    local label="$1"
    local workers="$2"
    shift 2
    echo "RUN_BEGIN label=$label workers=$workers" | tee -a "$raw"
    "$binary" "$model" "$workers" --preprocess rga --queue latest --io zero-copy \
        --headless --no-video-output --no-audio --no-audio-capture \
        --camera "$camera" --duration "$run_seconds" "$@" >>"$raw" 2>&1 &
    local app_pid=$!
    if ((telemetry_sudo != 0)); then
        sudo -n python3 tools/telemetry.py \
            --pid "$app_pid" --output "$telemetry" --label "$label" &
    else
        python3 tools/telemetry.py \
            --pid "$app_pid" --output "$telemetry" --label "$label" &
    fi
    local telemetry_pid=$!
    wait "$app_pid"
    local app_exit=$?
    wait "$telemetry_pid" 2>/dev/null || true
    echo "RUN_END label=$label exit=$app_exit" | tee -a "$raw"
    return "$app_exit"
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

run_phase6_file_cases() {
    local command_dir="reports/phase${report_phase}_commands"
    local cases=(
        "ahead|前面有什么|describe_ahead"
        "vehicle|有没有车|check_vehicle"
        "light|红绿灯是什么|traffic_light"
        "repeat|重复一下|repeat"
        "stop|停止播报|stop_playback"
    )
    mkdir -p "$command_dir" || return 1
    local espeak_amplitude_args=()
    if [[ "$phase" == "7" || "$phase" == "final" ]]; then
        # 中文说明：与 AudioService volume=150 对齐，保证板载扬声器→MIC 回采可稳定越过 VAD 门限。
        espeak_amplitude_args=(-a 150)
    fi
    for spec in "${cases[@]}"; do
        local name text expected case_exit
        IFS='|' read -r name text expected <<<"$spec"
        echo "FILE_CASE_BEGIN name=$name expected=$expected" | tee -a "$raw"
        if ! espeak-ng -v cmn -s 140 "${espeak_amplitude_args[@]}" \
                -w "$command_dir/${name}_22k.wav" "$text" >>"$raw" 2>&1 ||
           ! ffmpeg -y -loglevel error -i "$command_dir/${name}_22k.wav" \
                -ar 16000 -ac 1 -c:a pcm_s16le "$command_dir/${name}.wav" >>"$raw" 2>&1; then
            echo "FILE_CASE_END name=$name exit=1 generation_failed=1" | tee -a "$raw"
            continue
        fi
        "$phase6_file_smoke" "$vad_model" "$asr_model" "$asr_tokens" \
            "$command_dir/${name}.wav" "$expected" >>"$raw" 2>&1
        case_exit=$?
        echo "FILE_CASE_END name=$name exit=$case_exit generation_failed=0" | tee -a "$raw"
    done
}

run_phase7_scenario() {
    echo "SCENARIO_BEGIN label=PHASE7_SYNTHETIC audio_output=$audio_output" | tee -a "$raw"
    "$phase7_scenario_smoke" "$audio_output" >>"$raw" 2>&1
    local scenario_exit=$?
    echo "SCENARIO_END exit=$scenario_exit" | tee -a "$raw"
    return "$scenario_exit"
}

run_phase7_command_file() {
    echo "COMMAND_FILE_BEGIN command=describe_ahead" | tee -a "$raw"
    "$phase6_file_smoke" "$vad_model" "$asr_model" "$asr_tokens" \
        "reports/phase${report_phase}_commands/ahead.wav" describe_ahead \
        --phase7-route "$audio_output" >>"$raw" 2>&1
    local command_file_exit=$?
    echo "COMMAND_FILE_END command=describe_ahead exit=$command_file_exit" | tee -a "$raw"
    return "$command_file_exit"
}

run_phase7_integration() {
    echo "RUN_BEGIN label=PHASE7 audio_input=$audio_input audio_output=$audio_output" | tee -a "$raw"
    "$binary" "$model" 1 --preprocess rga --queue latest --io zero-copy \
        --worker-cpus none --headless --no-video-output --duration "$run_seconds" \
        --audio-capture --no-detection-audio \
        --audio-input "$audio_input" --audio-output "$audio_output" \
        --vad-model "$vad_model" --asr-model "$asr_model" --asr-tokens "$asr_tokens" \
        --asr-threads 2 --mic-gain max --tts-volume 150 \
        --tts-test "正在验证半双工语音回采抑制" >>"$raw" 2>&1 &
    local app_pid=$!
    python3 tools/telemetry.py --pid "$app_pid" --output "$telemetry" --label PHASE7 &
    local telemetry_pid=$!
    wait "$app_pid"
    local app_exit=$?
    wait "$telemetry_pid" 2>/dev/null || true
    echo "RUN_END label=PHASE7 exit=$app_exit" | tee -a "$raw"
    return "$app_exit"
}

run_phase6_integration() {
    echo "RUN_BEGIN label=PHASE6 audio_input=$audio_input audio_output=$audio_output" | tee -a "$raw"
    "$binary" "$model" 1 --preprocess rga --queue latest --io zero-copy \
        --worker-cpus none --headless --no-video-output --duration "$run_seconds" \
        --audio-capture --no-detection-audio \
        --audio-input "$audio_input" --audio-output "$audio_output" \
        --vad-model "$vad_model" --asr-model "$asr_model" --asr-tokens "$asr_tokens" \
        --asr-threads 2 --mic-gain max --tts-volume 150 \
        --tts-test 前面有什么 >>"$raw" 2>&1 &
    local app_pid=$!
    python3 tools/telemetry.py --pid "$app_pid" --output "$telemetry" --label PHASE6 &
    local telemetry_pid=$!
    wait "$app_pid"
    local app_exit=$?
    wait "$telemetry_pid" 2>/dev/null || true
    echo "RUN_END label=PHASE6 exit=$app_exit" | tee -a "$raw"
    return "$app_exit"
}

run_phase8_case() {
    local label="$1"
    shift
    echo "RUN_BEGIN label=$label media_args=$*" | tee -a "$raw"
    "$binary" "$model" 1 --preprocess rga --queue latest --io zero-copy \
        --worker-cpus none --headless --no-audio --no-video-output \
        --duration "$run_seconds" "$@" >>"$raw" 2>&1 &
    local app_pid=$!
    python3 tools/telemetry.py --pid "$app_pid" --output "$telemetry" --label "$label" &
    local telemetry_pid=$!
    wait "$app_pid"
    local app_exit=$?
    wait "$telemetry_pid" 2>/dev/null || true
    echo "RUN_END label=$label exit=$app_exit" | tee -a "$raw"
    return "$app_exit"
}

probe_phase8_file() {
    local label="$1"
    local path="$2"
    local probe_output probe_exit file_bytes
    probe_output="$(ffprobe -v error -select_streams v:0 \
        -show_entries stream=codec_name,width,height,avg_frame_rate \
        -of csv=p=0 "$path" 2>>"$raw")"
    probe_exit=$?
    file_bytes="$(stat -c %s "$path" 2>/dev/null || echo 0)"
    echo "FILE_PROBE label=$label exit=$probe_exit bytes=$file_bytes stream=$probe_output" | tee -a "$raw"
    return "$probe_exit"
}

run_final_case() {
    local label="$1"
    local preprocess="$2"
    local queue="$3"
    local io_mode="$4"
    local workers="$5"
    local worker_cpus="$6"
    shift 6
    echo "RUN_BEGIN label=$label preprocess=$preprocess queue=$queue io=$io_mode workers=$workers worker_cpus=$worker_cpus" | tee -a "$raw"
    "$binary" "$model" "$workers" --preprocess "$preprocess" --queue "$queue" \
        --io "$io_mode" --worker-cpus "$worker_cpus" --headless --no-video-output \
        --camera "$camera" --duration "$run_seconds" "$@" >>"$raw" 2>&1 &
    local app_pid=$!
    # 中文说明：应用保持桌面用户权限，仅只读遥测通过 sudo 访问 debugfs NPU load。
    sudo -n python3 tools/telemetry.py \
        --pid "$app_pid" --output "$telemetry" --label "$label" &
    local telemetry_pid=$!
    wait "$app_pid"
    local app_exit=$?
    wait "$telemetry_pid" 2>/dev/null || true
    echo "RUN_END label=$label exit=$app_exit" | tee -a "$raw"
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
elif [[ "$phase" == "5" ]]; then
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
elif [[ "$phase" == "11" ]]; then
    phase11_scenario="$(dirname "$binary")/phase11_unit_tests"
    if [[ ! -x "$phase11_scenario" ]]; then
        echo "[ERROR] 缺少 Phase11 场景验证程序: $phase11_scenario" >&2
        exit 1
    fi
    "$phase11_scenario" >>"$raw" 2>&1
    scenario_exit=$?
    echo "SCENARIO_END exit=$scenario_exit" | tee -a "$raw"
    run_phase11_case SINGLE_FINAL 1 --no-near-camera || true
    run_phase11_case DUAL_CAPTURE 1 --near-camera "$near_camera" \
        --near-capture-only || true
    run_phase11_case DUAL_AI_FUSION 3 --near-camera "$near_camera" \
        --infer-fps-front 30 --infer-fps-near 30 || true
    # 中文说明：不存在但语法安全的 by-id 路径验证 USB 缺失不会阻塞 FRONT。
    run_phase11_case FALLBACK 1 \
        --near-camera /dev/v4l/by-id/usb-phase11-missing-camera-video-index0 || true
    python3 tools/summarize_phase11.py \
        --raw "$raw" --telemetry "$telemetry" --csv "$metrics" \
        --sync-csv "$sync_csv" --events "$events_log" --summary "$summary"
elif [[ "$phase" == "6" ]]; then
    run_phase6_file_cases
    run_phase6_integration || true
    python3 tools/summarize_phase6.py \
        --raw "$raw" --telemetry "$telemetry" --csv "$metrics" --summary "$summary"
elif [[ "$phase" == "7" ]]; then
    run_phase6_file_cases
    run_phase7_command_file || true
    run_phase7_scenario || true
    run_phase7_integration || true
    python3 tools/summarize_phase7.py \
        --raw "$raw" --telemetry "$telemetry" --csv "$metrics" --summary "$summary"
elif [[ "$phase" == "8" ]]; then
    command -v ffprobe >/dev/null 2>&1 || { echo "[ERROR] Phase8 缺少 ffprobe" >&2; exit 1; }
    record_path="reports/phase8_record.h264"
    combined_path="reports/phase8_record_stream.h264"
    run_phase8_case VISION --no-record --no-stream || true
    run_phase8_case RECORD --record "$record_path" --no-stream || true
    probe_phase8_file RECORD "$record_path" || true
    run_phase8_case RECORD_STREAM --record "$combined_path" --stream "$phase8_stream" || true
    probe_phase8_file RECORD_STREAM "$combined_path" || true
    python3 tools/summarize_phase8.py \
        --raw "$raw" --telemetry "$telemetry" --csv "$metrics" --summary "$summary"
else
    if ((EUID == 0)); then
        echo "[ERROR] Phase9 应以桌面用户运行；仅 sysfs/遥测使用 sudo，避免 root 失去 PulseAudio 会话" >&2
        exit 1
    fi
    if ! sudo -n true 2>/dev/null; then
        echo "[ERROR] Phase9 需要先执行 sudo -v 缓存凭据，以最小权限修改并恢复 sysfs" >&2
        exit 1
    fi
    command -v ffprobe >/dev/null 2>&1 || { echo "[ERROR] Phase9 缺少 ffprobe" >&2; exit 1; }
    phase9_profile_active=0
    cleanup_phase9() {
        if ((phase9_profile_active != 0)); then
            sudo -n scripts/perf_profile.sh stock >>"$raw" 2>&1
            local restore_exit=$?
            echo "PROFILE_RESTORE exit=$restore_exit" | tee -a "$raw"
            phase9_profile_active=0
            return "$restore_exit"
        fi
        echo "PROFILE_RESTORE exit=0" | tee -a "$raw"
    }
    handle_phase9_signal() {
        cleanup_phase9 || true
        trap - EXIT INT TERM
        exit 130
    }
    trap cleanup_phase9 EXIT
    trap handle_phase9_signal INT TERM
    # 中文说明：先回收任何上次异常留下的快照，再以当前实际状态建立本轮基线。
    if sudo -n scripts/perf_profile.sh stock >>"$raw" 2>&1; then
        echo "PROFILE_PREPARE exit=0" | tee -a "$raw"
    else
        echo "PROFILE_PREPARE exit=1" | tee -a "$raw"
        exit 1
    fi

    # 中文说明：确定性短场景覆盖真实道路中难以稳定复现的问询、去重和危险抢占。
    run_phase6_file_cases
    run_phase7_command_file || true
    run_phase7_scenario || true

    # 中文说明：BASELINE 隔离 Phase1~5 收益；CURRENT 与 FINAL 只改变音频/媒体负载。
    run_final_case BASELINE opencv fifo copy 3 none \
        --no-audio --no-audio-capture --no-record --no-stream || true
    echo "PROFILE_BEGIN label=balanced profile=balanced" | tee -a "$raw"
    phase9_profile_active=1
    if sudo -n scripts/perf_profile.sh balanced >>"$raw" 2>&1; then
        echo "PROFILE_END label=balanced exit=0" | tee -a "$raw"
    else
        echo "PROFILE_END label=balanced exit=1" | tee -a "$raw"
    fi
    performance_cpus="$(scripts/perf_profile.sh print-performance-cpus)" || performance_cpus=""
    if [[ -z "$performance_cpus" ]]; then
        echo "[ERROR] Phase9 无法取得 A76 CPU 列表" | tee -a "$raw"
    else
        run_final_case CURRENT rga latest zero-copy 1 "$performance_cpus" \
            --no-audio --no-audio-capture --no-record --no-stream || true
        final_record="reports/phase9_final.h264"
        run_final_case FINAL rga latest zero-copy 1 "$performance_cpus" \
            --audio --audio-capture --detection-audio \
            --audio-input "$audio_input" --audio-output "$audio_output" \
            --vad-model "$vad_model" --asr-model "$asr_model" --asr-tokens "$asr_tokens" \
            --asr-threads 2 --mic-gain max \
            --tts-backend espeak --tts-voice cmn --tts-volume 150 \
            --tts-test "正在验证最终多模态和媒体并发" \
            --record "$final_record" --stream "$phase8_stream" || true
        probe_phase8_file FINAL "$final_record" || true
    fi
    cleanup_phase9 || true
    trap - EXIT INT TERM
    python3 tools/summarize_phase9.py \
        --raw "$raw" --telemetry "$telemetry" --csv "$metrics" --summary "$summary"
fi
