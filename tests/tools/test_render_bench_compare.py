"""Exercise benchmark comparison exit status against mismatched capture metadata."""
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[2] / "tools/dev/render_bench_compare.py"


class BenchmarkComparisonTests(unittest.TestCase):
    def compare(self, before, after):
        with tempfile.TemporaryDirectory() as directory:
            baseline = Path(directory) / "baseline.json"
            current = Path(directory) / "current.json"
            baseline.write_text(json.dumps(before), encoding="utf-8")
            current.write_text(json.dumps(after), encoding="utf-8")
            return subprocess.run(
                [sys.executable, str(SCRIPT), str(baseline), str(current), "--fail-on-warning"],
                capture_output=True, text=True, check=False,
            )

    def test_equal_captures_pass(self):
        report = {"schema": 1, "frames": 1200, "timing_window": "full_run", "frame_avg_ms": 2.0}
        result = self.compare(report, report)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_capture_length_is_workload_not_performance(self):
        result = self.compare({"schema": 1, "frames": 600}, {"schema": 1, "frames": 1200})
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("workload differs: frames", result.stdout)
        self.assertIn("0 improvement(s)", result.stdout)

    def test_old_rolling_reports_and_other_scenes_fail_strict_comparison(self):
        for field, old, new in (("timing_window", None, "full_run"),
                                ("gpu_sample_policy", None, "fresh_only"),
                                ("map", "default", "de_small"),
                                ("warmup_frames", 0, 120)):
            with self.subTest(field=field):
                before = {"schema": 1}
                if old is not None:
                    before[field] = old
                result = self.compare(before, {"schema": 1, field: new})
                self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
                self.assertIn(f"workload differs: {field}", result.stdout)

    def test_schema_two_is_readable_but_not_mixed_silently(self):
        report = {"schema": 2, "frames": 1200, "timing_window": "full_run", "frame_avg_ms": 2.0}
        result = self.compare(report, report)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        result = self.compare(report, {"schema": 1, "frame_avg_ms": 2.0})
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("workload differs: schema 2 -> 1", result.stdout)

    def test_unknown_schema_is_rejected(self):
        result = self.compare({"schema": 1}, {"schema": 99})
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("unsupported schema", result.stderr)


if __name__ == "__main__":
    unittest.main()
