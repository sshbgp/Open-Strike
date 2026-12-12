#!/usr/bin/env python3
"""Compare two Open-Strike renderer benchmark reports (schema 1 or 2).

Usage:
  python tools/dev/render_bench_compare.py baseline.json current.json
  python tools/dev/render_bench_compare.py old.json new.json --threshold 3

Timing and memory metrics are lower-is-better, so a current value more than `threshold`
percent above the baseline is reported as a regression and exits 1. FPS is higher-is-better.
Metadata that changes the workload (GPU, resolution, MSAA, shadow size, hero layers) is printed
as a warning so a comparison between unequal runs is never presented as a like-for-like result.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

# Dotted paths in the report. `passes.<name>.avg_ms` / `p99_ms` are handled separately.
LOWER_IS_BETTER = (
    "frame_avg_ms",
    "frame_p99_ms",
    "cpu_avg_ms",
    "cpu_p99_ms",
    "gpu_avg_ms",
    "gpu_p99_ms",
    "texture_bytes",
    "mesh_bytes",
)
HIGHER_IS_BETTER = ("fps_avg", "fps_1pct_low")
# Changing these means the two runs did not render the same workload.
WORKLOAD_META = (
    "schema",
    "timing_window",
    "gpu_sample_policy",
    "map",
    "warmup_frames",
    "frames",
    "gpu",
    "width",
    "height",
    "msaa",
    "shadow_size",
    "material_layers",
    "hero_layers",
    "hero_enabled",
    "render_scale",
    "preset",
)


def load(path: Path) -> dict:
    try:
        with path.open(encoding="utf-8") as stream:
            document = json.load(stream)
    except (OSError, json.JSONDecodeError) as error:
        raise SystemExit(f"{path}: {error}") from error
    if not isinstance(document, dict):
        raise SystemExit(f"{path}: expected a JSON object")
    if document.get("schema") not in (1, 2):
        raise SystemExit(f"{path}: unsupported schema {document.get('schema')!r}")
    return document


def value(document: dict, dotted: str):
    current = document
    for part in dotted.split("."):
        if not isinstance(current, dict) or part not in current:
            return None
        current = current[part]
    return current


def metric(path: str, lower_is_better: bool):
    return (path, lower_is_better)


def collect_metrics(baseline: dict) -> list[tuple[str, bool]]:
    metrics = [metric(name, True) for name in LOWER_IS_BETTER]
    metrics += [metric(name, False) for name in HIGHER_IS_BETTER]
    passes = baseline.get("passes", {})
    if isinstance(passes, dict):
        for name, values in passes.items():
            if isinstance(values, dict):
                for field in ("avg_ms", "p99_ms"):
                    if field in values:
                        metrics.append(metric(f"passes.{name}.{field}", True))
    return metrics


def format_value(raw) -> str:
    if raw is None:
        return "n/a"
    if isinstance(raw, float):
        return f"{raw:.3f}"
    if isinstance(raw, int) and abs(raw) >= 1024 * 1024:
        return f"{raw / (1024 * 1024):.1f} MiB"
    return str(raw)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("current", type=Path)
    parser.add_argument("--threshold", type=float, default=5.0,
                        help="percent change that counts as a regression (default 5)")
    parser.add_argument("--fail-on-warning", action="store_true",
                        help="exit 1 when the two runs used different workloads")
    args = parser.parse_args()

    baseline = load(args.baseline)
    current = load(args.current)

    warnings = 0
    print(f"baseline: {args.baseline}")
    print(f"current:  {args.current}")
    for field in WORKLOAD_META:
        old = baseline.get(field)
        new = current.get(field)
        if old != new:
            warnings += 1
            print(f"warning: workload differs: {field} {old!r} -> {new!r}")

    regressions = 0
    improvements = 0
    print(f"{'metric':<28} {'baseline':>12} {'current':>12} {'delta':>10}")
    for path, lower_is_better in collect_metrics(baseline):
        old = value(baseline, path)
        new = value(current, path)
        if not isinstance(old, (int, float)) or not isinstance(new, (int, float)):
            continue
        if old == 0:
            delta_text = "n/a"
            percent = 0.0 if new == 0 else float("inf")
        else:
            percent = (new - old) / abs(old) * 100.0
            delta_text = f"{percent:+.1f}%"
        worse = percent > args.threshold if lower_is_better else percent < -args.threshold
        better = percent < -args.threshold if lower_is_better else percent > args.threshold
        flag = "REGRESSION" if worse else "improved" if better else ""
        if worse:
            regressions += 1
        elif better:
            improvements += 1
        print(f"{path:<28} {format_value(old):>12} {format_value(new):>12} {delta_text:>10} {flag}")

    print()
    print(f"{regressions} regression(s), {improvements} improvement(s), "
          f"{warnings} workload warning(s) at a {args.threshold:g}% threshold")
    if regressions:
        return 1
    if warnings and args.fail_on_warning:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
