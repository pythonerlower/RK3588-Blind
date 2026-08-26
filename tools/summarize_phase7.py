#!/usr/bin/env python3
"""汇总 Phase7 SafetyEvent、问询、Priority TTS 与 half-duplex 证据。"""

import argparse
import csv
import math
import re
from typing import Dict, List


PAIR_RE = re.compile(r"([a-zA-Z0-9_]+)=([^\s]+)")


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
    data: Dict[str, object] = {
        "metrics": [], "audio": {}, "vision": {}, "safety": {}, "scenario": {},
        "command_file": {},
        "file_cases": [], "runtime_exit": 255, "scenario_exit": 255,
        "danger_first_audio_ms": [], "normal_first_audio_ms": [],
        "command_file_exit": 255,
    }
    in_command_file = False
    with open(path, "r", encoding="utf-8", errors="replace") as stream:
        for raw_line in stream:
            line = raw_line.strip()
            pairs = dict(PAIR_RE.findall(line))
            if line.startswith("COMMAND_FILE_BEGIN "):
                in_command_file = True
            if line.startswith("METRIC "):
                try:
                    data["metrics"].append({  # type: ignore[union-attr]
                        "inference_ms": float(pairs["inference_ms"]),
                        "end_to_end_ms": float(pairs["end_to_end_ms"]),
                        "frame_age_ms": float(pairs["frame_age_ms"]),
                    })
                except (KeyError, ValueError):
                    continue
            elif line.startswith("AUDIO_SUMMARY "):
                data["audio"] = pairs
            elif line.startswith("SAFETY_SUMMARY "):
                data["safety"] = pairs
            elif line.startswith("SUMMARY "):
                data["vision"] = pairs
            elif line.startswith("PHASE7_SCENARIO_SUMMARY "):
                data["scenario"] = pairs
            elif line.startswith("PHASE7_COMMAND_FILE_SUMMARY "):
                data["command_file"] = pairs
            elif line.startswith("AUDIO_FILE_SUMMARY ") and not in_command_file:
                data["file_cases"].append(pairs)  # type: ignore[union-attr]
            elif line.startswith("AUDIO_PLAYBACK "):
                try:
                    latency = float(pairs["first_audio_ms"])
                    priority = int(pairs["priority"])
                    key = "danger_first_audio_ms" if priority >= 100 else "normal_first_audio_ms"
                    data[key].append(latency)  # type: ignore[union-attr]
                except (KeyError, ValueError):
                    continue
            elif line.startswith("COMMAND_FILE_END "):
                try:
                    data["command_file_exit"] = int(pairs.get("exit", "255"))
                except ValueError:
                    pass
                in_command_file = False
            elif line.startswith("RUN_END "):
                try:
                    data["runtime_exit"] = int(pairs.get("exit", "255"))
                except ValueError:
                    pass
            elif line.startswith("SCENARIO_END "):
                try:
                    data["scenario_exit"] = int(pairs.get("exit", "255"))
                except ValueError:
                    pass
    return data


