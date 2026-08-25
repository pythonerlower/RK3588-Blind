#!/usr/bin/env bash
set -u
set -o pipefail

# 中文说明：所有可写节点均由当前 BSP 动态发现；首次修改前保存原值，stock 精确回滚。
profile="${1-inspect}"
sysfs_root="${RK3588_SYSFS_ROOT-/}"
state_file="${RK3588_PROFILE_STATE-/run/rk3588_blind/perf_profile.state}"
cpu_base="${sysfs_root%/}/sys/devices/system/cpu"
devfreq_base="${sysfs_root%/}/sys/class/devfreq"

log_info() { echo "[INFO] $*"; }
log_warn() { echo "[WARN] $*" >&2; }
log_error() { echo "[ERROR] $*" >&2; }

read_node() {
    local path="$1"
    [[ -r "$path" ]] || return 1
    tr -d '\n' <"$path"
}

write_node() {
    local path="$1"
    local value="$2"
    local before
    before="$(read_node "$path")" || { log_warn "节点不可读，跳过: $path"; return 1; }
    if [[ ! -w "$path" ]]; then
        log_warn "节点不可写，跳过: $path before=$before requested=$value"
        return 1
    fi
    if ! printf '%s' "$value" >"$path"; then
        log_warn "写入失败: $path before=$before requested=$value"
        return 1
    fi
    local after
    after="$(read_node "$path")" || after="UNREADABLE"
    if [[ "$after" != "$value" ]]; then
        log_warn "回读不一致: $path before=$before requested=$value after=$after"
        return 1
    fi
    log_info "APPLY path=$path before=$before after=$after"
    return 0
}

devfreq_nodes() {
    local path name
    for path in "$devfreq_base"/*; do
        [[ -d "$path" ]] || continue
        name="$(read_node "$path/name" 2>/dev/null || basename "$path")"
        case "$name" in
            *npu*|*NPU*|dmc|*dmc*) printf '%s\n' "$path" ;;
        esac
    done
}

performance_cpus() {
    local cpu capacity max_capacity=-1
    for cpu in "$cpu_base"/cpu[0-9]*; do
        [[ -r "$cpu/cpu_capacity" ]] || continue
        capacity="$(read_node "$cpu/cpu_capacity")" || continue
        [[ "$capacity" =~ ^[0-9]+$ ]] || continue
        ((capacity > max_capacity)) && max_capacity="$capacity"
    done
    if ((max_capacity < 0)); then
        log_error "当前 BSP 缺少 cpu_capacity，无法可靠识别性能核"
        return 1
    fi
    local result=()
    for cpu in "$cpu_base"/cpu[0-9]*; do
        [[ -r "$cpu/cpu_capacity" ]] || continue
        capacity="$(read_node "$cpu/cpu_capacity")" || continue
        if [[ "$capacity" == "$max_capacity" ]]; then
            result+=("${cpu##*cpu}")
        fi
    done
    local joined
    joined="$(IFS=,; echo "${result[*]}")"
    [[ -n "$joined" ]] || return 1
    echo "$joined"
}

performance_policies() {
    local fast_cpus policy affected cpu
    fast_cpus=",$(performance_cpus)," || return 1
    for policy in "$cpu_base"/cpufreq/policy*; do
        [[ -d "$policy" ]] || continue
        affected="$(read_node "$policy/affected_cpus" 2>/dev/null || true)"
        for cpu in $affected; do
            if [[ "$fast_cpus" == *",$cpu,"* ]]; then
                printf '%s\n' "$policy"
                break
            fi
        done
    done
}

snapshot_nodes() {
    local output_tmp policy node device state
    mkdir -p "$(dirname "$state_file")" || return 1
    output_tmp="$(mktemp "${state_file}.tmp.XXXXXX")" || return 1
    chmod 600 "$output_tmp" || { rm -f "$output_tmp"; return 1; }
    {
        for policy in "$cpu_base"/cpufreq/policy*; do
            [[ -d "$policy" ]] || continue
            for node in scaling_governor scaling_min_freq scaling_max_freq; do
                [[ -r "$policy/$node" ]] && printf '%s\t%s\n' "$policy/$node" "$(read_node "$policy/$node")"
            done
        done
        while IFS= read -r device; do
            [[ -n "$device" ]] || continue
            for node in governor min_freq max_freq; do
                [[ -r "$device/$node" ]] && printf '%s\t%s\n' "$device/$node" "$(read_node "$device/$node")"
            done
        done < <(devfreq_nodes)
        for state in "$cpu_base"/cpu[0-9]*/cpuidle/state*/disable; do
            [[ -r "$state" ]] && printf '%s\t%s\n' "$state" "$(read_node "$state")"
        done
        # 可选节点全部缺失不应让快照写入块继承最后一个 [[ ]] 的失败状态。
        true
    } >"$output_tmp" || { rm -f "$output_tmp"; return 1; }
    mv "$output_tmp" "$state_file" || return 1
    log_info "已原子保存 stock 快照: $state_file"
}

