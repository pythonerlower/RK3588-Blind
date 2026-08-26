#!/usr/bin/env python3
"""Phase8 汇总器契约：三组运行、文件和固定队列证据齐全时通过。"""

import csv
import pathlib
import subprocess
import sys
import tempfile
import unittest


class Phase8SummaryTest(unittest.TestCase):
    def test_accepts_complete_media_evidence(self) -> None:
        root_dir = pathlib.Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            raw = root / "raw.log"
            telemetry = root / "telemetry.csv"
            metrics = root / "metrics.csv"
            summary = root / "summary.txt"
            lines = []
            for label in ("VISION", "RECORD", "RECORD_STREAM"):
                lines.append(f"RUN_BEGIN label={label}")
                for index in range(20):
                    lines.append(
                        f"METRIC frame_id={index} inference_ms=25 "
                        f"end_to_end_ms={60 if label == 'VISION' else 62} frame_age_ms=28")
                lines.append("SUMMARY inference_failures=0 preprocess_failures=0 workers_drained=1")
                enabled = 0 if label == "VISION" else 1
                encoded = 0 if label == "VISION" else 20
                lines.append(
                    f"MEDIA_SUMMARY enabled={enabled} submitted={encoded} dropped=0 "
                    f"encoded={encoded} encoded_bytes={encoded * 1000} encode_failures=0 "
                    "file_failures=0 stream_failures=0 copy_failures=0 "
                    f"queue_high_watermark={0 if label == 'VISION' else 1} "
                    f"encode_fps={0 if label == 'VISION' else 30} bitrate_bps=1500000")
                lines.append(f"RUN_END label={label} exit=0")
                if label != "VISION":
                    lines.append(f"FILE_PROBE label={label} exit=0 bytes=20000 stream=h264,640,480,30/1")
            raw.write_text("\n".join(lines) + "\n", encoding="utf-8")
            with telemetry.open("w", newline="", encoding="utf-8") as stream:
                writer = csv.writer(stream)
                writer.writerow(["label", "cpu_total_pct", "rss_kb"])
                for label in ("VISION", "RECORD", "RECORD_STREAM"):
                    writer.writerow([label, "5.0", "50000"])
            result = subprocess.run(
                [sys.executable, str(root_dir / "tools/summarize_phase8.py"),
                 "--raw", str(raw), "--telemetry", str(telemetry),
                 "--csv", str(metrics), "--summary", str(summary)],
                check=False, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            text = summary.read_text(encoding="utf-8")
            self.assertIn("RECORD_STREAM: exit=0", text)
            self.assertIn("RESULT=PASS", text)


if __name__ == "__main__":
    unittest.main()
