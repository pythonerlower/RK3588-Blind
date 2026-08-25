#!/usr/bin/env python3
"""汇总 Phase4 固定样例 SiLU/ReLU A/B、检测一致性和 RKNN 算子 profile。"""

import argparse
import csv
import math
import pathlib
import re
from collections import Counter, defaultdict
from typing import DefaultDict, Dict, List, Optional, Tuple


PAIR_RE = re.compile(r"([a-zA-Z0-9_]+)=([^\s]+)")
NPU_LOAD_RE = re.compile(r"Core([0-2]):\s*([0-9]+)%")
RKNN_PROFILE_ROW_RE = re.compile(
    r"^\s*(?P<ID>[0-9]+)\s+(?P<OpType>\S+)\s+(?P<DataType>\S+)\s+"
    r"(?P<Target>\S+)\s+(?P<InputShape>\S+)\s+(?P<OutputShape>\S+)\s+"
    r"(?P<DDRCycles>[0-9]+)\s+(?P<NPUCycles>[0-9]+)\s+"
    r"(?P<TotalCycles>[0-9]+)\s+(?P<TimeUs>[0-9]+)\s+"
    r"(?P<MacUsage>\S+)\s+(?P<WorkLoad>.+?)\s+"
    r"(?P<TaskNumber>[0-9]+)\s+(?P<LutNumber>[0-9]+)\s+"
    r"(?P<RWKb>\S+)\s+(?P<FullName>.+)$")
LABELS = ("SILU", "RELU")
ROAD_CLASSES = {"person", "bicycle", "motorcycle", "car", "bus", "truck", "traffic light"}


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


def parse_classes(text: str) -> Counter:
    result: Counter = Counter()
    if text == "none":
        return result
    for item in text.split(","):
        name, separator, count = item.rpartition(":")
        if not separator or not name:
            raise ValueError(f"非法 detection classes: {text}")
        result[name] = int(count)
    return result


def parse_raw(path: str) -> Tuple[
        DefaultDict[str, List[float]], DefaultDict[str, Dict[int, Counter]],
        Dict[str, int], Dict[str, int], Dict[str, Dict[str, str]]]:
    metrics: DefaultDict[str, List[float]] = defaultdict(list)
    detections: DefaultDict[str, Dict[int, Counter]] = defaultdict(dict)
    exits: Dict[str, int] = {}
    profile_exits: Dict[str, int] = {}
    summaries: Dict[str, Dict[str, str]] = {}
    label = "unknown"
    section = "none"
    with open(path, "r", encoding="utf-8", errors="replace") as stream:
        for raw_line in stream:
            line = raw_line.strip()
            if line.startswith("RUN_BEGIN "):
                label = dict(PAIR_RE.findall(line)).get("label", "unknown")
                section = "benchmark"
            elif line.startswith("RUN_END "):
                pairs = dict(PAIR_RE.findall(line))
                exits[pairs.get("label", label)] = int(pairs.get("exit", "255"))
                section = "none"
            elif line.startswith("PROFILE_BEGIN "):
                label = dict(PAIR_RE.findall(line)).get("label", "unknown")
                section = "profile"
            elif line.startswith("PROFILE_END "):
                pairs = dict(PAIR_RE.findall(line))
                profile_exits[pairs.get("label", label)] = int(pairs.get("exit", "255"))
                section = "none"
            elif section == "benchmark" and line.startswith("PROBE_METRIC "):
                pairs = dict(PAIR_RE.findall(line))
                metrics[label].append(float(pairs["inference_ms"]))
            elif section == "benchmark" and line.startswith("DETECTION "):
                pairs = dict(PAIR_RE.findall(line))
                detections[label][int(pairs["sample"])] = parse_classes(pairs["classes"])
            elif section == "benchmark" and line.startswith("MODEL_SUMMARY "):
                summaries[label] = dict(PAIR_RE.findall(line))
    return metrics, detections, exits, profile_exits, summaries


def parse_telemetry(path: str) -> Dict[str, List[float]]:
    loads: DefaultDict[str, List[float]] = defaultdict(list)
    try:
        with open(path, "r", encoding="utf-8") as stream:
            for row in csv.DictReader(stream):
                values = [float(value) for _, value in NPU_LOAD_RE.findall(
                    row.get("npu_load", ""))]
                if values:
                    loads[row["label"]].append(sum(values))
    except (OSError, KeyError, ValueError):
        return {}
    return dict(loads)


def _normalized_header(token: str) -> str:
    return re.sub(r"[^a-z0-9]", "", token.lower())


