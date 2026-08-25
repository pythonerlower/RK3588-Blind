#!/usr/bin/env python3
"""Phase3 汇总器契约测试：core 映射、负载证据和默认 worker 选择。"""

import csv
import pathlib
import subprocess
import sys
import tempfile
import unittest


class Phase3SummaryTest(unittest.TestCase):
    def test_selects_fewer_workers_within_two_percent_of_best_throughput(self) -> None:
        project_root = pathlib.Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as temporary_directory:
            root = pathlib.Path(temporary_directory)
            raw = root / "raw.log"
            telemetry = root / "telemetry.csv"
            metrics = root / "metrics.csv"
            summary = root / "summary.txt"

            raw_lines = []
            for worker_count, processed in ((1, 10), (2, 20), (3, 20)):
                label = f"W{worker_count}"
                raw_lines.append(
                    f"RUN_BEGIN label={label} preprocess=rga queue=latest "
                    f"io=zero-copy workers={worker_count}")
                for core_id in range(worker_count):
                    raw_lines.append(
                        f"METRIC frame_id={core_id} worker_id={core_id} core_id={core_id} "
                        "capture_ms=1 preprocess_ms=1 input_copy_ms=1 "
                        "preprocess_submit_ms=2 copied_bytes=460800 queue_wait_ms=0.1 "
                        "inference_ms=20 postprocess_ms=1 end_to_end_ms=25 frame_age_ms=24 "
                        "detections=1 overwritten=0 queued=0")
                    raw_lines.append(
                        f"WORKER_SUMMARY worker_id={core_id} core_id={core_id} "
                        "core_mask_bound=1 tasks=5 pending=0 inference_avg_ms=20")
                raw_lines.append(
                    f"SUMMARY captured={processed} submitted={processed} processed={processed} "
                    "overwritten=0 fifo_dropped=0 inference_failures=0 "
                    "preprocess_failures=0 workers_drained=1 capture_runtime_ms=1000")
                raw_lines.append(f"RUN_END label={label} exit=0")
            raw.write_text("\n".join(raw_lines) + "\n", encoding="utf-8")

            with telemetry.open("w", newline="", encoding="utf-8") as stream:
                writer = csv.writer(stream)
                writer.writerow([
                    "label", "elapsed_s", "cpu_total_pct", "cpu_per_core_pct",
                    "cpu_freq_khz", "npu_load", "npu_freq_hz", "rss_kb",
                    "temperature_milli_c",
                ])
                for worker_count in (1, 2, 3):
                    loads = ", ".join(
                        f"Core{core}: 50%" for core in range(worker_count))
                    writer.writerow([
                        f"W{worker_count}", "0.5", "10", "", "", loads,
                        "1000000000", "100000", "50000",
                    ])

            result = subprocess.run(
                [sys.executable, str(project_root / "tools/summarize_phase3.py"),
                 "--raw", str(raw), "--telemetry", str(telemetry),
                 "--csv", str(metrics), "--summary", str(summary)],
                check=False, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            summary_text = summary.read_text(encoding="utf-8")
            self.assertIn("best_worker_count=2", summary_text)
            self.assertIn("RESULT=PASS", summary_text)


if __name__ == "__main__":
    unittest.main()
