#!/usr/bin/env python3
"""汇总 Phase11 单摄/双采集/双 AI、软同步、事件融合与降级证据。"""

import argparse
import csv
import math
import re
from typing import Dict, List


PAIR_RE = re.compile(r"([a-zA-Z0-9_]+)=([^\s]+)")
LABELS = ("SINGLE_FINAL", "DUAL_CAPTURE", "DUAL_AI_FUSION", "FALLBACK")
FIELDS = ("preprocess_ms", "queue_wait_ms", "inference_ms", "end_to_end_ms",
          "frame_age_ms")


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


def number(values: Dict[str, str], key: str, default: float = -1.0) -> float:
    try:
        return float(values.get(key, str(default)))
    except ValueError:
        return default


def parse(path: str) -> Dict[str, object]:
    cases: Dict[str, Dict[str, object]] = {
        label: {"metrics": [], "vision": {}, "camera": {}, "sync": {},
                "fusion": {}, "exit": 255} for label in LABELS
    }
    result: Dict[str, object] = {"cases": cases, "scenario": {}, "scenario_exit": 255,
                                "sync_rows": [], "event_lines": []}
    current = ""
    with open(path, "r", encoding="utf-8", errors="replace") as stream:
        for raw_line in stream:
            line = raw_line.strip()
            pairs = dict(PAIR_RE.findall(line))
            if line.startswith("RUN_BEGIN ") and pairs.get("label") in cases:
                current = pairs["label"]
            elif line.startswith("METRIC ") and current:
                try:
                    row = {field: float(pairs[field]) for field in FIELDS}
                    row["label"] = current
                    row["camera_role"] = pairs["camera_role"]
                    row["host_pts_ns"] = float(pairs["host_pts_ns"])
                    cases[current]["metrics"].append(row)  # type: ignore[union-attr]
                except (KeyError, ValueError):
                    continue
            elif line.startswith("SUMMARY ") and current:
                cases[current]["vision"] = pairs
            elif line.startswith("CAMERA_SUMMARY ") and current:
                cases[current]["camera"] = pairs
            elif line.startswith("SYNC_SUMMARY ") and current:
                cases[current]["sync"] = pairs
            elif line.startswith("FUSION_SUMMARY ") and current:
                cases[current]["fusion"] = pairs
                result["event_lines"].append(f"{current} {line}")  # type: ignore[union-attr]
            elif line.startswith("SYNC_PAIR ") and current:
                result["sync_rows"].append({  # type: ignore[union-attr]
                    "label": current,
                    "front_frame": pairs.get("front_frame", ""),
                    "near_frame": pairs.get("near_frame", ""),
                    "pair_delta_ms": pairs.get("pair_delta_ms", ""),
                    "pair_state": pairs.get("pair_state", ""),
                })
            elif line.startswith("SAFETY_EVENT ") and current:
                result["event_lines"].append(f"{current} {line}")  # type: ignore[union-attr]
            elif line.startswith("RUN_END ") and pairs.get("label") in cases:
                label = pairs["label"]
                cases[label]["exit"] = int(pairs.get("exit", "255"))
                current = ""
            elif line.startswith("PHASE11_SCENARIO_SUMMARY "):
                result["scenario"] = pairs
                result["event_lines"].append(f"SCENARIO {line}")  # type: ignore[union-attr]
            elif line.startswith("SCENARIO_END "):
                result["scenario_exit"] = int(pairs.get("exit", "255"))
    return result


