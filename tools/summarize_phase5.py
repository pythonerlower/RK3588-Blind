#!/usr/bin/env python3
"""汇总 Phase5 系统 profile A/B，并严格区分功能通过与性能收益。"""

import argparse
import csv
import math
import re
from collections import defaultdict
from typing import DefaultDict, Dict, List, Tuple


PAIR_RE = re.compile(r"([a-zA-Z0-9_]+)=([^\s]+)")
FIELDS = [
    "frame_id", "worker_id", "core_id", "cpu_id", "capture_ms", "preprocess_ms",
    "input_copy_ms", "preprocess_submit_ms", "copied_bytes", "queue_wait_ms",
    "inference_ms", "postprocess_ms", "end_to_end_ms", "frame_age_ms",
    "detections", "overwritten", "queued",
]


def percentile(values: List[float], quantile: float) -> float:
    if not values:
        return math.nan
    ordered = sorted(values)
    position = (len(ordered) - 1) * quantile
    lower = math.floor(position)
    upper = math.ceil(position)
    if lower == upper:
        return ordered[lower]
    return ordered[lower] + (ordered[upper] - ordered[lower]) * (position - lower)


def parse_raw(path: str) -> Tuple[
        DefaultDict[str, List[Dict[str, str]]], Dict[str, int], Dict[str, int],
        Dict[str, Dict[str, str]], int, List[str]]:
    rows: DefaultDict[str, List[Dict[str, str]]] = defaultdict(list)
    exits: Dict[str, int] = {}
    profile_exits: Dict[str, int] = {}
    summaries: Dict[str, Dict[str, str]] = {}
    warnings: List[str] = []
    restore_exit = 255
    label = "unknown"
    with open(path, "r", encoding="utf-8", errors="replace") as stream:
        for raw_line in stream:
            line = raw_line.strip()
            if line.startswith("RUN_BEGIN "):
                label = dict(PAIR_RE.findall(line)).get("label", "unknown")
            elif line.startswith("RUN_END "):
                pairs = dict(PAIR_RE.findall(line))
                exits[pairs.get("label", label)] = int(pairs.get("exit", "255"))
            elif line.startswith("PROFILE_END "):
                pairs = dict(PAIR_RE.findall(line))
                profile_exits[pairs.get("label", label)] = int(pairs.get("exit", "255"))
            elif line.startswith("PROFILE_RESTORE "):
                restore_exit = int(dict(PAIR_RE.findall(line)).get("exit", "255"))
            elif line.startswith("SUMMARY "):
                summaries[label] = dict(PAIR_RE.findall(line))
            elif line.startswith("METRIC "):
                parsed = dict(PAIR_RE.findall(line))
                if all(field in parsed for field in FIELDS):
                    rows[label].append(parsed)
            elif "unsupported_by_current_BSP" in line:
                warnings.append(line)
    return rows, exits, profile_exits, summaries, restore_exit, warnings


def parse_numbers(text: str) -> List[float]:
    values = []
    for token in text.split(";"):
        try:
            value = float(token)
            if value >= 0.0:
                values.append(value)
        except ValueError:
            continue
    return values


def parse_telemetry(path: str) -> Dict[str, Dict[str, List[float]]]:
    result: DefaultDict[str, DefaultDict[str, List[float]]] = defaultdict(
        lambda: defaultdict(list))
    try:
        with open(path, "r", encoding="utf-8") as stream:
            for row in csv.DictReader(stream):
                label = row["label"]
                result[label]["cpu_freq_khz"].extend(parse_numbers(row.get("cpu_freq_khz", "")))
                for name in ("npu_freq_hz", "ddr_freq_hz", "temperature_milli_c",
                             "context_switches", "cpu_migrations"):
                    try:
                        value = float(row.get(name, ""))
                        if value >= 0.0:
                            result[label][name].append(value)
                    except ValueError:
                        continue
    except (OSError, KeyError):
        return {}
    return {label: dict(values) for label, values in result.items()}


def mean(values: List[float]) -> float:
    return sum(values) / len(values) if values else math.nan


def improvement(baseline: float, candidate: float) -> float:
    if not math.isfinite(baseline) or baseline <= 0.0 or not math.isfinite(candidate):
        return math.nan
    return 100.0 * (baseline - candidate) / baseline