def telemetry_rows(path: str) -> int:
    try:
        with open(path, "r", encoding="utf-8") as stream:
            return sum(1 for _ in csv.DictReader(stream))
    except OSError:
        return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="汇总 Phase7 多模态安全闭环验证")
    parser.add_argument("--raw", required=True)
    parser.add_argument("--telemetry", required=True)
    parser.add_argument("--csv", required=True)
    parser.add_argument("--summary", required=True)
    args = parser.parse_args()

    parsed = parse_raw(args.raw)
    metrics: List[Dict[str, float]] = parsed["metrics"]  # type: ignore[assignment]
    audio: Dict[str, str] = parsed["audio"]  # type: ignore[assignment]
    vision: Dict[str, str] = parsed["vision"]  # type: ignore[assignment]
    safety: Dict[str, str] = parsed["safety"]  # type: ignore[assignment]
    scenario: Dict[str, str] = parsed["scenario"]  # type: ignore[assignment]
    command_file: Dict[str, str] = parsed["command_file"]  # type: ignore[assignment]
    file_cases: List[Dict[str, str]] = parsed["file_cases"]  # type: ignore[assignment]
    matched = sum(1 for case in file_cases if case.get("matched") == "1")
    total_cases = len(file_cases)

    with open(args.csv, "w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(
            stream, fieldnames=["inference_ms", "end_to_end_ms", "frame_age_ms"])
        writer.writeheader()
        writer.writerows(metrics)

    failures: List[str] = []
    warnings: List[str] = []
    if parsed["scenario_exit"] != 0 or scenario.get("pass") != "1":
        failures.append("合成安全场景未完成 DANGER/去重/问询/Priority TTS 闭环")
    if number(scenario, "danger_events", 0) < 1 or \
            number(scenario, "suppressed_events", 0) < 1:
        failures.append("DANGER 触发或同事件去重证据缺失")
    if number(scenario, "priority_preemptions", 0) < 1:
        failures.append("DANGER 未抢占正在播放的普通语音")
    if number(scenario, "command_accepted", 0) != 1:
        failures.append("ASR CommandRouter 场景响应未进入 TTS")
    if parsed["command_file_exit"] != 0 or command_file.get("pass") != "1":
        failures.append("固定 WAV→ASR→CommandRouter→SceneState→TTS 问询闭环未完成")
    if parsed["runtime_exit"] != 0:
        failures.append("Phase7 视觉/音频集成程序退出码非 0")
    if not metrics:
        failures.append("没有视觉逐帧 METRIC")
    if vision.get("workers_drained") != "1" or \
            number(vision, "inference_failures", 1) != 0 or \
            number(vision, "preprocess_failures", 1) != 0:
        failures.append("视觉 worker 未排空或存在推理/预处理失败")
    if number(safety, "frames", 0) <= 0 or number(safety, "scene_generation", 0) <= 0:
        failures.append("真实视觉链路未持续更新 SceneState")
    if number(audio, "captured_samples", 0) <= 0 or number(audio, "nonzero_samples", 0) <= 0:
        failures.append("MIC 未采到非静音 PCM")
    if number(audio, "capture_errors", 1) != 0 or number(audio, "playback_errors", 1) != 0:
        failures.append("ALSA capture/playback 存在不可恢复错误")
    if number(audio, "playback_underruns", 0) > 0:
        warnings.append("本轮出现 playback underrun；已恢复但需复测是否存在可感知截断")
    if number(audio, "half_duplex_suppressed_frames", 0) <= 0:
        failures.append("TTS 播放期间未观察到 half-duplex ASR 门控")
    if number(audio, "self_asr_false_triggers", 1) != 0:
        failures.append("观察到 TTS 自播触发 ASR callback")
    if total_cases < 3 or matched * 2 <= total_cases:
        failures.append(f"固定命令仅 {matched}/{total_cases} 正确，未达到大部分")
    danger_latencies: List[float] = parsed["danger_first_audio_ms"]  # type: ignore[assignment]
    if not danger_latencies:
        failures.append("缺少 DANGER detection→first-audio 延迟证据")

    infer_p95 = percentile([row["inference_ms"] for row in metrics], 0.95)
    e2e_p95 = percentile([row["end_to_end_ms"] for row in metrics], 0.95)
    age_p95 = percentile([row["frame_age_ms"] for row in metrics], 0.95)
    danger_p95 = percentile(danger_latencies, 0.95)
    normal_latencies: List[float] = parsed["normal_first_audio_ms"]  # type: ignore[assignment]
    normal_p95 = percentile(normal_latencies, 0.95)
    if not math.isnan(e2e_p95) and e2e_p95 > 70.0:
        warnings.append("Vision E2E P95 高于 Phase6 基线约 15%，需要复测现场负载")
    telemetry_count = telemetry_rows(args.telemetry)
    if telemetry_count == 0:
        warnings.append("系统遥测 UNVERIFIED")

    lines = [
        "Phase 7 Safety/Audio Integration Summary", "",
        f"scenario_exit={parsed['scenario_exit']} runtime_exit={parsed['runtime_exit']}",
        f"danger_events={int(number(scenario, 'danger_events', 0))} "
        f"suppressed_events={int(number(scenario, 'suppressed_events', 0))} "
        f"priority_preemptions={int(number(scenario, 'priority_preemptions', 0))} "
        f"command_accepted={int(number(scenario, 'command_accepted', 0))}",
        f"danger_first_audio_p95_ms={danger_p95:.3f} "
        f"normal_first_audio_p95_ms={normal_p95:.3f}",
        f"vision_samples={len(metrics)} inference_p95_ms={infer_p95:.3f} "
        f"e2e_p95_ms={e2e_p95:.3f} frame_age_p95_ms={age_p95:.3f}",
        f"safety_frames={int(number(safety, 'frames', 0))} "
        f"safety_engine_last_ms={number(safety, 'safety_engine_ms', 0):.3f} "
        f"scene_generation={int(number(safety, 'scene_generation', 0))}",
        f"half_duplex_suppressed_frames="
        f"{int(number(audio, 'half_duplex_suppressed_frames', 0))} "
        f"self_asr_false_triggers={int(number(audio, 'self_asr_false_triggers', 0))}",
        f"command_file_pass={int(number(command_file, 'pass', 0))} "
        f"command_file_exit={int(parsed['command_file_exit'])} "
        f"command_first_audio_ms={number(command_file, 'first_audio_ms', 0):.3f}",
        f"fixed_commands_matched={matched} fixed_commands_total={total_cases}",
        f"telemetry_rows={telemetry_count}", "",
    ]
    if failures:
        status = "FAIL"
        reasons = failures
    elif warnings:
        status = "WARN"
        reasons = warnings
    else:
        status = "PASS"
        reasons = ["SafetyEvent/SceneState/问询/Priority TTS/half-duplex 与视觉并发均满足功能门"]
    lines.append(f"RESULT={status}")
    lines.extend(f"REASON={reason}" for reason in reasons)
    with open(args.summary, "w", encoding="utf-8") as stream:
        stream.write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 1 if status == "FAIL" else 0


if __name__ == "__main__":
    raise SystemExit(main())
