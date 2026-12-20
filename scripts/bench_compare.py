#!/usr/bin/env python3
"""Compares frame-time measurements against the baseline or the hard targets.

The input files are the JSON written by `EGEngine --bench`:

    {
      "scene": "S2",
      "backend": "Diligent D3D11",
      "vsync": false,
      "frames": 1800,
      "warmupFrames": 60,
      "frameTimeMs": {"p50": 8.0, "p95": 9.1, "p99": 12.0, "max": 20.0},
      "framesOverDoubleMedian": 0,
      "drawCalls": 123
    }

Rules (from the integration plan, section 2.1), on the reference machine:
- p50 must not regress against the baseline,
- p95 <= baseline p95 * 1.10,
- p99 <= 16.6 ms,
- max after the first 60 frames <= 33 ms,
- zero frames slower than 2x the median.

Usage:
    python scripts/bench_compare.py --candidate results.json
    python scripts/bench_compare.py --baseline baseline.json --candidate results.json
    python scripts/bench_compare.py --self-test

Exit code 0 when every check passes, 1 otherwise (each failed check is
printed). Standard library only.
"""

from __future__ import annotations

import argparse
import json
import sys

LIMITS = {
    "p99": 16.6,
    "max": 33.0,
}
MAX_OVER_DOUBLE_MEDIAN = 0


def load_measurement(path: str) -> dict:
    with open(path, encoding="utf-8") as stream:
        data = json.load(stream)
    frame_time = data.get("frameTimeMs")
    if not isinstance(frame_time, dict):
        raise ValueError(f"{path}: missing the 'frameTimeMs' object")
    for key in ("p50", "p95", "p99", "max"):
        value = frame_time.get(key)
        if not isinstance(value, (int, float)):
            raise ValueError(f"{path}: 'frameTimeMs.{key}' is missing or not a number")
    over = data.get("framesOverDoubleMedian", 0)
    if not isinstance(over, int):
        raise ValueError(f"{path}: 'framesOverDoubleMedian' is not an integer")
    return data


def compare(baseline: dict | None, candidate: dict) -> list[tuple[str, bool, str]]:
    """Returns (name, passed, detail) for every rule."""
    checks: list[tuple[str, bool, str]] = []
    now = candidate["frameTimeMs"]
    if baseline is not None:
        before = baseline["frameTimeMs"]
        checks.append((
            "p50 no regression",
            now["p50"] <= before["p50"],
            f"p50 {now['p50']:.2f} ms vs baseline {before['p50']:.2f} ms",
        ))
        limit = before["p95"] * 1.10
        checks.append((
            "p95 <= baseline x 1.10",
            now["p95"] <= limit,
            f"p95 {now['p95']:.2f} ms vs limit {limit:.2f} ms",
        ))
    for key, limit in LIMITS.items():
        checks.append((
            f"{key} <= {limit:.1f} ms",
            now[key] <= limit,
            f"{key} {now[key]:.2f} ms",
        ))
    over = candidate.get("framesOverDoubleMedian", 0)
    checks.append((
        "no frame over 2x median",
        over <= MAX_OVER_DOUBLE_MEDIAN,
        f"{over} frame(s) over 2x median",
    ))
    return checks


def report(checks: list[tuple[str, bool, str]]) -> bool:
    passed = True
    for name, ok, detail in checks:
        passed = passed and ok
        print(f"[{'PASS' if ok else 'FAIL'}] {name}: {detail}")
    return passed


def self_test() -> int:
    baseline = {"frameTimeMs": {"p50": 8.0, "p95": 9.0, "p99": 12.0, "max": 20.0},
                "framesOverDoubleMedian": 0}
    good = {"frameTimeMs": {"p50": 7.9, "p95": 9.5, "p99": 13.0, "max": 25.0},
            "framesOverDoubleMedian": 0}
    bad = {"frameTimeMs": {"p50": 9.0, "p95": 10.0, "p99": 18.0, "max": 40.0},
           "framesOverDoubleMedian": 3}
    failures = 0
    checks = compare(baseline, good)
    if not report(checks):
        print("self-test: the good sample should pass")
        failures += 1
    checks = compare(baseline, bad)
    if report(checks):
        print("self-test: the bad sample should fail")
        failures += 1
    if failures == 0:
        print("self-test passed")
        return 0
    return 1


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--baseline", help="baseline measurement JSON")
    parser.add_argument("--candidate", help="measurement JSON to judge")
    parser.add_argument("--self-test", action="store_true",
                        help="run on synthetic data instead of files")
    arguments = parser.parse_args()
    if arguments.self_test:
        return self_test()
    if arguments.candidate is None:
        parser.error("--candidate is required (or use --self-test)")
    try:
        baseline = load_measurement(arguments.baseline) if arguments.baseline else None
        candidate = load_measurement(arguments.candidate)
    except (OSError, ValueError, json.JSONDecodeError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    return 0 if report(compare(baseline, candidate)) else 1


if __name__ == "__main__":
    sys.exit(main())
