#!/usr/bin/env python3
"""汇总 Phase3 的 1/2/3 worker 实验，并验证固定 NPU core 的真实负载。"""

import argparse
import csv
import math
import re
from collections import defaultdict
from typing import DefaultDict, Dict, List, Tuple


PAIR_RE = re.compile(r"([a-zA-Z0-9_]+)=([^\s]+)")
NPU_LOAD_RE = re.compile(r"Core([0-2]):\s*([0-9]+)%")
LABELS = ("W1", "W2", "W3")
FIELDS = [
    "frame_id", "worker_id", "core_id", "capture_ms", "preprocess_ms",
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
        DefaultDict[str, List[Dict[str, str]]], Dict[str, int],
        Dict[str, Dict[str, str]], DefaultDict[str, List[Dict[str, str]]]]:
    rows: DefaultDict[str, List[Dict[str, str]]] = defaultdict(list)
    exits: Dict[str, int] = {}
    summaries: Dict[str, Dict[str, str]] = {}
    workers: DefaultDict[str, List[Dict[str, str]]] = defaultdict(list)
    label = "unknown"
    with open(path, "r", encoding="utf-8", errors="replace") as stream:
        for raw_line in stream:
            line = raw_line.strip()
            if line.startswith("RUN_BEGIN "):
                label = dict(PAIR_RE.findall(line)).get("label", "unknown")
            elif line.startswith("RUN_END "):
                pairs = dict(PAIR_RE.findall(line))
                exits[pairs.get("label", label)] = int(pairs.get("exit", "255"))
            elif line.startswith("WORKER_SUMMARY "):
                workers[label].append(dict(PAIR_RE.findall(line)))
            elif line.startswith("SUMMARY "):
                summaries[label] = dict(PAIR_RE.findall(line))
            elif line.startswith("METRIC "):
                parsed = dict(PAIR_RE.findall(line))
                if all(field in parsed for field in FIELDS):
                    rows[label].append(parsed)
    return rows, exits, summaries, workers


def parse_telemetry(path: str) -> Dict[str, Dict[int, List[float]]]:
    loads: DefaultDict[str, DefaultDict[int, List[float]]] = defaultdict(
        lambda: defaultdict(list))
    try:
        with open(path, "r", encoding="utf-8") as stream:
            for row in csv.DictReader(stream):
                for core_text, value_text in NPU_LOAD_RE.findall(row.get("npu_load", "")):
                    loads[row["label"]][int(core_text)].append(float(value_text))
    except (OSError, KeyError, ValueError):
        return {}
    return {label: dict(core_values) for label, core_values in loads.items()}