def parse_telemetry(path: str) -> Dict[str, Dict[str, float]]:
    grouped: Dict[str, Dict[str, List[float]]] = {
        label: {"cpu": [], "npu": [], "rss": [], "temperature": []}
        for label in LABELS
    }
    with open(path, "r", encoding="utf-8", errors="replace") as stream:
        for row in csv.DictReader(stream):
            label = row.get("label", "")
            if label not in grouped:
                continue
            for source, target in (("cpu_total_pct", "cpu"), ("rss_kb", "rss"),
                                   ("temperature_milli_c", "temperature")):
                try:
                    value = float(row.get(source, ""))
                    if value >= 0:
                        grouped[label][target].append(value)
                except ValueError:
                    pass
            for value in re.findall(r"\d+(?:\.\d+)?", row.get("npu_load", "")):
                numeric = float(value)
                if 0.0 <= numeric <= 100.0:
                    grouped[label]["npu"].append(numeric)
    output: Dict[str, Dict[str, float]] = {}
    for label, values in grouped.items():
        output[label] = {
            "cpu_mean": sum(values["cpu"]) / len(values["cpu"]) if values["cpu"] else math.nan,
            "npu_mean": sum(values["npu"]) / len(values["npu"]) if values["npu"] else math.nan,
            "rss_max": max(values["rss"]) if values["rss"] else math.nan,
            "temperature_max": max(values["temperature"]) / 1000.0
                               if values["temperature"] else math.nan,
        }
    return output


