#!/usr/bin/env python3
"""汇总 Phase6 音频服务、固定命令与视觉并发证据。"""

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


def parse_raw(path: str) -> Dict[str, object]:
    data: Dict[str, object] = {
        "metrics": [], "audio": {}, "vision": {}, "file_cases": [],
        "runtime_exit": 255, "asr_results": 0, "asr_decode_ms": [], "asr_rtf": [],
    }
    with open(path, "r", encoding="utf-8", errors="replace") as stream:
        for raw_line in stream:
            line = raw_line.strip()
            pairs = dict(PAIR_RE.findall(line))
            if line.startswith("METRIC "):
                try:
                    data["metrics"].append({
                        "inference_ms": float(pairs["inference_ms"]),
                        "end_to_end_ms": float(pairs["end_to_end_ms"]),
                        "frame_age_ms": float(pairs["frame_age_ms"]),
                    })
                except (KeyError, ValueError):
                    continue
            elif line.startswith("AUDIO_SUMMARY "):
                data["audio"] = pairs
            elif line.startswith("SUMMARY "):
                data["vision"] = pairs
            elif line.startswith("AUDIO_FILE_SUMMARY "):
                data["file_cases"].append(pairs)
            elif line.startswith("ASR_RESULT "):
                data["asr_results"] = int(data["asr_results"]) + 1
                try:
                    data["asr_decode_ms"].append(float(pairs["decode_ms"]))
                    data["asr_rtf"].append(float(pairs["rtf"]))
                except (KeyError, ValueError):
                    pass
            elif line.startswith("RUN_END "):
                try:
                    data["runtime_exit"] = int(pairs.get("exit", "255"))
                except ValueError:
                    data["runtime_exit"] = 255
    return data


def telemetry_rows(path: str) -> int:
    try:
        with open(path, "r", encoding="utf-8") as stream:
            return sum(1 for _ in csv.DictReader(stream))
    except OSError:
        return 0


def number(values: Dict[str, str], key: str, default: float = -1.0) -> float:
    try:
        return float(values.get(key, str(default)))
    except ValueError:
        return default


