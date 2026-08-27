#!/usr/bin/env bash
set -u
set -o pipefail

# 中文说明：本脚本只读 topology/sysfs，不需要 root，也不会改变频率或 idle 状态。
root="${RK3588_SYSFS_ROOT-/}"
profile_script="$(cd "$(dirname "$0")" && pwd)/perf_profile.sh"
RK3588_SYSFS_ROOT="$root" "$profile_script" inspect || exit 1

for cpu in "${root%/}"/sys/devices/system/cpu/cpu[0-9]*; do
    [[ -d "$cpu" ]] || continue
    cpu_id="${cpu##*cpu}"
    capacity="UNAVAILABLE"
    midr="UNAVAILABLE"
    [[ -r "$cpu/cpu_capacity" ]] && capacity="$(tr -d '\n' <"$cpu/cpu_capacity")"
    [[ -r "$cpu/regs/identification/midr_el1" ]] && midr="$(tr -d '\n' <"$cpu/regs/identification/midr_el1")"
    echo "CPU cpu_id=$cpu_id capacity=$capacity midr=$midr"
done

iowait_nodes="$(find "${root%/}"/sys/devices/system/cpu/cpufreq -maxdepth 6 -type f -name '*iowait*boost*' 2>/dev/null | paste -sd, -)"
echo "IOWAIT_BOOST nodes=${iowait_nodes:-unsupported_by_current_BSP}"
