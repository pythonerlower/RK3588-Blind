#!/usr/bin/env python3
"""汇总 Phase8 视觉、MPP 录像、RTP/UDP 推流三组对比证据。"""

import argparse
import csv
import math
import re
from typing import Dict, List


PAIR_RE = re.compile(r"([a-zA-Z0-9_]+)=([^\s]+)")
LABELS = ("VISION", "RECORD", "RECORD_STREAM")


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


def parse_raw(path: str) -> Dict[str, Dict[str, object]]:
    cases: Dict[str, Dict[str, object]] = {
        label: {"metrics": [], "vision": {}, "media": {}, "exit": 255, "probe": {}}
        for label in LABELS
    }
    current = ""
    with open(path, "r", encoding="utf-8", errors="replace") as stream:
        for raw_line in stream:
            line = raw_line.strip()
            pairs = dict(PAIR_RE.findall(line))
            if line.startswith("RUN_BEGIN ") and pairs.get("label") in cases:
                current = pairs["label"]
            elif line.startswith("METRIC ") and current:
                try:
                    cases[current]["metrics"].append({  # type: ignore[union-attr]
                        "label": current,
                        "inference_ms": float(pairs["inference_ms"]),
                        "end_to_end_ms": float(pairs["end_to_end_ms"]),
                        "frame_age_ms": float(pairs["frame_age_ms"]),
                    })
                except (KeyError, ValueError):
                    continue
            elif line.startswith("SUMMARY ") and current:
                cases[current]["vision"] = pairs
            elif line.startswith("MEDIA_SUMMARY ") and current:
                cases[current]["media"] = pairs
            elif line.startswith("RUN_END ") and pairs.get("label") in cases:
                label = pairs["label"]
                try:
                    cases[label]["exit"] = int(pairs.get("exit", "255"))
                except ValueError:
                    pass
                current = ""
            elif line.startswith("FILE_PROBE ") and pairs.get("label") in cases:
                cases[pairs["label"]]["probe"] = pairs
    return cases


def parse_telemetry(path: str) -> Dict[str, Dict[str, float]]:
    grouped: Dict[str, Dict[str, List[float]]] = {
        label: {"cpu": [], "rss": []} for label in LABELS
    }
    try:
        with open(path, "r", encoding="utf-8") as stream:
            for row in csv.DictReader(stream):
                label = row.get("label", "")
                if label not in grouped:
                    continue
                try:
                    grouped[label]["cpu"].append(float(row["cpu_total_pct"]))
                    grouped[label]["rss"].append(float(row["rss_kb"]))
                except (KeyError, ValueError):
                    continue
    except OSError:
        pass
    return {
        label: {
            "cpu_mean": sum(values["cpu"]) / len(values["cpu"]) if values["cpu"] else math.nan,
            "rss_max": max(values["rss"]) if values["rss"] else math.nan,
            "rows": float(len(values["cpu"])),
        }
        for label, values in grouped.items()
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="汇总 Phase8 MPP 媒体旁路验证")
    parser.add_argument("--raw", required=True)
    parser.add_argument("--telemetry", required=True)
    parser.add_argument("--csv", required=True)
    parser.add_argument("--summary", required=True)
    args = parser.parse_args()

    cases = parse_raw(args.raw)
    telemetry = parse_telemetry(args.telemetry)
    all_metrics: List[Dict[str, object]] = []
    failures: List[str] = []
    warnings: List[str] = []
    lines = ["Phase 8 MPP Record/Stream Summary", ""]
    e2e: Dict[str, float] = {}

    for label in LABELS:
        case = cases[label]
        metrics: List[Dict[str, object]] = case["metrics"]  # type: ignore[assignment]
        vision: Dict[str, str] = case["vision"]  # type: ignore[assignment]
        media: Dict[str, str] = case["media"]  # type: ignore[assignment]
        probe: Dict[str, str] = case["probe"]  # type: ignore[assignment]
        all_metrics.extend(metrics)
        e2e[label] = percentile([float(row["end_to_end_ms"]) for row in metrics], 0.95)
        infer_p95 = percentile([float(row["inference_ms"]) for row in metrics], 0.95)
        expected_media = label != "VISION"
        if case["exit"] != 0:
            failures.append(f"{label} 程序退出码非 0")
        if not metrics or vision.get("workers_drained") != "1" or \
                number(vision, "inference_failures", 1) != 0 or \
                number(vision, "preprocess_failures", 1) != 0:
            failures.append(f"{label} 视觉链路无指标、未排空或存在失败")
        if number(media, "enabled", -1) != (1 if expected_media else 0):
            failures.append(f"{label} 媒体启用状态不符合测试配置")
        if expected_media:
            if number(media, "encoded", 0) <= 0 or number(media, "encode_failures", 1) != 0:
                failures.append(f"{label} MPP 未输出帧或存在编码失败")
            if number(media, "file_failures", 1) != 0 or number(media, "stream_failures", 1) != 0:
                failures.append(f"{label} file/stream sink 存在失败")
            if number(media, "queue_high_watermark", 99) > 4:
                failures.append(f"{label} 编码队列超过固定容量")
        if label in ("RECORD", "RECORD_STREAM") and (
                number(probe, "exit", 1) != 0 or number(probe, "bytes", 0) <= 0):
            failures.append(f"{label} H.264 文件 ffprobe 验证失败")
        lines.append(
            f"{label}: exit={case['exit']} samples={len(metrics)} "
            f"inference_p95_ms={infer_p95:.3f} e2e_p95_ms={e2e[label]:.3f} "
            f"cpu_mean_pct={telemetry[label]['cpu_mean']:.3f} "
            f"rss_max_kb={telemetry[label]['rss_max']:.0f} "
            f"encoded={int(number(media, 'encoded', 0))} "
            f"dropped={int(number(media, 'dropped', 0))} "
            f"encode_fps={number(media, 'encode_fps', 0):.3f} "
            f"bitrate_bps={number(media, 'bitrate_bps', 0):.0f}"
        )

    if not math.isnan(e2e["VISION"]):
        for label in ("RECORD", "RECORD_STREAM"):
            regression = (e2e[label] - e2e["VISION"]) / e2e["VISION"] * 100.0
            lines.append(f"{label}_e2e_p95_regression_pct={regression:.3f}")
            if regression > 15.0:
                warnings.append(f"{label} Vision E2E P95 相对视觉基线回退超过 15%")
    if any(telemetry[label]["rows"] == 0 for label in LABELS):
        warnings.append("至少一组系统遥测缺失")

    with open(args.csv, "w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(
            stream, fieldnames=["label", "inference_ms", "end_to_end_ms", "frame_age_ms"])
        writer.writeheader()
        writer.writerows(all_metrics)

    if failures:
        status, reasons = "FAIL", failures
    elif warnings:
        status, reasons = "WARN", warnings
    else:
        status, reasons = "PASS", ["三组视觉/MPP/文件/RTP 发送链路均满足 Phase8 自动检查"]
    lines.extend(["", f"RESULT={status}"])
    lines.extend(f"REASON={reason}" for reason in reasons)
    with open(args.summary, "w", encoding="utf-8") as stream:
        stream.write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 1 if status == "FAIL" else 0


if __name__ == "__main__":
    raise SystemExit(main())
