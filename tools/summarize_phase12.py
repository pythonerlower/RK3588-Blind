#!/usr/bin/env python3
"""汇总Phase12 FPS×NPU worker矩阵为CSV和Markdown。"""

import argparse
import csv
import math
import re
from pathlib import Path
from typing import Dict, List


PAIR_RE = re.compile(r"([A-Za-z0-9_]+)=([^\s]+)")
CASE_RE = re.compile(r"F(\d+)_N(\d+)_W(\d+)_raw\.log$")
LOAD_RE = re.compile(r"Core0:\s*(\d+)%.*Core1:\s*(\d+)%.*Core2:\s*(\d+)%")


def percentile(values: List[float], quantile: float) -> float:
    if not values:
        return math.nan
    values = sorted(values)
    position = (len(values) - 1) * quantile
    lower = int(math.floor(position))
    upper = int(math.ceil(position))
    if lower == upper:
        return values[lower]
    return values[lower] + (values[upper] - values[lower]) * (position - lower)


def parse_case(raw_path: Path) -> Dict[str, object]:
    match = CASE_RE.search(raw_path.name)
    if match is None:
        raise ValueError("invalid case filename: " + raw_path.name)
    front_limit, near_limit, workers = (int(value) for value in match.groups())
    metrics = {"FRONT": {"queue": [], "inference": [], "age": [], "e2e": []},
               "NEAR": {"queue": [], "inference": [], "age": [], "e2e": []}}
    camera: Dict[str, str] = {}
    summary: Dict[str, str] = {}
    worker_tasks: List[int] = []
    with raw_path.open(encoding="utf-8", errors="replace") as stream:
        for line in stream:
            pairs = dict(PAIR_RE.findall(line))
            if line.startswith("METRIC ") and pairs.get("camera_role") in metrics:
                role = pairs["camera_role"]
                try:
                    metrics[role]["queue"].append(float(pairs["queue_wait_ms"]))
                    metrics[role]["inference"].append(float(pairs["inference_ms"]))
                    metrics[role]["age"].append(float(pairs["frame_age_ms"]))
                    metrics[role]["e2e"].append(float(pairs["end_to_end_ms"]))
                except (KeyError, ValueError):
                    continue
            elif line.startswith("CAMERA_SUMMARY "):
                camera = pairs
            elif line.startswith("SUMMARY "):
                summary = pairs
            elif line.startswith("WORKER_SUMMARY "):
                worker_tasks.append(int(pairs.get("tasks", "0")))

    loads = [[], [], []]  # type: List[List[float]]
    load_path = raw_path.with_name(raw_path.name.replace("_raw.log", "_npu_load.log"))
    with load_path.open(encoding="utf-8", errors="replace") as stream:
        for line in stream:
            match_load = LOAD_RE.search(line)
            if match_load:
                for index, value in enumerate(match_load.groups()):
                    loads[index].append(float(value))

    telemetry_path = raw_path.with_name(raw_path.name.replace("_raw.log", "_telemetry.csv"))
    with telemetry_path.open(encoding="utf-8", errors="replace") as stream:
        telemetry = list(csv.DictReader(stream))
    cpu = [float(row["cpu_total_pct"]) for row in telemetry if row.get("cpu_total_pct")]
    rss = [float(row["rss_kb"]) for row in telemetry if row.get("rss_kb")]
    temperature = [float(row["temperature_milli_c"]) / 1000.0 for row in telemetry
                   if row.get("temperature_milli_c")]
    runtime_ms = float(summary.get("capture_runtime_ms", "0"))
    if runtime_ms <= 0.0 or not cpu or not rss or not temperature or any(not values for values in loads):
        raise RuntimeError("incomplete runtime/NPU/telemetry evidence: " + raw_path.name)
    front_processed = int(camera.get("front_processed", "0"))
    near_processed = int(camera.get("near_processed", "0"))
    total_processed = front_processed + near_processed
    mean_tasks = sum(worker_tasks) / len(worker_tasks) if worker_tasks else 0.0
    imbalance = ((max(worker_tasks) - min(worker_tasks)) / mean_tasks * 100.0
                 if mean_tasks > 0.0 else math.nan)
    return {
        "front_limit_fps": front_limit, "near_limit_fps": near_limit,
        "workers": workers, "front_processed_fps": front_processed * 1000.0 / runtime_ms,
        "near_processed_fps": near_processed * 1000.0 / runtime_ms,
        "total_processed_fps": total_processed * 1000.0 / runtime_ms,
        "front_queue_p95_ms": percentile(metrics["FRONT"]["queue"], 0.95),
        "near_queue_p95_ms": percentile(metrics["NEAR"]["queue"], 0.95),
        "front_inference_p95_ms": percentile(metrics["FRONT"]["inference"], 0.95),
        "near_inference_p95_ms": percentile(metrics["NEAR"]["inference"], 0.95),
        "front_age_p95_ms": percentile(metrics["FRONT"]["age"], 0.95),
        "near_age_p95_ms": percentile(metrics["NEAR"]["age"], 0.95),
        "front_e2e_p95_ms": percentile(metrics["FRONT"]["e2e"], 0.95),
        "near_e2e_p95_ms": percentile(metrics["NEAR"]["e2e"], 0.95),
        "overwritten": int(summary.get("overwritten", "0")),
        "core0_load_mean": sum(loads[0]) / len(loads[0]),
        "core1_load_mean": sum(loads[1]) / len(loads[1]),
        "core2_load_mean": sum(loads[2]) / len(loads[2]),
        "worker_imbalance_pct": imbalance,
        "cpu_mean_pct": sum(cpu) / len(cpu), "rss_max_kb": max(rss),
        "temperature_max_c": max(temperature),
        "worker_tasks": "/".join(str(value) for value in worker_tasks),
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--input-dir", required=True)
    parser.add_argument("--csv", required=True)
    parser.add_argument("--markdown", required=True)
    args = parser.parse_args()
    rows = [parse_case(path) for path in sorted(Path(args.input_dir).glob("F*_N*_W*_raw.log"))]
    if len(rows) != 15:
        raise RuntimeError("expected 15 matrix cases, got " + str(len(rows)))
    rows.sort(key=lambda row: (row["front_limit_fps"], row["near_limit_fps"], row["workers"]))
    fieldnames = list(rows[0].keys())
    with open(args.csv, "w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=fieldnames)
        writer.writeheader()
        writer.writerows(rows)
    lines = ["# Phase12 FPS × NPU核心数矩阵", "",
             "| FRONT/NEAR限制 | worker | 实际FRONT/NEAR FPS | Core0/1/2均值 | "
             "FRONT/NEAR Frame Age P95 | 覆盖 | RSS KiB |",
             "|---|---:|---:|---:|---:|---:|---:|"]
    for row in rows:
        lines.append(
            f"| {row['front_limit_fps']}/{row['near_limit_fps']} | {row['workers']} | "
            f"{row['front_processed_fps']:.2f}/{row['near_processed_fps']:.2f} | "
            f"{row['core0_load_mean']:.1f}/{row['core1_load_mean']:.1f}/"
            f"{row['core2_load_mean']:.1f}% | {row['front_age_p95_ms']:.2f}/"
            f"{row['near_age_p95_ms']:.2f} ms | {row['overwritten']} | "
            f"{row['rss_max_kb']:.0f} |")
    Path(args.markdown).write_text("\n".join(lines) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
