#!/usr/bin/env python3
"""Phase4 汇总器契约测试：固定样例、性能收益和保守模型决策。"""

import csv
import pathlib
import subprocess
import sys
import tempfile
import unittest


class Phase4SummaryTest(unittest.TestCase):
    def test_keeps_faster_relu_as_experiment_without_map_evidence(self) -> None:
        project_root = pathlib.Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as temporary_directory:
            root = pathlib.Path(temporary_directory)
            raw = root / "raw.log"
            telemetry = root / "telemetry.csv"
            metrics = root / "metrics.csv"
            summary = root / "summary.txt"
            baseline_profile = root / "baseline.txt"
            relu_profile = root / "relu.txt"

            lines = []
            for label, latency in (("SILU", 20.0), ("RELU", 10.0)):
                lines.append(f"RUN_BEGIN label={label} model=test fixed_input=test.avi")
                for sample in range(20):
                    lines.append(f"DETECTION sample={sample} total=2 classes=car:1,person:1")
                    lines.append(
                        f"PROBE_METRIC sample={sample} iteration={sample} inference_ms={latency}")
                lines.append(
                    "MODEL_SUMMARY fixed_frames=20 iterations=20 "
                    "benchmark_seconds=1.0 failures=0 collect_profile=0")
                lines.append(f"RUN_END label={label} exit=0")
                lines.append(f"PROFILE_BEGIN label={label} output=test")
                lines.append(f"PROFILE_END label={label} exit=0")
            raw.write_text("\n".join(lines) + "\n", encoding="utf-8")

            with telemetry.open("w", newline="", encoding="utf-8") as stream:
                writer = csv.writer(stream)
                writer.writerow(["label", "npu_load"])
                writer.writerow(["SILU", "Core0: 50%"])
                writer.writerow(["RELU", "Core0: 60%"])
            profile_text = (
                "ID OpType NPUTime(us) TimeRatio MacUsage Cycles MappingEfficiency Name\n"
                "0 Conv 100 50% 80% 1000 0.8 conv0\n"
                "1 Sigmoid 50 25% 0% 500 0.0 sigmoid0\n")
            baseline_profile.write_text(profile_text, encoding="utf-8")
            relu_profile.write_text(profile_text.replace("Sigmoid", "Relu"), encoding="utf-8")

            result = subprocess.run(
                [sys.executable, str(project_root / "tools/summarize_phase4.py"),
                 "--raw", str(raw), "--telemetry", str(telemetry),
                 "--csv", str(metrics), "--summary", str(summary),
                 "--baseline-profile", str(baseline_profile),
                 "--relu-profile", str(relu_profile)],
                check=False, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            summary_text = summary.read_text(encoding="utf-8")
            self.assertIn("class_multiset_jaccard=1.000", summary_text)
            self.assertIn("relu_p50_improvement_pct=50.00", summary_text)
            self.assertIn("DECISION=KEEP_RELU_AS_EXPERIMENT", summary_text)
            self.assertIn("RESULT=PASS", summary_text)


if __name__ == "__main__":
    unittest.main()