def main() -> int:
    parser = argparse.ArgumentParser(description="汇总 Phase3 worker/core benchmark")
    parser.add_argument("--raw", required=True)
    parser.add_argument("--telemetry", required=True)
    parser.add_argument("--csv", required=True)
    parser.add_argument("--summary", required=True)
    args = parser.parse_args()

    rows, exits, run_summaries, workers = parse_raw(args.raw)
    npu_loads = parse_telemetry(args.telemetry)
    with open(args.csv, "w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=["label"] + FIELDS)
        writer.writeheader()
        for label in LABELS:
            for row in rows.get(label, []):
                writer.writerow({"label": label, **{field: row[field] for field in FIELDS}})

    lines: List[str] = ["Phase 3 Benchmark Summary", ""]
    aggregate: Dict[str, Dict[str, float]] = {}
    failures: List[str] = []
    warnings: List[str] = []
    for worker_count, label in enumerate(LABELS, start=1):
        data = rows.get(label, [])
        summary = run_summaries.get(label, {})
        runtime_s = float(summary.get("capture_runtime_ms", "0")) / 1000.0
        processed = float(summary.get("processed", "0"))
        current = {
            "output_fps": processed / runtime_s if runtime_s > 0.0 else math.nan,
            "inference_p50": percentile([float(row["inference_ms"]) for row in data], 0.50),
            "inference_p95": percentile([float(row["inference_ms"]) for row in data], 0.95),
            "queue_p95": percentile([float(row["queue_wait_ms"]) for row in data], 0.95),
            "e2e_p50": percentile([float(row["end_to_end_ms"]) for row in data], 0.50),
            "e2e_p95": percentile([float(row["end_to_end_ms"]) for row in data], 0.95),
            "max_queued": max((float(row["queued"]) for row in data), default=math.nan),
        }
        aggregate[label] = current
        worker_rows = workers.get(label, [])
        worker_text = ",".join(
            f"W{item.get('worker_id', '?')}/C{item.get('core_id', '?')}:"
            f"{item.get('tasks', '?')}@{item.get('inference_avg_ms', '?')}ms"
            for item in worker_rows) or "missing"
        load_text = ",".join(
            f"C{core}:mean={sum(values) / len(values):.1f}%/max={max(values):.0f}%"
            for core, values in sorted(npu_loads.get(label, {}).items())) or "UNVERIFIED"
        lines.append(
            f"[{label}] exit={exits.get(label, 255)} samples={len(data)} "
            f"aggregate_fps={current['output_fps']:.3f} "
            f"inference_p50_ms={current['inference_p50']:.3f} "
            f"inference_p95_ms={current['inference_p95']:.3f} "
            f"queue_p95_ms={current['queue_p95']:.3f} "
            f"e2e_p50_ms={current['e2e_p50']:.3f} "
            f"e2e_p95_ms={current['e2e_p95']:.3f}")
        lines.append(f"  workers={worker_text}")
        lines.append(f"  npu_load={load_text}")

        if exits.get(label, 255) != 0:
            failures.append(f"{label} 退出码非 0")
        if not data:
            failures.append(f"{label} 没有有效逐帧指标")
        if len(worker_rows) != worker_count:
            failures.append(f"{label} worker 汇总数量不是 {worker_count}")
        expected_cores = set(range(worker_count))
        metric_cores = {int(row["core_id"]) for row in data}
        summary_cores = {int(item.get("core_id", "-1")) for item in worker_rows}
        if metric_cores != expected_cores or summary_cores != expected_cores:
            failures.append(f"{label} 实际 worker/core 映射不完整")
        if any(item.get("core_mask_bound") != "1" or
               int(item.get("tasks", "0")) <= 0 or
               int(item.get("pending", "1")) != 0 for item in worker_rows):
            failures.append(f"{label} 存在未绑定、未执行或未排空 worker")
        if int(summary.get("inference_failures", "1")) != 0 or \
           int(summary.get("preprocess_failures", "1")) != 0:
            failures.append(f"{label} 存在预处理或推理失败")
        if summary.get("workers_drained") != "1":
            failures.append(f"{label} worker 统计不完整或退出时未排空")
        if data and current["max_queued"] > 1.0:
            failures.append(f"{label} Latest Frame 队列水位超过 1")

        case_loads = npu_loads.get(label, {})
        if not case_loads:
            warnings.append(f"{label} NPU debugfs 负载未采集，core 实际负载 UNVERIFIED")
        else:
            for core in expected_cores:
                if max(case_loads.get(core, [0.0])) <= 0.0:
                    failures.append(f"{label} 绑定 Core{core} 未观测到非零负载")

    eligible = [(label, values["output_fps"]) for label, values in aggregate.items()
                if math.isfinite(values["output_fps"]) and exits.get(label, 255) == 0]
    best_worker_count = 0
    if eligible:
        maximum_fps = max(value for _, value in eligible)
        # 2% 内视为吞吐相当，优先更少 context，以降低 RSS 和调度复杂度。
        near_best = [int(label[1:]) for label, value in eligible
                     if value >= maximum_fps * 0.98]
        best_worker_count = min(near_best)
    else:
        failures.append("没有可用于选择默认 worker 数的成功实验")

    if failures:
        status = "FAIL"
        reasons = failures
    elif warnings:
        status = "WARN"
        reasons = warnings
    else:
        status = "PASS"
        reasons = ["固定 core 映射、真实 NPU 负载、错误路径和 Latest Frame 水位均通过"]

    lines.extend(["", f"best_worker_count={best_worker_count}", f"RESULT={status}"])
    lines.extend(f"REASON={reason}" for reason in reasons)
    with open(args.summary, "w", encoding="utf-8") as stream:
        stream.write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 1 if status == "FAIL" else 0


if __name__ == "__main__":
    raise SystemExit(main())
