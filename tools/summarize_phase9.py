#!/usr/bin/env python3
"""汇总 Phase9 基线、已选视觉配置及最终多模态媒体链路证据。"""

import argparse
import csv
import math
import re
from typing import Dict, List


PAIR_RE = re.compile(r"([a-zA-Z0-9_]+)=([^\s]+)")
LABELS = ("BASELINE", "CURRENT", "FINAL")
METRIC_FIELDS = (
    "preprocess_ms", "queue_wait_ms", "inference_ms", "end_to_end_ms", "frame_age_ms")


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


def parse_raw(path: str) -> Dict[str, object]:
    cases: Dict[str, Dict[str, object]] = {
        label: {"metrics": [], "vision": {}, "safety": {}, "audio": {},
                "media": {}, "exit": 255} for label in LABELS
    }
    result: Dict[str, object] = {
        "cases": cases, "scenario": {}, "scenario_exit": 255,
        "command_file": {}, "command_file_exit": 255, "file_cases": [],
        "file_probe": {}, "rtp_probe": {}, "profile_restore_exit": 255,
    }
    current = ""
    in_command_file = False
    with open(path, "r", encoding="utf-8", errors="replace") as stream:
        for raw_line in stream:
            line = raw_line.strip()
            pairs = dict(PAIR_RE.findall(line))
            if line.startswith("RUN_BEGIN ") and pairs.get("label") in cases:
                current = pairs["label"]
            elif line.startswith("METRIC ") and current:
                try:
                    row = {"label": current}
                    row.update({key: float(pairs[key]) for key in METRIC_FIELDS})
                    cases[current]["metrics"].append(row)  # type: ignore[union-attr]
                except (KeyError, ValueError):
                    continue
            elif line.startswith("SUMMARY ") and current:
                cases[current]["vision"] = pairs
            elif line.startswith("SAFETY_SUMMARY ") and current:
                cases[current]["safety"] = pairs
            elif line.startswith("AUDIO_SUMMARY ") and current:
                cases[current]["audio"] = pairs
            elif line.startswith("MEDIA_SUMMARY ") and current:
                cases[current]["media"] = pairs
            elif line.startswith("RUN_END ") and pairs.get("label") in cases:
                label = pairs["label"]
                try:
                    cases[label]["exit"] = int(pairs.get("exit", "255"))
                except ValueError:
                    pass
                current = ""
            elif line.startswith("COMMAND_FILE_BEGIN "):
                in_command_file = True
            elif line.startswith("AUDIO_FILE_SUMMARY ") and not in_command_file:
                result["file_cases"].append(pairs)  # type: ignore[union-attr]
            elif line.startswith("PHASE7_SCENARIO_SUMMARY "):
                result["scenario"] = pairs
            elif line.startswith("SCENARIO_END "):
                result["scenario_exit"] = int(pairs.get("exit", "255"))
            elif line.startswith("PHASE7_COMMAND_FILE_SUMMARY "):
                result["command_file"] = pairs
            elif line.startswith("COMMAND_FILE_END "):
                result["command_file_exit"] = int(pairs.get("exit", "255"))
                in_command_file = False
            elif line.startswith("FILE_PROBE ") and pairs.get("label") == "FINAL":
                result["file_probe"] = pairs
            elif line.startswith("RTP_PROBE_SUMMARY "):
                result["rtp_probe"] = pairs
            elif line.startswith("PROFILE_RESTORE "):
                result["profile_restore_exit"] = int(pairs.get("exit", "255"))
    return result


def numeric_fragments(text: str) -> List[float]:
    return [float(value) for value in re.findall(r"-?\d+(?:\.\d+)?", text)]


