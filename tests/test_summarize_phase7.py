#!/usr/bin/env python3
"""Phase7 汇总器契约：安全闭环、门控和视觉证据齐全时通过。"""

import csv
import pathlib
import subprocess
import sys
import tempfile
import unittest


class Phase7SummaryTest(unittest.TestCase):
    def test_accepts_complete_safety_audio_evidence(self) -> None:
        root_dir = pathlib.Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            raw = root / "raw.log"
            telemetry = root / "telemetry.csv"
            metrics = root / "metrics.csv"
            summary = root / "summary.txt"
            lines = [
                "PHASE7_SCENARIO_SUMMARY danger_events=1 suppressed_events=2 "
                "priority_preemptions=1 synthesized=2 command_accepted=1 pass=1",
                "AUDIO_PLAYBACK first_audio_ms=30 priority=100",
                "AUDIO_PLAYBACK first_audio_ms=80 priority=10",
                "PHASE7_COMMAND_FILE_SUMMARY asr_matched=1 route_handled=1 "
                "tts_accepted=1 synthesized=1 first_audio_ms=150 pass=1",
                "COMMAND_FILE_END command=describe_ahead exit=0",
            ]
            for index in range(20):
                lines.append(
                    f"METRIC frame_id={index} inference_ms=20 end_to_end_ms=30 frame_age_ms=10")
            for index in range(5):
                lines.append(
                    f"AUDIO_FILE_SUMMARY expected=c{index} matched={1 if index < 3 else 0}")
            lines.extend([
                "AUDIO_SUMMARY captured_samples=240000 nonzero_samples=200000 "
                "capture_errors=0 playback_errors=0 half_duplex_suppressed_frames=20 "
                "self_asr_false_triggers=0",
                "SAFETY_SUMMARY frames=300 invalid_detections=0 event_candidates=2 "
                "events_emitted=1 events_suppressed=1 safety_engine_ms=0.1 "
                "final_level=NORMAL scene_generation=300",
                "SUMMARY inference_failures=0 preprocess_failures=0 workers_drained=1",
                "SCENARIO_END exit=0",
                "RUN_END label=PHASE7 exit=0",
            ])
            raw.write_text("\n".join(lines) + "\n", encoding="utf-8")
            with telemetry.open("w", newline="", encoding="utf-8") as stream:
                writer = csv.writer(stream)
                writer.writerow(["label", "temperature_milli_c"])
                writer.writerow(["PHASE7", "50000"])
            result = subprocess.run(
                [sys.executable, str(root_dir / "tools/summarize_phase7.py"),
                 "--raw", str(raw), "--telemetry", str(telemetry),
                 "--csv", str(metrics), "--summary", str(summary)],
                check=False, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            text = summary.read_text(encoding="utf-8")
            self.assertIn("danger_events=1 suppressed_events=2 priority_preemptions=1", text)
            self.assertIn("self_asr_false_triggers=0", text)
            self.assertIn("command_file_pass=1 command_file_exit=0", text)
            self.assertIn("RESULT=PASS", text)


if __name__ == "__main__":
    unittest.main()
