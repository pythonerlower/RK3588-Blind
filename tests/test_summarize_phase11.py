#!/usr/bin/env python3
"""Phase11 汇总器必须区分功能完成门与 15% 性能告警。"""

import pathlib
import subprocess
import sys
import tempfile
import unittest


class Phase11SummaryTest(unittest.TestCase):
    def test_accepts_complete_multi_camera_evidence(self) -> None:
        root_dir = pathlib.Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            raw = root / "raw.log"
            telemetry = root / "telemetry.csv"
            metrics = root / "metrics.csv"
            sync_csv = root / "sync.csv"
            events = root / "events.log"
            summary = root / "summary.txt"
            lines = [
                "PHASE11_SCENARIO_SUMMARY front_only=1 near_only=1 fused=1 "
                "duplicate_suppressed=1 query_front=1 query_near=1 query_surroundings=1 pass=1",
                "SCENARIO_END exit=0",
            ]
            for label, front_e2e in (("SINGLE_FINAL", 60), ("DUAL_CAPTURE", 62),
                                     ("DUAL_AI_FUSION", 66), ("FALLBACK", 61)):
                lines.append(f"RUN_BEGIN label={label}")
                for index in range(20):
                    lines.append(
                        f"METRIC frame_id={index} camera_role=FRONT host_pts_ns={index + 1} "
                        f"preprocess_ms=1 queue_wait_ms=1 inference_ms=25 "
                        f"end_to_end_ms={front_e2e} frame_age_ms=28")
                if label == "DUAL_AI_FUSION":
                    for index in range(5):
                        lines.append(
                            f"METRIC frame_id={index} camera_role=NEAR host_pts_ns={index + 1} "
                            "preprocess_ms=2 queue_wait_ms=2 inference_ms=25 "
                            "end_to_end_ms=70 frame_age_ms=35")
                lines.append("SUMMARY inference_failures=0 preprocess_failures=0 workers_drained=1")
                if label == "DUAL_CAPTURE":
                    lines.append("CAMERA_SUMMARY front_captured=20 near_captured=8 "
                                 "front_processed=20 near_processed=0 front_capture_failures=0 "
                                 "near_capture_failures=0")
                elif label == "DUAL_AI_FUSION":
                    lines.append("CAMERA_SUMMARY front_processed=20 near_processed=5 "
                                 "scheduler_front_starvation=0 scheduler_near_starvation=0")
                    lines.append("SYNC_SUMMARY matched=8 pair_delta_p95_ms=30")
                elif label == "FALLBACK":
                    lines.append("CAMERA_SUMMARY front_processed=20 near_processed=0 "
                                 "near_capture_failures=5")
                lines.append(f"RUN_END label={label} exit=0")
            raw.write_text("\n".join(lines) + "\n", encoding="utf-8")
            telemetry.write_text(
                "label,cpu_total_pct,npu_load,rss_kb,temperature_milli_c\n" +
                "\n".join(f"{label},10,20%;0%;0%,90000,50000" for label in
                            ("SINGLE_FINAL", "DUAL_CAPTURE", "DUAL_AI_FUSION", "FALLBACK")) +
                "\n", encoding="utf-8")
            result = subprocess.run(
                [sys.executable, str(root_dir / "tools/summarize_phase11.py"),
                 "--raw", str(raw), "--telemetry", str(telemetry),
                 "--csv", str(metrics), "--sync-csv", str(sync_csv),
                 "--events", str(events), "--summary", str(summary)],
                check=False, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            text = summary.read_text(encoding="utf-8")
            self.assertIn("PHASE11_PASS=1", text)
            self.assertIn("PERF_PASS=1", text)
            self.assertTrue(sync_csv.exists())
            self.assertIn("PHASE11_SCENARIO_SUMMARY", events.read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