def parse_profile(path: str) -> Tuple[List[Dict[str, str]], List[str]]:
    """解析常见 RKNN 空白表格；未知 Runtime 格式仍保留原始证据并给出 WARN。"""
    profile_path = pathlib.Path(path)
    if not profile_path.is_file() or profile_path.stat().st_size == 0:
        return [], []
    lines = profile_path.read_text(encoding="utf-8", errors="replace").splitlines()
    # ELF2 Runtime 1.5.1 使用定宽表格，表头含 "DDR Cycles" 等多词列名，
    # 不能按普通 split 表头解析；先匹配已实机确认的逐行结构。
    runtime_rows = []
    for line in lines:
        match = RKNN_PROFILE_ROW_RE.match(line)
        if match:
            runtime_rows.append(match.groupdict())
    if runtime_rows:
        return runtime_rows, lines
    header_index: Optional[int] = None
    headers: List[str] = []
    for index, line in enumerate(lines):
        tokens = line.strip().split()
        normalized = [_normalized_header(token) for token in tokens]
        if any(token in {"optype", "operator", "operatorname"} for token in normalized) and \
           any("time" in token or "cycle" in token for token in normalized):
            header_index = index
            headers = tokens
            break
    if header_index is None:
        return [], lines

    rows: List[Dict[str, str]] = []
    for line in lines[header_index + 1:]:
        stripped = line.strip()
        if not stripped or set(stripped) <= {"-", "=", "+", "|"}:
            continue
        values = stripped.replace("|", " ").split()
        if len(values) < len(headers):
            continue
        # 最后一列常为带路径的算子名；合并尾部可兼容其中的额外空白。
        values = values[:len(headers) - 1] + [" ".join(values[len(headers) - 1:])]
        rows.append(dict(zip(headers, values)))
    return rows, lines


def detection_agreement(baseline: Dict[int, Counter], candidate: Dict[int, Counter]) -> Tuple[float, float, int]:
    shared_samples = sorted(set(baseline) & set(candidate))
    if not shared_samples:
        return math.nan, math.nan, 0
    jaccards: List[float] = []
    exact = 0
    for sample in shared_samples:
        left = baseline[sample]
        right = candidate[sample]
        union = sum((left | right).values())
        intersection = sum((left & right).values())
        jaccards.append(1.0 if union == 0 else intersection / union)
        if left == right:
            exact += 1
    return sum(jaccards) / len(jaccards), exact / len(shared_samples), len(shared_samples)


def profile_hot_lines(rows: List[Dict[str, str]], limit: int = 10) -> List[str]:
    if not rows:
        return []
    normalized_headers = {_normalized_header(key): key for key in rows[0]}
    op_key = next((value for key, value in normalized_headers.items()
                   if key in {"optype", "operator", "operatorname"}), None)
    time_key = next((value for key, value in normalized_headers.items()
                     if "nputime" in key or key in {"timeus", "time"}), None)
    if op_key is None:
        return []

    def numeric_time(row: Dict[str, str]) -> float:
        if time_key is None:
            return 0.0
        match = re.search(r"[-+]?[0-9]*\.?[0-9]+", row.get(time_key, ""))
        return float(match.group(0)) if match else 0.0

    ordered = sorted(rows, key=numeric_time, reverse=True)[:limit]
    return [f"{row.get(op_key, '?')} time={row.get(time_key, 'UNAVAILABLE')} raw={row}"
            for row in ordered]