def main() -> int:
    parser = argparse.ArgumentParser(description="汇总 Phase6 音频/视觉并发验证")
    parser.add_argument("--raw", required=True)
    parser.add_argument("--telemetry", required=True)
    parser.add_argument("--csv", required=True)
    parser.add_argument("--summary", required=True)
    args = parser.parse_args()

    parsed = parse_raw(args.raw)
    metrics: List[Dict[str, float]] = parsed["metrics"]  # type: ignore[assignment]
    audio: Dict[str, str] = parsed["audio"]  # type: ignore[assignment]
    vision: Dict[str, str] = parsed["vision"]  # type: ignore[assignment]
    file_cases: List[Dict[str, str]] = parsed["file_cases"]  # type: ignore[assignment]
    matched = sum(1 for case in file_cases if case.get("matched") == "1")
    total_cases = len(file_cases)
    file_vad_complete = sum(
        1 for case in file_cases
        if number(case, "vad_begins", 0) >= 1 and number(case, "vad_ends", 0) >= 1)
    file_asr_nonempty = sum(
        1 for case in file_cases if number(case, "asr_nonempty", 0) >= 1)

    with open(args.csv, "w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream,
                                fieldnames=["inference_ms", "end_to_end_ms", "frame_age_ms"])
        writer.writeheader()
        writer.writerows(metrics)

    failures: List[str] = []
    warnings: List[str] = []
    if parsed["runtime_exit"] != 0:
        failures.append("Phase6 集成程序退出码非 0")
    if not metrics:
        failures.append("没有视觉逐帧 METRIC")
    if vision.get("workers_drained") != "1" or \
            number(vision, "inference_failures", 1) != 0 or \
            number(vision, "preprocess_failures", 1) != 0:
        failures.append("视觉 worker 未排空或存在推理/预处理失败")
    if number(audio, "captured_samples") <= 0 or number(audio, "nonzero_samples") <= 0:
        failures.append("MIC 未采到非静音 PCM")
    if number(audio, "capture_errors", 1) != 0:
        failures.append("ALSA capture 存在不可恢复错误")
    live_vad_complete = number(audio, "vad_begins", 0) >= 1 and \
        number(audio, "vad_ends", 0) >= 1
    if not live_vad_complete and file_vad_complete != total_cases:
        failures.append("现场或预置 WAV 均未提供完整 Silero VAD begin/end")
    if number(audio, "asr_failures", 1) != 0 or \
            (number(audio, "asr_nonempty", 0) < 1 and file_asr_nonempty != total_cases):
        failures.append("现场或预置 WAV 均未提供非空 SenseVoice 结果，或发生 ASR 失败")
    if number(audio, "playback_synthesized") < 1 or \
            number(audio, "playback_errors", 1) != 0:
        failures.append("persistent playback 未成功合成或发生写错误")
    if total_cases < 3 or matched * 2 <= total_cases:
        failures.append(f"固定命令仅 {matched}/{total_cases} 正确，未达到大部分")
    if number(audio, "capture_overruns", 0) > 0:
        warnings.append("本轮出现 capture overrun，需结合长稳测试判断是否持续")
    if number(audio, "playback_underruns", 0) > 0:
        warnings.append("本轮出现 playback underrun")
    if number(audio, "pcm_drops", 0) > 0:
        warnings.append("PCM 有界队列发生丢旧帧，实时性受保护但输入不连续")
    telemetry_count = telemetry_rows(args.telemetry)
    if telemetry_count == 0:
        warnings.append("系统遥测 UNVERIFIED")

    infer_p95 = percentile([row["inference_ms"] for row in metrics], 0.95)
    e2e_p95 = percentile([row["end_to_end_ms"] for row in metrics], 0.95)
    age_p95 = percentile([row["frame_age_ms"] for row in metrics], 0.95)
    asr_decode_p95 = percentile(parsed["asr_decode_ms"], 0.95)  # type: ignore[arg-type]
    asr_rtf_p95 = percentile(parsed["asr_rtf"], 0.95)  # type: ignore[arg-type]
    lines = [
        "Phase 6 Audio/Vision Integration Summary", "",
        f"runtime_exit={parsed['runtime_exit']}",
        f"vision_samples={len(metrics)} inference_p95_ms={infer_p95:.3f} "
        f"e2e_p95_ms={e2e_p95:.3f} frame_age_p95_ms={age_p95:.3f}",
        f"captured_samples={int(number(audio, 'captured_samples', 0))} "
        f"nonzero_samples={int(number(audio, 'nonzero_samples', 0))} "
        f"capture_overruns={int(number(audio, 'capture_overruns', 0))} "
        f"pcm_drops={int(number(audio, 'pcm_drops', 0))}",
        f"live_vad_begins={int(number(audio, 'vad_begins', 0))} "
        f"live_vad_ends={int(number(audio, 'vad_ends', 0))} "
        f"file_vad_complete={file_vad_complete}/{total_cases} "
        f"file_asr_nonempty={file_asr_nonempty}/{total_cases} "
        f"asr_decode_p95_ms={asr_decode_p95:.3f} asr_rtf_p95={asr_rtf_p95:.3f}",
        f"playback_synthesized={int(number(audio, 'playback_synthesized', 0))} "
        f"playback_underruns={int(number(audio, 'playback_underruns', 0))} "
        f"first_audio_ms={number(audio, 'first_audio_ms', 0):.3f}",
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
        reasons = ["MIC/VAD/ASR/TTS/视觉并发与固定命令均满足 Phase6 功能门"]
    lines.append(f"RESULT={status}")
    lines.extend(f"REASON={reason}" for reason in reasons)
    with open(args.summary, "w", encoding="utf-8") as stream:
        stream.write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 1 if status == "FAIL" else 0


if __name__ == "__main__":
    raise SystemExit(main())