ensure_snapshot() {
    [[ -s "$state_file" ]] || snapshot_nodes
}

restore_snapshot() {
    [[ -s "$state_file" ]] || { log_error "缺少可恢复快照: $state_file"; return 1; }
    local path value failures=0 low current_min desired_max
    declare -A saved_values=()
    while IFS=$'\t' read -r path value; do
        saved_values["$path"]="$value"
    done <"$state_file"
    # 仅当当前 min 确实高于目标 max 时预降频；performance governor 可能拒绝无意义降 min。
    while IFS=$'\t' read -r path value; do
        case "$path" in
            */scaling_min_freq)
                current_min="$(read_node "$path" 2>/dev/null || echo 0)"
                desired_max="${saved_values[${path%/*}/scaling_max_freq]-$value}"
                if [[ "$current_min" =~ ^[0-9]+$ && "$desired_max" =~ ^[0-9]+$ ]] &&
                   ((current_min > desired_max)); then
                    low="$(read_node "${path%/*}/cpuinfo_min_freq" 2>/dev/null || echo "$value")"
                    write_node "$path" "$low" || failures=$((failures + 1))
                fi
                ;;
            */min_freq)
                current_min="$(read_node "$path" 2>/dev/null || echo 0)"
                desired_max="${saved_values[${path%/*}/max_freq]-$value}"
                if [[ "$current_min" =~ ^[0-9]+$ && "$desired_max" =~ ^[0-9]+$ ]] &&
                   ((current_min > desired_max)); then
                    low="$(read_node "${path%/*}/available_frequencies" 2>/dev/null | awk '{print $1}')"
                    [[ -n "$low" ]] || low="$value"
                    write_node "$path" "$low" || failures=$((failures + 1))
                fi
                ;;
        esac
    done <"$state_file"
    for suffix in scaling_max_freq max_freq scaling_min_freq min_freq scaling_governor governor disable; do
        while IFS=$'\t' read -r path value; do
            [[ "$path" == */"$suffix" ]] || continue
            write_node "$path" "$value" || failures=$((failures + 1))
        done <"$state_file"
    done
    ((failures == 0)) || { log_error "stock 恢复存在失败节点: count=$failures"; return 1; }
    log_info "stock 快照已完整恢复并回读确认"
}

set_cpu_policy_performance() {
    local policy="$1" maximum
    maximum="$(read_node "$policy/cpuinfo_max_freq")" || return 1
    write_node "$policy/scaling_max_freq" "$maximum" || return 1
    write_node "$policy/scaling_min_freq" "$maximum" || return 1
    write_node "$policy/scaling_governor" performance || return 1
}

set_devfreq_performance() {
    local device="$1" frequencies maximum
    frequencies="$(read_node "$device/available_frequencies")" || return 1
    maximum="$(tr ' ' '\n' <<<"$frequencies" | awk 'NF {value=$1} END {print value}')"
    [[ "$maximum" =~ ^[0-9]+$ ]] || return 1
    write_node "$device/max_freq" "$maximum" || return 1
    write_node "$device/min_freq" "$maximum" || return 1
    write_node "$device/governor" performance || return 1
}

apply_a76() {
    local policy found=0 failures=0
    while IFS= read -r policy; do
        [[ -n "$policy" ]] || continue
        found=1
        set_cpu_policy_performance "$policy" || failures=$((failures + 1))
    done < <(performance_policies)
    ((found != 0)) || { log_error "未识别到性能核 cpufreq policy"; return 1; }
    ((failures == 0))
}

apply_all_cpu() {
    local policy found=0 failures=0
    for policy in "$cpu_base"/cpufreq/policy*; do
        [[ -d "$policy" ]] || continue
        found=1
        set_cpu_policy_performance "$policy" || failures=$((failures + 1))
    done
    ((found != 0 && failures == 0))
}

apply_named_devfreq() {
    local wanted="$1" device name found=0 failures=0
    while IFS= read -r device; do
        name="$(read_node "$device/name" 2>/dev/null || basename "$device")"
        case "$wanted:$name" in
            npu:*npu*|npu:*NPU*|dmc:dmc|dmc:*dmc*)
                found=1
                set_devfreq_performance "$device" || failures=$((failures + 1))
                ;;
        esac
    done < <(devfreq_nodes)
    ((found != 0)) || { log_warn "unsupported_by_current_BSP: $wanted devfreq"; return 0; }
    ((failures == 0))
}

