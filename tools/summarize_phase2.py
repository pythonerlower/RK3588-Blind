#!/usr/bin/env python3
"""汇总 Phase2 copy/zero-copy A/B，并执行 correctness 与稳定性判定。"""

import argparse
import csv
import math
import re
from collections import defaultdict
from typing import DefaultDict, Dict, List, Tuple


PAIR_RE = re.compile(r"([a-zA-Z0-9_]+)=([^\s]+)")
FIELDS = [
    "frame_id", "capture_ms", "preprocess_ms", "input_copy_ms",
    "preprocess_submit_ms", "copied_bytes", "queue_wait_ms", "inference_ms",
    "postprocess_ms", "end_to_end_ms", "frame_age_ms", "detections",
    "overwritten", "queued",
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


def parse_raw(path: str) -> Tuple[DefaultDict[str, List[Dict[str, str]]],
                                  Dict[str, int], Dict[str, Dict[str, str]], int]:
    rows: DefaultDict[str, List[Dict[str, str]]] = defaultdict(list)
    exits: Dict[str, int] = {}
    summaries: Dict[str, Dict[str, str]] = {}
    label = "unknown"
    parity_exit = 255
    with open(path, "r", encoding="utf-8", errors="replace") as stream:
        for raw_line in stream:
            line = raw_line.strip()
            if line.startswith("PARITY_EXIT="):
                parity_exit = int(line.split("=", 1)[1])
            elif line.startswith("RUN_BEGIN "):
                label = dict(PAIR_RE.findall(line)).get("label", "unknown")
            elif line.startswith("RUN_END "):
                pairs = dict(PAIR_RE.findall(line))
                exits[pairs.get("label", label)] = int(pairs.get("exit", "255"))
            elif line.startswith("SUMMARY "):
                summaries[label] = dict(PAIR_RE.findall(line))
            elif line.startswith("METRIC "):
                parsed = dict(PAIR_RE.findall(line))
                if all(field in parsed for field in FIELDS):
                    rows[label].append(parsed)
    return rows, exits, summaries, parity_exit


def telemetry(path: str) -> Dict[str, Dict[str, float]]:
    cpu: DefaultDict[str, List[float]] = defaultdict(list)
    rss: DefaultDict[str, List[float]] = defaultdict(list)
    try:
        with open(path, "r", encoding="utf-8") as stream:
            for row in csv.DictReader(stream):
                label = row["label"]
                cpu_value = float(row["cpu_total_pct"])
                rss_value = float(row["rss_kb"])
                if cpu_value >= 0.0:
                    cpu[label].append(cpu_value)
                if rss_value >= 0.0:
                    rss[label].append(rss_value)
    except (OSError, KeyError, ValueError):
        return {}
    result: Dict[str, Dict[str, float]] = {}
    for label in set(cpu) | set(rss):
        rss_values = rss.get(label, [])
        stable_values = rss_values[len(rss_values) // 2:] if rss_values else []
        result[label] = {
            "cpu_mean": sum(cpu[label]) / len(cpu[label]) if cpu.get(label) else math.nan,
            "rss_max": max(rss_values) if rss_values else math.nan,
            "rss_stable_span": (max(stable_values) - min(stable_values))
                               if stable_values else math.nan,
        }
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description="汇总 Phase2 benchmark")
    parser.add_argument("--raw", required=True)
    parser.add_argument("--telemetry", required=True)
    parser.add_argument("--csv", required=True)
    parser.add_argument("--summary", required=True)
    args = parser.parse_args()

    rows, exits, run_summaries, parity_exit = parse_raw(args.raw)
    system = telemetry(args.telemetry)
    with open(args.csv, "w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=["label"] + FIELDS)
        writer.writeheader()
        for label in ("A", "B"):
            for row in rows.get(label, []):
                writer.writerow({"label": label, **{field: row[field] for field in FIELDS}})

    lines: List[str] = ["Phase 2 Benchmark Summary", "",
                        f"tensor_parity_exit={parity_exit}"]
    aggregate: Dict[str, Dict[str, float]] = {}
    for label in ("A", "B"):
        data = rows.get(label, [])
        current: Dict[str, float] = {"samples": float(len(data))}
        for field in ("preprocess_ms", "input_copy_ms", "preprocess_submit_ms",
                      "copied_bytes", "queue_wait_ms", "inference_ms",
                      "end_to_end_ms", "frame_age_ms"):
            values = [float(row[field]) for row in data]
            current[field + "_p50"] = percentile(values, 0.50)
            current[field + "_p95"] = percentile(values, 0.95)
        current["max_queued"] = max((float(row["queued"]) for row in data), default=math.nan)
        aggregate[label] = current
        summary = run_summaries.get(label, {})
        runtime_s = float(summary.get("capture_runtime_ms", "0")) / 1000.0
        camera_fps = float(summary.get("captured", "0")) / runtime_s if runtime_s > 0 else math.nan
        output_fps = float(summary.get("processed", "0")) / runtime_s if runtime_s > 0 else math.nan
        telemetry_values = system.get(label, {})
        lines.append(
            f"[{label}] exit={exits.get(label, 255)} samples={len(data)} "
            f"camera_fps={camera_fps:.3f} output_fps={output_fps:.3f} "
            f"cpu_mean_pct={telemetry_values.get('cpu_mean', math.nan):.3f} "
            f"rss_max_kb={telemetry_values.get('rss_max', math.nan):.0f} "
            f"rss_stable_span_kb={telemetry_values.get('rss_stable_span', math.nan):.0f}")
        for field in ("preprocess_submit_ms", "copied_bytes", "queue_wait_ms",
                      "inference_ms", "end_to_end_ms", "frame_age_ms"):
            lines.append(f"  {field}: P50={current[field + '_p50']:.3f} "
                         f"P95={current[field + '_p95']:.3f}")

    failures: List[str] = []
    if parity_exit != 0:
        failures.append("固定帧 copy/zero-copy tensor parity 未通过")
    if any(exits.get(label, 255) != 0 for label in ("A", "B")):
        failures.append("A/B 至少一组退出码非 0")
    if any(not rows.get(label) for label in ("A", "B")):
        failures.append("A/B 至少一组没有有效逐帧指标")
    for label in ("A", "B"):
        summary = run_summaries.get(label, {})
        if int(summary.get("inference_failures", "1")) != 0 or \
           int(summary.get("preprocess_failures", "1")) != 0:
            failures.append(f"{label} 存在预处理或推理失败")
    if rows.get("B") and aggregate["B"]["max_queued"] > 1.0:
        failures.append("zero-copy Latest Frame 队列水位超过 1")

    if failures:
        status = "FAIL"
        reasons = failures
    else:
        bytes_lower = aggregate["B"]["copied_bytes_p50"] < aggregate["A"]["copied_bytes_p50"]
        cpu_a = system.get("A", {}).get("cpu_mean", math.nan)
        cpu_b = system.get("B", {}).get("cpu_mean", math.nan)
        cpu_lower = math.isfinite(cpu_a) and math.isfinite(cpu_b) and cpu_b < cpu_a * 0.95
        e2e_lower = aggregate["B"]["end_to_end_ms_p95"] < aggregate["A"]["end_to_end_ms_p95"] * 0.98
        rss_stable = system.get("B", {}).get("rss_stable_span", math.inf) <= 8192.0
        if bytes_lower and rss_stable and (cpu_lower or e2e_lower):
            status = "PASS"
            reasons = ["tensor 正确性通过，复制字节下降，RSS 稳定，且 CPU 或 E2E P95 有稳定收益"]
        else:
            status = "WARN"
            reasons = ["功能与内存稳定性通过，但 CPU/E2E 稳定收益条件未同时满足"]

    lines.extend(["", f"RESULT={status}"] + [f"REASON={reason}" for reason in reasons])
    with open(args.summary, "w", encoding="utf-8") as stream:
        stream.write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 1 if status == "FAIL" else 0


if __name__ == "__main__":
    raise SystemExit(main())