def parse_telemetry(path: str) -> Dict[str, Dict[str, float]]:
    grouped: Dict[str, Dict[str, List[float]]] = {
        label: {"cpu": [], "cpu_freq": [], "npu_load": [], "npu_freq": [],
                "ddr_freq": [], "rss": [], "temperature": []} for label in LABELS
    }
    try:
        with open(path, "r", encoding="utf-8") as stream:
            for row in csv.DictReader(stream):
                label = row.get("label", "")
                if label not in grouped:
                    continue
                mappings = (("cpu_total_pct", "cpu"), ("npu_freq_hz", "npu_freq"),
                            ("ddr_freq_hz", "ddr_freq"), ("rss_kb", "rss"),
                            ("temperature_milli_c", "temperature"))
                for source, target in mappings:
                    try:
                        value = float(row.get(source, ""))
                        if value >= 0:
                            grouped[label][target].append(value)
                    except ValueError:
                        pass
                grouped[label]["cpu_freq"].extend(
                    value for value in numeric_fragments(row.get("cpu_freq_khz", ""))
                    if value >= 0)
                grouped[label]["npu_load"].extend(
                    value for value in numeric_fragments(row.get("npu_load", ""))
                    if 0 <= value <= 100)
    except OSError:
        pass
    output: Dict[str, Dict[str, float]] = {}
    for label, values in grouped.items():
        output[label] = {
            key + "_mean": sum(items) / len(items) if items else math.nan
            for key, items in values.items()
        }
        output[label]["rss_max"] = max(values["rss"]) if values["rss"] else math.nan
        output[label]["temperature_max"] = (
            max(values["temperature"]) / 1000.0 if values["temperature"] else math.nan)
        output[label]["rows"] = float(len(values["cpu"]))
    return output


