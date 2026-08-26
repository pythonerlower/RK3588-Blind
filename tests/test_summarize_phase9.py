#!/usr/bin/env python3
"""Phase9 汇总器必须同时验证核心、性能、多模态、媒体与恢复门。"""

import csv
import pathlib
import subprocess
import sys
import tempfile
import unittest


class Phase9SummaryTest(unittest.TestCase):
    def test_accepts_complete_final_evidence(self) -> None:
        root_dir = pathlib.Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            raw = root / "raw.log"
            telemetry = root / "telemetry.csv"
            metrics = root / "metrics.csv"
            summary = root / "summary.txt"
            lines = [
                "AUDIO_FILE_SUMMARY matched=1", "AUDIO_FILE_SUMMARY matched=1",
                "AUDIO_FILE_SUMMARY matched=1", "PHASE7_COMMAND_FILE_SUMMARY pass=1",
                "COMMAND_FILE_END exit=0", "PHASE7_SCENARIO_SUMMARY pass=1",
                "SCENARIO_END exit=0",
            ]
            for label, e2e in (("BASELINE", 80), ("CURRENT", 60), ("FINAL", 63)):
                lines.append(f"RUN_BEGIN label={label}")
                for index in range(20):
                    lines.append(
                        f"METRIC frame_id={index} preprocess_ms=1 queue_wait_ms=0.1 "
                        f"inference_ms=25 end_to_end_ms={e2e} frame_age_ms=28")
                lines.append("SUMMARY inference_failures=0 preprocess_failures=0 workers_drained=1")
                lines.append("SAFETY_SUMMARY frames=20 evaluation_failures=0")
                if label == "FINAL":
                    lines.append(
                        "AUDIO_SUMMARY captured_samples=16000 nonzero_samples=1000 "
                        "capture_errors=0 playback_errors=0 half_duplex_suppressed_frames=8 "
                        "self_asr_false_triggers=0")
                    lines.append(
                        "MEDIA_SUMMARY enabled=1 encoded=20 encode_failures=0 file_failures=0 "
                        "stream_failures=0 copy_failures=0 queue_high_watermark=1")
                lines.append(f"RUN_END label={label} exit=0")
            lines.extend([
                "FILE_PROBE label=FINAL exit=0 bytes=20000 stream=h264,640,480,30/1",
                "RTP_PROBE_SUMMARY packets=100 frames=40 malformed=0 sps=1 pps=1 idr=1 pass=1",
                "PROFILE_RESTORE exit=0",
            ])
            raw.write_text("\n".join(lines) + "\n", encoding="utf-8")
            with telemetry.open("w", newline="", encoding="utf-8") as stream:
                writer = csv.writer(stream)
                writer.writerow(["label", "cpu_total_pct", "cpu_freq_khz", "npu_load",
                                 "npu_freq_hz", "ddr_freq_hz", "rss_kb",
                                 "temperature_milli_c"])
                for label in ("BASELINE", "CURRENT", "FINAL"):
                    writer.writerow([label, 5, "1800000;2256000", "20%;30%;0%",
                                     1000000000, 2112000000, 90000, 52000])
            result = subprocess.run(
                [sys.executable, str(root_dir / "tools/summarize_phase9.py"),
                 "--raw", str(raw), "--telemetry", str(telemetry),
                 "--csv", str(metrics), "--summary", str(summary)],
                check=False, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            text = summary.read_text(encoding="utf-8")
            self.assertIn("CORE_PASS=1", text)
            self.assertIn("PERF_PASS=1", text)
            self.assertIn("MULTIMODAL_PASS=1", text)
            self.assertIn("MEDIA_PASS=1", text)
            self.assertIn("FINAL_PASS=1", text)


if __name__ == "__main__":
    unittest.main()