def main() -> int:
    parser = argparse.ArgumentParser(description="汇总 Phase5 系统调优 A/B")
    parser.add_argument("--raw", required=True)
    parser.add_argument("--telemetry", required=True)
    parser.add_argument("--csv", required=True)
    parser.add_argument("--summary", required=True)
    parser.add_argument("--cases", required=True)
    args = parser.parse_args()
    labels = [item for item in args.cases.split(",") if item]
    rows, exits, profile_exits, summaries, restore_exit, bsp_warnings = parse_raw(args.raw)
    telemetry = parse_telemetry(args.telemetry)

    with open(args.csv, "w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=["label"] + FIELDS)
        writer.writeheader()
        for label in labels:
            for row in rows.get(label, []):
                writer.writerow({"label": label, **{field: row[field] for field in FIELDS}})

    lines = ["Phase 5 Benchmark Summary", "", f"cases={','.join(labels)}"]
    failures: List[str] = []
    warnings: List[str] = list(dict.fromkeys(bsp_warnings))
    aggregate: Dict[str, Dict[str, float]] = {}
    for label in labels:
        data = rows.get(label, [])
        summary = summaries.get(label, {})
        case_telemetry = telemetry.get(label, {})
        runtime_s = float(summary.get("capture_runtime_ms", "0")) / 1000.0
        processed = float(summary.get("processed", "0"))
        values = {
            "fps": processed / runtime_s if runtime_s > 0.0 else math.nan,
            "infer_p50": percentile([float(row["inference_ms"]) for row in data], 0.50),
            "infer_p95": percentile([float(row["inference_ms"]) for row in data], 0.95),
            "queue_p95": percentile([float(row["queue_wait_ms"]) for row in data], 0.95),
            "e2e_p50": percentile([float(row["end_to_end_ms"]) for row in data], 0.50),
            "e2e_p95": percentile([float(row["end_to_end_ms"]) for row in data], 0.95),
            "age_p95": percentile([float(row["frame_age_ms"]) for row in data], 0.95),
            "cpu_mhz": mean(case_telemetry.get("cpu_freq_khz", [])) / 1000.0,
            "npu_mhz": mean(case_telemetry.get("npu_freq_hz", [])) / 1_000_000.0,
            "ddr_mhz": mean(case_telemetry.get("ddr_freq_hz", [])) / 1_000_000.0,
            "temp_c": max(case_telemetry.get("temperature_milli_c", [math.nan])) / 1000.0,
        }
        aggregate[label] = values
        lines.append(
            f"[{label}] exit={exits.get(label, 255)} profile_exit={profile_exits.get(label, 255)} "
            f"samples={len(data)} fps={values['fps']:.3f} "
            f"inference_p50_ms={values['infer_p50']:.3f} inference_p95_ms={values['infer_p95']:.3f} "
            f"queue_p95_ms={values['queue_p95']:.3f} e2e_p50_ms={values['e2e_p50']:.3f} "
            f"e2e_p95_ms={values['e2e_p95']:.3f} frame_age_p95_ms={values['age_p95']:.3f} "
            f"cpu_mean_mhz={values['cpu_mhz']:.1f} npu_mean_mhz={values['npu_mhz']:.1f} "
            f"ddr_mean_mhz={values['ddr_mhz']:.1f} temp_max_c={values['temp_c']:.1f}")
        if exits.get(label, 255) != 0 or profile_exits.get(label, 255) != 0:
            failures.append(f"{label} profile 或程序退出码非 0")
        if not data:
            failures.append(f"{label} 没有有效逐帧指标")
        if int(summary.get("inference_failures", "1")) != 0 or \
           int(summary.get("preprocess_failures", "1")) != 0 or \
           summary.get("workers_drained") != "1":
            failures.append(f"{label} 存在失败或 worker 未排空")
        if not case_telemetry:
            warnings.append(f"{label} 系统遥测 UNVERIFIED")

    if restore_exit != 0:
        failures.append("实验结束未完整恢复 stock")
    baseline = aggregate.get("stock")
    if baseline:
        lines.append("")
        for label in labels:
            if label == "stock" or label not in aggregate:
                continue
            lines.append(
                f"DELTA label={label} inference_p95_improvement_pct="
                f"{improvement(baseline['infer_p95'], aggregate[label]['infer_p95']):.3f} "
                f"e2e_p95_improvement_pct={improvement(baseline['e2e_p95'], aggregate[label]['e2e_p95']):.3f} "
                f"frame_age_p95_improvement_pct={improvement(baseline['age_p95'], aggregate[label]['age_p95']):.3f}")
        if "balanced" in aggregate:
            balanced_e2e_gain = improvement(baseline["e2e_p95"], aggregate["balanced"]["e2e_p95"])
            balanced_temp_delta = aggregate["balanced"]["temp_c"] - baseline["temp_c"]
            recommended = math.isfinite(balanced_e2e_gain) and balanced_e2e_gain >= 3.0 and \
                (not math.isfinite(balanced_temp_delta) or balanced_temp_delta <= 5.0)
            lines.append(
                f"BALANCED_DECISION recommended={1 if recommended else 0} "
                f"e2e_p95_improvement_pct={balanced_e2e_gain:.3f} "
                f"temp_delta_c={balanced_temp_delta:.3f}")
    else:
        warnings.append("本轮没有 stock，无法计算相对收益")

    if failures:
        status = "FAIL"
        reasons = failures
    elif warnings:
        status = "WARN"
        reasons = warnings
    else:
        status = "PASS"
        reasons = ["所有 case 正常退出、指标完整且 stock 已恢复"]
    lines.extend(["", f"stock_restore_exit={restore_exit}", f"RESULT={status}"])
    lines.extend(f"REASON={reason}" for reason in reasons)
    with open(args.summary, "w", encoding="utf-8") as stream:
        stream.write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 1 if status == "FAIL" else 0


if __name__ == "__main__":
    raise SystemExit(main())
