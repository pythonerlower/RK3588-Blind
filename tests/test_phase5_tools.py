#!/usr/bin/env python3
"""Phase5 profile 回滚与汇总器的宿主机回归测试。"""

import csv
import os
import pathlib
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]


def write(path: pathlib.Path, value: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(value, encoding="utf-8")


class PerfProfileTests(unittest.TestCase):
    def test_benchmark_is_fully_restored_by_stock(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            for cpu, capacity in ((0, 422), (1, 422), (4, 1024), (5, 1024)):
                write(root / f"sys/devices/system/cpu/cpu{cpu}/cpu_capacity", str(capacity))
                write(root / f"sys/devices/system/cpu/cpu{cpu}/cpuidle/state1/latency", "220")
                write(root / f"sys/devices/system/cpu/cpu{cpu}/cpuidle/state1/disable", "0")
            for policy, cpus, maximum in ((0, "0 1", "1800000"), (4, "4 5", "2256000")):
                base = root / f"sys/devices/system/cpu/cpufreq/policy{policy}"
                write(base / "affected_cpus", cpus)
                write(base / "cpuinfo_min_freq", "408000")
                write(base / "cpuinfo_max_freq", maximum)
                write(base / "scaling_governor", "schedutil")
                write(base / "scaling_min_freq", "408000")
                write(base / "scaling_max_freq", maximum)
                write(base / "scaling_cur_freq", "408000")
            for device, name, frequencies, governor in (
                    ("fdab0000.npu", "fdab0000.npu", "300000000 1000000000", "rknpu_ondemand"),
                    ("dmc", "dmc", "528000000 2112000000", "dmc_ondemand")):
                base = root / f"sys/class/devfreq/{device}"
                write(base / "name", name)
                write(base / "available_frequencies", frequencies)
                write(base / "governor", governor)
                write(base / "min_freq", frequencies.split()[0])
                write(base / "max_freq", frequencies.split()[-1])
                write(base / "cur_freq", frequencies.split()[0])

            state = root / "run/state"
            env = {**os.environ, "RK3588_SYSFS_ROOT": str(root),
                   "RK3588_PROFILE_STATE": str(state)}
            subprocess.run([str(ROOT / "scripts/perf_profile.sh"), "benchmark"],
                           check=True, env=env, stdout=subprocess.PIPE, text=True)
            self.assertEqual("performance", (root / "sys/class/devfreq/dmc/governor").read_text())
            self.assertEqual("1", (root / "sys/devices/system/cpu/cpu4/cpuidle/state1/disable").read_text())
            subprocess.run([str(ROOT / "scripts/perf_profile.sh"), "stock"],
                           check=True, env=env, stdout=subprocess.PIPE, text=True)
            self.assertEqual("dmc_ondemand", (root / "sys/class/devfreq/dmc/governor").read_text())
            self.assertEqual("schedutil", (root / "sys/devices/system/cpu/cpufreq/policy4/scaling_governor").read_text())
            self.assertEqual("0", (root / "sys/devices/system/cpu/cpu4/cpuidle/state1/disable").read_text())
            self.assertFalse(state.exists())

    def test_stock_restore_preserves_performance_min_equals_max(self) -> None:
        # ELF2 小核的 stock 是 performance 且 min=max；恢复不应强制制造 408 MHz 中间态。
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            base = root / "sys/devices/system/cpu/cpufreq/policy0"
            write(root / "sys/devices/system/cpu/cpu0/cpu_capacity", "422")
            write(base / "affected_cpus", "0")
            write(base / "cpuinfo_min_freq", "408000")
            write(base / "cpuinfo_max_freq", "1800000")
            write(base / "scaling_governor", "performance")
            write(base / "scaling_min_freq", "1800000")
            write(base / "scaling_max_freq", "1800000")
            write(base / "scaling_cur_freq", "1800000")
            state = root / "run/state"
            env = {**os.environ, "RK3588_SYSFS_ROOT": str(root),
                   "RK3588_PROFILE_STATE": str(state)}
            applied = subprocess.run([str(ROOT / "scripts/perf_profile.sh"), "balanced"],
                                     check=False, env=env, text=True, capture_output=True)
            self.assertEqual(0, applied.returncode, applied.stdout + applied.stderr)
            subprocess.run([str(ROOT / "scripts/perf_profile.sh"), "stock"],
                           check=True, env=env, stdout=subprocess.PIPE, text=True)
            self.assertEqual("1800000", (base / "scaling_min_freq").read_text())


class SummarizerTests(unittest.TestCase):
    def test_valid_stock_and_balanced_report_pass(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            base = pathlib.Path(directory)
            raw = base / "raw.log"
            telemetry = base / "telemetry.csv"
            metrics = base / "metrics.csv"
            summary = base / "summary.txt"
            lines = []
            for label, inference, e2e in (("stock", 30.0, 36.0), ("balanced", 27.0, 32.0)):
                lines.extend([
                    f"PROFILE_END label={label} exit=0",
                    f"RUN_BEGIN label={label}",
                    f"METRIC frame_id=1 worker_id=0 core_id=0 cpu_id=-1 capture_ms=1 preprocess_ms=1 input_copy_ms=1 preprocess_submit_ms=2 copied_bytes=1 queue_wait_ms=1 inference_ms={inference} postprocess_ms=1 end_to_end_ms={e2e} frame_age_ms={e2e} detections=1 overwritten=0 queued=0",
                    "SUMMARY captured=1 submitted=1 processed=1 overwritten=0 fifo_dropped=0 inference_failures=0 preprocess_failures=0 workers_drained=1 capture_runtime_ms=1000",
                    f"RUN_END label={label} exit=0",
                ])
            lines.append("PROFILE_RESTORE exit=0")
            raw.write_text("\n".join(lines), encoding="utf-8")
            with telemetry.open("w", newline="", encoding="utf-8") as stream:
                writer = csv.DictWriter(stream, fieldnames=[
                    "label", "cpu_freq_khz", "npu_freq_hz", "ddr_freq_hz",
                    "temperature_milli_c", "context_switches", "cpu_migrations"])
                writer.writeheader()
                for label in ("stock", "balanced"):
                    writer.writerow({"label": label, "cpu_freq_khz": "408000;2256000",
                                     "npu_freq_hz": "1000000000", "ddr_freq_hz": "528000000",
                                     "temperature_milli_c": "50000", "context_switches": "1",
                                     "cpu_migrations": "0"})
            result = subprocess.run([
                "python3", str(ROOT / "tools/summarize_phase5.py"), "--raw", str(raw),
                "--telemetry", str(telemetry), "--csv", str(metrics), "--summary", str(summary),
                "--cases", "stock,balanced"], check=False, text=True, capture_output=True)
            self.assertEqual(0, result.returncode, result.stderr)
            report = summary.read_text(encoding="utf-8")
            self.assertIn("RESULT=PASS", report)
            self.assertIn("e2e_p95_improvement_pct=11.111", report)


if __name__ == "__main__":
    unittest.main()