def main() -> int:
    parser = argparse.ArgumentParser(description="汇总 Phase4 SiLU/ReLU A/B")
    parser.add_argument("--raw", required=True)
    parser.add_argument("--telemetry", required=True)
    parser.add_argument("--csv", required=True)
    parser.add_argument("--summary", required=True)
    parser.add_argument("--baseline-profile", required=True)
    parser.add_argument("--relu-profile", required=True)
    args = parser.parse_args()

    metrics, detections, exits, profile_exits, summaries = parse_raw(args.raw)
    loads = parse_telemetry(args.telemetry)
    baseline_profile, baseline_raw = parse_profile(args.baseline_profile)
    relu_profile, relu_raw = parse_profile(args.relu_profile)

    with open(args.csv, "w", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream)
        writer.writerow(["label", "sample_index", "inference_ms"])
        for label in LABELS:
            for index, value in enumerate(metrics.get(label, [])):
                writer.writerow([label, index, f"{value:.6f}"])

    aggregates: Dict[str, Dict[str, float]] = {}
    lines = ["Phase 4 Benchmark Summary", "", "comparison_scope=candidate-level performance comparison"]
    failures: List[str] = []
    warnings: List[str] = []
    for label in LABELS:
        values = metrics.get(label, [])
        summary = summaries.get(label, {})
        seconds = float(summary.get("benchmark_seconds", "0"))
        aggregates[label] = {
            "p50": percentile(values, 0.50),
            "p95": percentile(values, 0.95),
            "fps": len(values) / seconds if seconds > 0.0 else math.nan,
        }
        case_loads = loads.get(label, [])
        load_text = (f"mean={sum(case_loads) / len(case_loads):.1f}%/max={max(case_loads):.0f}%"
                     if case_loads else "UNVERIFIED")
        lines.append(
            f"[{label}] exit={exits.get(label, 255)} samples={len(values)} "
            f"inference_p50_ms={aggregates[label]['p50']:.3f} "
            f"inference_p95_ms={aggregates[label]['p95']:.3f} "
            f"processed_fps={aggregates[label]['fps']:.3f} npu_load={load_text}")
        if exits.get(label, 255) != 0 or not values:
            failures.append(f"{label} benchmark 失败或无指标")
        if int(summary.get("failures", "1")) != 0:
            failures.append(f"{label} 报告推理/后处理失败")
        if profile_exits.get(label, 255) != 0:
            failures.append(f"{label} operator profile 失败")
        if not case_loads:
            warnings.append(f"{label} NPU debugfs 负载 UNVERIFIED")

    agreement, exact_ratio, compared = detection_agreement(
        detections.get("SILU", {}), detections.get("RELU", {}))
    lines.extend(["", f"fixed_samples_compared={compared}",
                  f"class_multiset_jaccard={agreement:.3f}",
                  f"exact_class_count_ratio={exact_ratio:.3f}"])
    if compared < 20:
        failures.append("固定样例不足 20 帧或两模型样例编号不一致")

    baseline_road = set().union(*(set(value) & ROAD_CLASSES
                                 for value in detections.get("SILU", {}).values())) \
        if detections.get("SILU") else set()
    relu_road = set().union(*(set(value) & ROAD_CLASSES
                             for value in detections.get("RELU", {}).values())) \
        if detections.get("RELU") else set()
    lines.append(f"baseline_road_classes={','.join(sorted(baseline_road)) or 'none'}")
    lines.append(f"relu_road_classes={','.join(sorted(relu_road)) or 'none'}")

    profile_sets = (("SILU", baseline_profile, baseline_raw),
                    ("RELU", relu_profile, relu_raw))
    for label, rows, raw_lines in profile_sets:
        lines.extend(["", f"[{label}_TOP_HOT_OPS]"])
        hot_lines = profile_hot_lines(rows)
        if hot_lines:
            lines.extend(hot_lines)
            op_counts = Counter(row.get("OpType", "unknown") for row in rows)
            lines.append("op_counts=" + ",".join(
                f"{name}:{count}" for name, count in op_counts.most_common()))
            lines.append("mapping_efficiency=UNAVAILABLE_BY_RUNTIME_1_5_1")
        elif raw_lines:
            lines.append("UNPARSED: 官方 profile 已保存，但当前 Runtime 表格格式无法自动识别")
            warnings.append(f"{label} profile 格式未自动解析，Top Hot Ops UNVERIFIED")
        else:
            lines.append("MISSING")
            failures.append(f"{label} profile 文件缺失或为空")

    baseline_p50 = aggregates.get("SILU", {}).get("p50", math.nan)
    relu_p50 = aggregates.get("RELU", {}).get("p50", math.nan)
    speedup = ((baseline_p50 - relu_p50) / baseline_p50 * 100.0
               if baseline_p50 > 0.0 and math.isfinite(relu_p50) else math.nan)
    lines.extend(["", f"relu_p50_improvement_pct={speedup:.2f}"])
    # 固定样例不是完整 mAP；即使候选更快，也不自动替换生产模型。
    if math.isfinite(speedup) and speedup > 5.0:
        decision = "KEEP_RELU_AS_EXPERIMENT"
    else:
        decision = "KEEP_BASELINE"
    lines.append(f"DECISION={decision}")

    if failures:
        result = "FAIL"
        reasons = failures
    elif warnings:
        result = "WARN"
        reasons = warnings
    else:
        result = "PASS"
        reasons = ["固定样例 A/B、operator profile、错误路径与遥测均通过"]
    lines.append(f"RESULT={result}")
    lines.extend(f"REASON={reason}" for reason in reasons)

    text = "\n".join(lines) + "\n"
    pathlib.Path(args.summary).write_text(text, encoding="utf-8")
    print(text, end="")
    return 1 if result == "FAIL" else 0


if __name__ == "__main__":
    raise SystemExit(main())
