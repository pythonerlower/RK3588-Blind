#!/usr/bin/env python3
"""板端 Phase benchmark 轻量遥测：只读取 proc/sysfs，不修改硬件状态。"""

import argparse
import csv
import glob
import os
import time
from typing import Dict, List, Optional, Tuple


def read_text(path: str) -> str:
    try:
        with open(path, "r", encoding="utf-8") as stream:
            return stream.read().strip()
    except (OSError, UnicodeError):
        return ""


def read_cpu_times() -> Dict[str, Tuple[int, int]]:
    result: Dict[str, Tuple[int, int]] = {}
    try:
        with open("/proc/stat", "r", encoding="utf-8") as stream:
            for line in stream:
                fields = line.split()
                if not fields or not fields[0].startswith("cpu"):
                    break
                values = [int(value) for value in fields[1:]]
                idle = sum(values[3:5]) if len(values) >= 5 else values[3]
                result[fields[0]] = (sum(values), idle)
    except (OSError, ValueError):
        return {}
    return result


def cpu_usage(previous: Dict[str, Tuple[int, int]],
              current: Dict[str, Tuple[int, int]]) -> Dict[str, float]:
    usage: Dict[str, float] = {}
    for name, (total, idle) in current.items():
        if name not in previous:
            continue
        total_delta = total - previous[name][0]
        idle_delta = idle - previous[name][1]
        if total_delta > 0:
            usage[name] = max(0.0, min(100.0, 100.0 * (total_delta - idle_delta) / total_delta))
    return usage


def first_existing(patterns: List[str]) -> Optional[str]:
    for pattern in patterns:
        matches = sorted(glob.glob(pattern))
        if matches:
            return matches[0]
    return None


def read_rss_kb(pid: int) -> int:
    status = read_text(f"/proc/{pid}/status")
    for line in status.splitlines():
        if line.startswith("VmRSS:"):
            fields = line.split()
            return int(fields[1]) if len(fields) >= 2 else -1
    return -1


def read_sched_counters(pid: int) -> Tuple[int, int]:
    switches = -1
    migrations = -1
    for line in read_text(f"/proc/{pid}/sched").splitlines():
        if ":" not in line:
            continue
        name, value = (field.strip() for field in line.split(":", 1))
        try:
            if name == "nr_switches":
                switches = int(value)
            elif name == "se.nr_migrations":
                migrations = int(value)
        except ValueError:
            continue
    return switches, migrations


def read_cpuidle() -> str:
    values: List[str] = []
    for path in sorted(glob.glob(
            "/sys/devices/system/cpu/cpu[0-9]*/cpuidle/state*")):
        cpu_name = path.split("/")[-3]
        state_name = path.split("/")[-1]
        values.append(
            f"{cpu_name}:{state_name}:{read_text(path + '/usage') or '-1'}:"
            f"{read_text(path + '/time') or '-1'}:{read_text(path + '/disable') or '-1'}")
    return ";".join(values)


def main() -> int:
    parser = argparse.ArgumentParser(description="采集 CPU/NPU/RSS/温度遥测")
    parser.add_argument("--pid", type=int, required=True)
    parser.add_argument("--output", required=True)
    parser.add_argument("--label", required=True)
    parser.add_argument("--interval", type=float, default=0.5)
    args = parser.parse_args()
    if args.pid <= 0 or args.interval < 0.1:
        parser.error("pid 必须为正数且 interval 不得小于 0.1 秒")

    npu_load_path = first_existing([
        "/sys/kernel/debug/rknpu/load",
        "/sys/class/devfreq/*rknpu*/load",
    ])
    npu_freq_path = first_existing([
        "/sys/class/devfreq/*rknpu*/cur_freq",
        "/sys/class/devfreq/fdab0000.npu/cur_freq",
    ])
    npu_governor_path = first_existing([
        "/sys/class/devfreq/*rknpu*/governor",
        "/sys/class/devfreq/fdab0000.npu/governor",
    ])
    ddr_freq_path = first_existing([
        "/sys/class/devfreq/dmc/cur_freq",
        "/sys/class/devfreq/*dmc*/cur_freq",
    ])
    ddr_governor_path = first_existing([
        "/sys/class/devfreq/dmc/governor",
        "/sys/class/devfreq/*dmc*/governor",
    ])
    temperature_path = first_existing([
        "/sys/class/thermal/thermal_zone*/temp",
    ])
    cpu_freq_paths = sorted(glob.glob(
        "/sys/devices/system/cpu/cpu[0-9]*/cpufreq/scaling_cur_freq"))
    cpu_governor_paths = sorted(glob.glob(
        "/sys/devices/system/cpu/cpufreq/policy*/scaling_governor"))

    previous = read_cpu_times()
    started = time.monotonic()
    with open(args.output, "a", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream)
        if stream.tell() == 0:
            writer.writerow([
                "label", "elapsed_s", "cpu_total_pct", "cpu_per_core_pct",
                "cpu_freq_khz", "npu_load", "npu_freq_hz", "rss_kb", "temperature_milli_c",
                "cpu_governors", "npu_governor", "ddr_freq_hz", "ddr_governor",
                "cpuidle", "context_switches", "cpu_migrations",
            ])
        while os.path.exists(f"/proc/{args.pid}"):
            time.sleep(args.interval)
            current = read_cpu_times()
            usage = cpu_usage(previous, current)
            previous = current
            per_core = ";".join(
                f"{name}:{usage[name]:.2f}" for name in sorted(usage) if name != "cpu")
            frequencies = ";".join(read_text(path) or "-1" for path in cpu_freq_paths)
            sched_switches, sched_migrations = read_sched_counters(args.pid)
            writer.writerow([
                args.label,
                f"{time.monotonic() - started:.3f}",
                f"{usage.get('cpu', -1.0):.3f}",
                per_core,
                frequencies,
                read_text(npu_load_path) if npu_load_path else "",
                read_text(npu_freq_path) if npu_freq_path else "",
                read_rss_kb(args.pid),
                read_text(temperature_path) if temperature_path else "",
                ";".join(read_text(path) or "UNAVAILABLE" for path in cpu_governor_paths),
                read_text(npu_governor_path) if npu_governor_path else "",
                read_text(ddr_freq_path) if ddr_freq_path else "",
                read_text(ddr_governor_path) if ddr_governor_path else "",
                read_cpuidle(),
                sched_switches,
                sched_migrations,
            ])
            stream.flush()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