apply_cpuidle_latency() {
    local state latency found=0 failures=0
    for state in "$cpu_base"/cpu[0-9]*/cpuidle/state*/disable; do
        [[ -r "$state" ]] || continue
        latency="$(read_node "${state%/*}/latency" 2>/dev/null || echo 0)"
        [[ "$latency" =~ ^[0-9]+$ ]] || latency=0
        if ((latency >= 100)); then
            found=1
            write_node "$state" 1 || failures=$((failures + 1))
        fi
    done
    ((found != 0)) || log_warn "unsupported_by_current_BSP: high-latency CPUIdle state"
    ((failures == 0))
}

apply_iowait_boost() {
    local node found=0 failures=0
    while IFS= read -r node; do
        [[ -n "$node" ]] || continue
        found=1
        write_node "$node" 1 || failures=$((failures + 1))
    done < <(find "$cpu_base/cpufreq" -maxdepth 6 -type f -name '*iowait*boost*' 2>/dev/null)
    if ((found == 0)); then
        log_warn "unsupported_by_current_BSP: iowait boost"
        return 0
    fi
    ((failures == 0))
}

inspect() {
    local policy device state name
    echo "TOPOLOGY performance_cpus=$(performance_cpus 2>/dev/null || echo UNAVAILABLE)"
    for policy in "$cpu_base"/cpufreq/policy*; do
        [[ -d "$policy" ]] || continue
        echo "CPU_POLICY path=$policy affected=$(read_node "$policy/affected_cpus" 2>/dev/null || echo UNAVAILABLE) governor=$(read_node "$policy/scaling_governor" 2>/dev/null || echo UNAVAILABLE) min=$(read_node "$policy/scaling_min_freq" 2>/dev/null || echo UNAVAILABLE) max=$(read_node "$policy/scaling_max_freq" 2>/dev/null || echo UNAVAILABLE) cur=$(read_node "$policy/scaling_cur_freq" 2>/dev/null || echo UNAVAILABLE)"
    done
    while IFS= read -r device; do
        name="$(read_node "$device/name" 2>/dev/null || basename "$device")"
        echo "DEVFREQ name=$name path=$device governor=$(read_node "$device/governor" 2>/dev/null || echo UNAVAILABLE) min=$(read_node "$device/min_freq" 2>/dev/null || echo UNAVAILABLE) max=$(read_node "$device/max_freq" 2>/dev/null || echo UNAVAILABLE) cur=$(read_node "$device/cur_freq" 2>/dev/null || echo UNAVAILABLE)"
    done < <(devfreq_nodes)
    for state in "$cpu_base"/cpu0/cpuidle/state*; do
        [[ -d "$state" ]] || continue
        echo "CPUIDLE state=$(basename "$state") name=$(read_node "$state/name" 2>/dev/null || echo UNAVAILABLE) latency=$(read_node "$state/latency" 2>/dev/null || echo UNAVAILABLE) residency=$(read_node "$state/residency" 2>/dev/null || echo UNAVAILABLE) disable=$(read_node "$state/disable" 2>/dev/null || echo UNAVAILABLE)"
    done
}

case "$profile" in
    inspect) inspect ;;
    print-performance-cpus) performance_cpus ;;
    stock)
        if [[ -s "$state_file" ]]; then
            restore_snapshot || exit 1
            rm -f "$state_file" || { log_error "无法删除已恢复快照: $state_file"; exit 1; }
        else
            log_info "没有待恢复快照；保持当前系统状态作为 stock"
        fi
        ;;
    a76-performance|npu-performance|cpu-npu-performance|all-cpu-npu-performance|ddr-performance|cpuidle-latency|iowait-boost|affinity-a76|affinity-a76-cpuidle|balanced|benchmark)
        if ((EUID != 0)) && [[ "$sysfs_root" == "/" ]]; then
            log_error "修改真实 sysfs 必须以 root 运行"
            exit 1
        fi
        ensure_snapshot || exit 1
        restore_snapshot || exit 1
        case "$profile" in
            a76-performance) apply_a76 || exit 1 ;;
            npu-performance) apply_named_devfreq npu || exit 1 ;;
            cpu-npu-performance) apply_a76 && apply_named_devfreq npu || exit 1 ;;
            all-cpu-npu-performance) apply_all_cpu && apply_named_devfreq npu || exit 1 ;;
            ddr-performance) apply_named_devfreq dmc || exit 1 ;;
            cpuidle-latency) apply_cpuidle_latency || exit 1 ;;
            iowait-boost) apply_iowait_boost || exit 1 ;;
            affinity-a76) : ;;
            affinity-a76-cpuidle) apply_cpuidle_latency || exit 1 ;;
            # ELF2 三轮交错 A/B 均证明 220us 深睡影响尾延迟；绑核由应用 CLI 完成。
            balanced) apply_cpuidle_latency || exit 1 ;;
            benchmark)
                apply_all_cpu && apply_named_devfreq npu &&
                    apply_named_devfreq dmc && apply_cpuidle_latency || exit 1
                ;;
        esac
        inspect
        ;;
    *)
        log_error "未知 profile: $profile"
        exit 2
        ;;
esac
