#!/usr/bin/env python3
"""把逐帧 METRIC 与系统遥测汇总为 Phase 1 CSV 和 PASS/WARN/FAIL 报告。"""

import argparse
import csv
import math
import re
from collections import defaultdict
from typing import DefaultDict, Dict, List, Tuple


METRIC_RE = re.compile(r"^METRIC\s+(.*)$")
PAIR_RE = re.compile(r"([a-zA-Z0-9_]+)=([^\s]+)")
FIELDS = [
    "frame_id", "capture_ms", "preprocess_ms", "queue_wait_ms", "inference_ms",
    "postprocess_ms", "end_to_end_ms", "frame_age_ms", "detections", "overwritten", "queued",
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


def parse_raw(path: str) -> Tuple[DefaultDict[str, List[Dict[str, str]]], Dict[str, int], Dict[str, Dict[str, str]]]:
    rows: DefaultDict[str, List[Dict[str, str]]] = defaultdict(list)
    exits: Dict[str, int] = {}
    run_summaries: Dict[str, Dict[str, str]] = {}
    label = "unknown"
    with open(path, "r", encoding="utf-8", errors="replace") as stream:
        for raw_line in stream:
            line = raw_line.strip()
            if line.startswith("RUN_BEGIN "):
                label = dict(PAIR_RE.findall(line)).get("label", "unknown")
            elif line.startswith("RUN_END "):
                pairs = dict(PAIR_RE.findall(line))
                exits[pairs.get("label", label)] = int(pairs.get("exit", "255"))
            elif line.startswith("SUMMARY "):
                run_summaries[label] = dict(PAIR_RE.findall(line))
            else:
                match = METRIC_RE.match(line)
                if match:
                    parsed = dict(PAIR_RE.findall(match.group(1)))
                    if all(field in parsed for field in FIELDS):
                        parsed["label"] = label
                        rows[label].append(parsed)
    return rows, exits, run_summaries


def mean_cpu(path: str) -> Dict[str, float]:
    values: DefaultDict[str, List[float]] = defaultdict(list)
    try:
        with open(path, "r", encoding="utf-8") as stream:
            for row in csv.DictReader(stream):
                value = float(row["cpu_total_pct"])
                if value >= 0.0:
                    values[row["label"]].append(value)
    except (OSError, KeyError, ValueError):
        return {}
    return {label: sum(items) / len(items) for label, items in values.items() if items}


def main() -> int:
    parser = argparse.ArgumentParser(description="汇总 Phase 1 benchmark")
    parser.add_argument("--raw", required=True)
    parser.add_argument("--telemetry", required=True)
    parser.add_argument("--csv", required=True)
    parser.add_argument("--summary", required=True)
    args = parser.parse_args()

    rows, exits, run_summaries = parse_raw(args.raw)
    cpu_means = mean_cpu(args.telemetry)
    with open(args.csv, "w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=["label"] + FIELDS)
        writer.writeheader()
        for label in ("A", "B"):
            writer.writerows(rows.get(label, []))

    lines: List[str] = ["Phase 1 Benchmark Summary", ""]
    summaries: Dict[str, Dict[str, float]] = {}
    for label in ("A", "B"):
        data = rows.get(label, [])
        summary: Dict[str, float] = {"samples": float(len(data))}
        for field in FIELDS[1:8]:
            values = [float(row[field]) for row in data]
            summary[f"{field}_p50"] = percentile(values, 0.50)
            summary[f"{field}_p95"] = percentile(values, 0.95)
        summary["max_queued"] = max((float(row["queued"]) for row in data), default=math.nan)
        summary["overwritten"] = max((float(row["overwritten"]) for row in data), default=0.0)
        summaries[label] = summary
        run_summary = run_summaries.get(label, {})
        runtime_s = float(run_summary.get("capture_runtime_ms", "0")) / 1000.0
        camera_fps = float(run_summary.get("captured", "0")) / runtime_s if runtime_s > 0.0 else math.nan
        output_fps = float(run_summary.get("processed", "0")) / runtime_s if runtime_s > 0.0 else math.nan
        lines.append(
            f"[{label}] exit={exits.get(label, 255)} samples={len(data)} "
            f"camera_fps={camera_fps:.3f} output_fps={output_fps:.3f} "
            f"cpu_mean_pct={cpu_means.get(label, math.nan):.3f}")
        for field in ("preprocess_ms", "queue_wait_ms", "inference_ms", "postprocess_ms",
                      "end_to_end_ms", "frame_age_ms"):
            lines.append(
                f"  {field}: P50={summary[field + '_p50']:.3f} P95={summary[field + '_p95']:.3f}")
        lines.append(
            f"  max_queued={summary['max_queued']:.0f} overwritten={summary['overwritten']:.0f}")

    failure_reasons: List[str] = []
    if any(exits.get(label, 255) != 0 for label in ("A", "B")):
        failure_reasons.append("A/B 至少一组运行退出码非 0")
    if any(not rows.get(label) for label in ("A", "B")):
        failure_reasons.append("A/B 至少一组没有有效逐帧指标")
    if rows.get("B") and summaries["B"]["max_queued"] > 1.0:
        failure_reasons.append("Latest Frame 队列水位超过 1")

    if failure_reasons:
        status = "FAIL"
        reasons = failure_reasons
    else:
        rga_faster = summaries["B"]["preprocess_ms_p50"] < summaries["A"]["preprocess_ms_p50"] * 0.98
        cpu_lower = ("A" in cpu_means and "B" in cpu_means and
                     cpu_means["B"] < cpu_means["A"] * 0.95)
        age_not_worse = summaries["B"]["frame_age_ms_p95"] <= summaries["A"]["frame_age_ms_p95"] * 1.05
        if age_not_worse and (rga_faster or cpu_lower):
            status = "PASS"
            reasons = ["RGA 预处理耗时或 CPU 占用有稳定收益，且 Latest Frame 的 P95 Frame Age 未恶化"]
        else:
            status = "WARN"
            reasons = ["正确性/有界队列通过，但性能收益或 Frame Age 条件未同时满足"]

    lines.extend(["", f"RESULT={status}"] + [f"REASON={reason}" for reason in reasons])
    with open(args.summary, "w", encoding="utf-8") as stream:
        stream.write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 1 if status == "FAIL" else 0


if __name__ == "__main__":
    raise SystemExit(main())
