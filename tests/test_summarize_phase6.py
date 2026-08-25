#!/usr/bin/env python3
"""Phase6 汇总器契约：3/5 命令和完整音频/视觉证据应通过。"""

import csv
import pathlib
import subprocess
import sys
import tempfile
import unittest


class Phase6SummaryTest(unittest.TestCase):
    def test_accepts_majority_commands_and_nonblocking_audio(self) -> None:
        root_dir = pathlib.Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            raw = root / "raw.log"
            telemetry = root / "telemetry.csv"
            metrics = root / "metrics.csv"
            summary = root / "summary.txt"
            lines = []
            for index in range(20):
                lines.append(
                    f"METRIC frame_id={index} inference_ms=20 end_to_end_ms=30 frame_age_ms=10")
            for index in range(5):
                lines.append(
                    f"AUDIO_FILE_SUMMARY expected=c{index} matched={1 if index < 3 else 0} "
                    "vad_begins=1 vad_ends=1 asr_nonempty=1 drops=0 failures=0")
            lines.extend([
                "AUDIO_SUMMARY captured_samples=240000 nonzero_samples=200000 "
                "capture_overruns=0 capture_errors=0 pcm_drops=0 vad_begins=1 vad_ends=1 "
                "asr_nonempty=1 asr_failures=0 playback_synthesized=1 playback_errors=0 "
                "playback_underruns=0 first_audio_ms=10 asr_decode_ms=100 asr_rtf=0.1",
                "SUMMARY inference_failures=0 preprocess_failures=0 workers_drained=1",
                "RUN_END label=PHASE6 exit=0",
            ])
            raw.write_text("\n".join(lines) + "\n", encoding="utf-8")
            with telemetry.open("w", newline="", encoding="utf-8") as stream:
                writer = csv.writer(stream)
                writer.writerow(["label", "temperature_milli_c"])
                writer.writerow(["PHASE6", "50000"])
            result = subprocess.run(
                [sys.executable, str(root_dir / "tools/summarize_phase6.py"),
                 "--raw", str(raw), "--telemetry", str(telemetry),
                 "--csv", str(metrics), "--summary", str(summary)],
                check=False, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            text = summary.read_text(encoding="utf-8")
            self.assertIn("fixed_commands_matched=3 fixed_commands_total=5", text)
            self.assertIn("file_vad_complete=5/5", text)
            self.assertIn("RESULT=PASS", text)


if __name__ == "__main__":
    unittest.main()