def main() -> int:
    parser = argparse.ArgumentParser(description="汇总 Phase9 Final Integration 验证")
    parser.add_argument("--raw", required=True)
    parser.add_argument("--telemetry", required=True)
    parser.add_argument("--csv", required=True)
    parser.add_argument("--summary", required=True)
    args = parser.parse_args()

    parsed = parse_raw(args.raw)
    cases: Dict[str, Dict[str, object]] = parsed["cases"]  # type: ignore[assignment]
    telemetry = parse_telemetry(args.telemetry)
    all_metrics: List[Dict[str, object]] = []
    core_reasons: List[str] = []
    lines = ["Phase 9 Final Integration Summary", ""]
    e2e_p95: Dict[str, float] = {}

    for label in LABELS:
        case = cases[label]
        metrics: List[Dict[str, object]] = case["metrics"]  # type: ignore[assignment]
        vision: Dict[str, str] = case["vision"]  # type: ignore[assignment]
        all_metrics.extend(metrics)
        values = {field: percentile([float(row[field]) for row in metrics], 0.95)
                  for field in METRIC_FIELDS}
        e2e_p95[label] = values["end_to_end_ms"]
        if case["exit"] != 0 or not metrics or vision.get("workers_drained") != "1" or \
                number(vision, "inference_failures", 1) != 0 or \
                number(vision, "preprocess_failures", 1) != 0:
            core_reasons.append(f"{label} 视觉链路退出/指标/排空/错误检查失败")
        system = telemetry[label]
        lines.append(
            f"{label}: exit={case['exit']} samples={len(metrics)} "
            f"preprocess_p95_ms={values['preprocess_ms']:.3f} "
            f"inference_p95_ms={values['inference_ms']:.3f} "
            f"e2e_p95_ms={values['end_to_end_ms']:.3f} "
            f"frame_age_p95_ms={values['frame_age_ms']:.3f} "
            f"queue_p95_ms={values['queue_wait_ms']:.3f} "
            f"cpu_mean_pct={system['cpu_mean']:.3f} "
            f"cpu_freq_mean_khz={system['cpu_freq_mean']:.0f} "
            f"npu_load_mean_pct={system['npu_load_mean']:.3f} "
            f"npu_freq_mean_hz={system['npu_freq_mean']:.0f} "
            f"ddr_freq_mean_hz={system['ddr_freq_mean']:.0f} "
            f"rss_max_kb={system['rss_max']:.0f} temperature_max_c={system['temperature_max']:.3f}")

    perf_gain = math.nan
    coexistence_regression = math.nan
    perf_pass = False
    if not math.isnan(e2e_p95["BASELINE"]) and e2e_p95["BASELINE"] > 0 and \
            not math.isnan(e2e_p95["CURRENT"]):
        perf_gain = (e2e_p95["BASELINE"] - e2e_p95["CURRENT"]) / \
                    e2e_p95["BASELINE"] * 100.0
        perf_pass = perf_gain > 0.0
    if not math.isnan(e2e_p95["CURRENT"]) and e2e_p95["CURRENT"] > 0 and \
            not math.isnan(e2e_p95["FINAL"]):
        coexistence_regression = (e2e_p95["FINAL"] - e2e_p95["CURRENT"]) / \
                                 e2e_p95["CURRENT"] * 100.0
        if coexistence_regression > 15.0:
            core_reasons.append("FINAL 相对 CURRENT 的 Vision E2E P95 回退超过 15%")
    lines.append(f"current_vs_baseline_e2e_p95_gain_pct={perf_gain:.3f}")
    lines.append(f"final_vs_current_e2e_p95_regression_pct={coexistence_regression:.3f}")

    final_case = cases["FINAL"]
    safety: Dict[str, str] = final_case["safety"]  # type: ignore[assignment]
    audio: Dict[str, str] = final_case["audio"]  # type: ignore[assignment]
    media: Dict[str, str] = final_case["media"]  # type: ignore[assignment]
    if number(safety, "frames", 0) <= 0 or number(safety, "evaluation_failures", 1) != 0:
        core_reasons.append("FINAL SafetyEventEngine 未持续运行或存在评估失败")
    core_pass = not core_reasons

    scenario: Dict[str, str] = parsed["scenario"]  # type: ignore[assignment]
    command: Dict[str, str] = parsed["command_file"]  # type: ignore[assignment]
    file_cases: List[Dict[str, str]] = parsed["file_cases"]  # type: ignore[assignment]
    matched = sum(1 for item in file_cases if item.get("matched") == "1")
    multimodal_pass = (
        parsed["scenario_exit"] == 0 and scenario.get("pass") == "1" and
        parsed["command_file_exit"] == 0 and command.get("pass") == "1" and
        len(file_cases) >= 3 and matched * 2 > len(file_cases) and
        number(audio, "captured_samples", 0) > 0 and number(audio, "nonzero_samples", 0) > 0 and
        number(audio, "capture_errors", 1) == 0 and number(audio, "playback_errors", 1) == 0 and
        number(audio, "half_duplex_suppressed_frames", 0) > 0 and
        number(audio, "self_asr_false_triggers", 1) == 0)

    file_probe: Dict[str, str] = parsed["file_probe"]  # type: ignore[assignment]
    rtp_probe: Dict[str, str] = parsed["rtp_probe"]  # type: ignore[assignment]
    media_pass = (
        number(media, "enabled", 0) == 1 and number(media, "encoded", 0) > 0 and
        number(media, "encode_failures", 1) == 0 and number(media, "file_failures", 1) == 0 and
        number(media, "stream_failures", 1) == 0 and number(media, "copy_failures", 1) == 0 and
        0 <= number(media, "queue_high_watermark", 99) <= 4 and
        number(file_probe, "exit", 1) == 0 and number(file_probe, "bytes", 0) > 0 and
        number(rtp_probe, "pass", 0) == 1 and number(rtp_probe, "malformed", 1) == 0)
    restore_pass = parsed["profile_restore_exit"] == 0
    final_pass = core_pass and perf_pass and multimodal_pass and media_pass and restore_pass

    lines.extend([
        "",
        f"CORE_PASS={int(core_pass)}",
        f"PERF_PASS={int(perf_pass)}",
        f"MULTIMODAL_PASS={int(multimodal_pass)}",
        f"MEDIA_PASS={int(media_pass)}",
        f"PROFILE_RESTORE_PASS={int(restore_pass)}",
        f"FINAL_PASS={int(final_pass)}",
    ])
    for reason in core_reasons:
        lines.append(f"REASON={reason}")
    if not multimodal_pass:
        lines.append("REASON=用户问询、危险播报、MIC/ASR/TTS 或 half-duplex 证据不完整")
    if not media_pass:
        lines.append("REASON=MPP 文件、固定队列或 PC RTP 接收证据不完整")
    if not perf_pass:
        lines.append("REASON=CURRENT 相对 BASELINE 未形成正向 Vision E2E P95 收益")
    if not restore_pass:
        lines.append("REASON=balanced profile 未确认恢复到运行前状态")

    with open(args.csv, "w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=["label"] + list(METRIC_FIELDS))
        writer.writeheader()
        writer.writerows(all_metrics)
    with open(args.summary, "w", encoding="utf-8") as stream:
        stream.write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 0 if final_pass else 1


if __name__ == "__main__":
    raise SystemExit(main())