def main() -> int:
    parser = argparse.ArgumentParser(description="汇总 Phase11 异构双摄验证")
    parser.add_argument("--raw", required=True)
    parser.add_argument("--telemetry", required=True)
    parser.add_argument("--csv", required=True)
    parser.add_argument("--sync-csv", required=True)
    parser.add_argument("--events", required=True)
    parser.add_argument("--summary", required=True)
    args = parser.parse_args()

    parsed = parse(args.raw)
    telemetry = parse_telemetry(args.telemetry)
    cases: Dict[str, Dict[str, object]] = parsed["cases"]  # type: ignore[assignment]
    all_rows: List[Dict[str, object]] = []
    p95: Dict[str, Dict[str, float]] = {}
    lines = ["Phase 11 Multi-Camera Summary", ""]
    core_ok = True
    for label in LABELS:
        case = cases[label]
        metrics: List[Dict[str, object]] = case["metrics"]  # type: ignore[assignment]
        all_rows.extend(metrics)
        p95[label] = {}
        for role in ("FRONT", "NEAR"):
            role_rows = [row for row in metrics if row["camera_role"] == role]
            percentiles = {
                field: (percentile([float(row[field]) for row in role_rows], 0.50),
                        percentile([float(row[field]) for row in role_rows], 0.95))
                for field in FIELDS
            }
            e2e = percentiles["end_to_end_ms"][1]
            age = percentiles["frame_age_ms"][1]
            p95[label][role] = e2e
            camera: Dict[str, str] = case["camera"]  # type: ignore[assignment]
            vision: Dict[str, str] = case["vision"]  # type: ignore[assignment]
            runtime_ms = number(vision, "capture_runtime_ms", 0)
            processed = number(camera, role.lower() + "_processed", 0)
            processed_fps = processed * 1000.0 / runtime_ms if runtime_ms > 0 else math.nan
            lines.append(f"{label}/{role}: samples={len(role_rows)} "
                         f"processed_fps={processed_fps:.3f} "
                         f"preprocess_p50/p95_ms={percentiles['preprocess_ms'][0]:.3f}/"
                         f"{percentiles['preprocess_ms'][1]:.3f} "
                         f"inference_p50/p95_ms={percentiles['inference_ms'][0]:.3f}/"
                         f"{percentiles['inference_ms'][1]:.3f} "
                         f"e2e_p50/p95_ms={percentiles['end_to_end_ms'][0]:.3f}/{e2e:.3f} "
                         f"frame_age_p50/p95_ms={percentiles['frame_age_ms'][0]:.3f}/{age:.3f}")
        vision: Dict[str, str] = case["vision"]  # type: ignore[assignment]
        if case["exit"] != 0 or number(vision, "inference_failures", 1) != 0 or \
                number(vision, "preprocess_failures", 1) != 0 or \
                number(vision, "workers_drained", 0) != 1:
            core_ok = False
        system = telemetry[label]
        lines.append(f"{label}/SYSTEM: cpu_mean_pct={system['cpu_mean']:.3f} "
                     f"npu_load_mean_pct={system['npu_mean']:.3f} "
                     f"rss_max_kb={system['rss_max']:.0f} "
                     f"temperature_max_c={system['temperature_max']:.3f}")

    dual_capture: Dict[str, str] = cases["DUAL_CAPTURE"]["camera"]  # type: ignore[assignment]
    dual_ai: Dict[str, str] = cases["DUAL_AI_FUSION"]["camera"]  # type: ignore[assignment]
    fallback: Dict[str, str] = cases["FALLBACK"]["camera"]  # type: ignore[assignment]
    sync: Dict[str, str] = cases["DUAL_AI_FUSION"]["sync"]  # type: ignore[assignment]

    dual_capture_pass = (number(dual_capture, "front_captured", 0) > 0 and
                         number(dual_capture, "near_captured", 0) > 0 and
                         number(dual_capture, "front_processed", 0) > 0 and
                         number(dual_capture, "near_processed", -1) == 0 and
                         number(dual_capture, "front_capture_failures", 1) == 0 and
                         number(dual_capture, "near_capture_failures", 1) == 0)
    dual_ai_pass = (number(dual_ai, "front_processed", 0) > 0 and
                    number(dual_ai, "near_processed", 0) > 0 and
                    number(dual_ai, "scheduler_front_starvation", 1) == 0 and
                    number(dual_ai, "scheduler_near_starvation", 1) == 0)
    sync_pass = (number(sync, "matched", 0) > 0 and
                 number(sync, "pair_delta_p95_ms", 1001) <= 33.0 and
                 any(float(row["host_pts_ns"]) > 0
                     for row in cases["DUAL_AI_FUSION"]["metrics"]))
    scenario: Dict[str, str] = parsed["scenario"]  # type: ignore[assignment]
    event_pass = (parsed["scenario_exit"] == 0 and scenario.get("pass") == "1" and
                  scenario.get("front_only") == "1" and scenario.get("near_only") == "1" and
                  scenario.get("fused") == "1" and
                  scenario.get("duplicate_suppressed") == "1")
    query_pass = (scenario.get("query_front") == "1" and
                  scenario.get("query_near") == "1" and
                  scenario.get("query_surroundings") == "1")
    fallback_pass = (number(fallback, "front_processed", 0) > 0 and
                     number(fallback, "near_processed", -1) == 0 and
                     number(fallback, "near_capture_failures", 0) > 0)

    baseline = p95["SINGLE_FINAL"]["FRONT"]
    dual = p95["DUAL_AI_FUSION"]["FRONT"]
    regression = math.nan
    perf_pass = False
    if not math.isnan(baseline) and baseline > 0 and not math.isnan(dual):
        regression = (dual - baseline) / baseline * 100.0
        perf_pass = regression <= 15.0
    phase_pass = (core_ok and dual_capture_pass and dual_ai_pass and sync_pass and
                  event_pass and query_pass and fallback_pass)
    lines.extend(["", f"front_e2e_p95_regression_pct={regression:.3f}",
                  f"DUAL_CAPTURE_PASS={int(dual_capture_pass)}",
                  f"DUAL_AI_PASS={int(dual_ai_pass)}",
                  f"SYNC_OBSERVABLE_PASS={int(sync_pass)}",
                  f"EVENT_FUSION_PASS={int(event_pass)}",
                  f"MULTIMODAL_QUERY_PASS={int(query_pass)}",
                  f"FALLBACK_PASS={int(fallback_pass)}",
                  f"PERF_PASS={int(perf_pass)}",
                  f"PHASE11_PASS={int(phase_pass)}"])
    if not perf_pass:
        lines.append("PERF_WARN=FRONT E2E P95 相对单摄回退超过 15%")

    with open(args.csv, "w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=["label", "camera_role", "host_pts_ns"] +
                                list(FIELDS))
        writer.writeheader()
        writer.writerows(all_rows)
    with open(args.sync_csv, "w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=["label", "front_frame", "near_frame",
                                                        "pair_delta_ms", "pair_state"])
        writer.writeheader()
        writer.writerows(parsed["sync_rows"])  # type: ignore[arg-type]
    with open(args.events, "w", encoding="utf-8") as stream:
        event_lines: List[str] = parsed["event_lines"]  # type: ignore[assignment]
        stream.write("\n".join(event_lines) + ("\n" if event_lines else ""))
    with open(args.summary, "w", encoding="utf-8") as stream:
        stream.write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 0 if phase_pass else 1


if __name__ == "__main__":
    raise SystemExit(main())
