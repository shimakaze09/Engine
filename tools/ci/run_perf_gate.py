#!/usr/bin/env python3
"""Runs the benchmark programs and holds their figures to a baseline.

Every gated figure is a ratio: one size's time over another's, or a time over
that of a fixed piece of reference work timed beside it
(tests/benchmark/bench_harness.h). CI's runners differ in speed by half and
more, so a limit in milliseconds that lets the slowest of them pass cannot see
the engine get slower on the others.

The baseline has for each figure what it typically is on CI's benchmark lane
and the most it may be:

    "frame_bodies_growth": {"typical": 13.0, "allowed": 24.5}

The gate is red when a figure passes what is allowed. It also keeps itself
from going blind, which a gate of times with room to spare did for a year:

- what is allowed must be under twice the typical figure, so that code that
  takes twice as long always fails, and
- a figure under half of the typical one fails too, as a gain to record. Were
  the baseline left where it is, the next change could lose it all unseen.

A benchmark is run again, up to --attempts times, while one of its figures is
over its limit, and the least of each figure counts: another program on the
machine can only make one larger.

Usage:
  python tools/ci/run_perf_gate.py --build-dir build \\
      --baseline tests/benchmark/perf_baseline.json
"""

from __future__ import annotations

import argparse
import json
import math
import os
import subprocess
import sys
import tempfile
from pathlib import Path

# Every benchmark program and the figures it is held to. A program that is
# built and not named here would gate nothing, which tools/test_tool_gates.py
# refuses.
BENCHMARKS: dict[str, tuple[str, ...]] = {
    "engine_bench_ecs_perf": ("ecs_iterate_cost",),
    "engine_bench_physics_perf": (
        "physics_step_cost", "physics_dense_step_cost"),
    "engine_bench_instancing_batch": ("instancing_batch_cost",),
    # A cvar read through its handle over one by name: the path the frame's
    # hot loops use.
    "engine_bench_cvar_lookup": ("cvar_handle_read_ratio",),
    # A still scatter's frame at 1,000,000 instances over one at 10,000:
    # about 1 while a GPU instance set costs the same at any count.
    "engine_bench_scatter_frame": ("scatter_frame_ratio",),
    "engine_bench_frame": (
        "frame_meshes_growth", "frame_meshes_cost",
        "frame_hierarchy_growth", "frame_hierarchy_cost",
        "frame_bodies_growth", "frame_bodies_cost",
        "frame_characters_growth", "frame_characters_cost",
        "scene_save_growth", "scene_save_cost",
        "scene_load_growth", "scene_load_cost"),
}


def find_executable(build_dir: Path, name: str) -> Path:
    """The program called `name` nearest the top of `build_dir`."""
    candidates = [
        path for ext in ("", ".exe") for path in build_dir.rglob(name + ext)
        if path.is_file() and os.access(path, os.X_OK)]
    if not candidates:
        raise FileNotFoundError(f"{name} is not under {build_dir}")
    return min(candidates, key=lambda path: len(str(path)))


def run_benchmark(executable: Path) -> dict[str, float]:
    """One run's figures, by name; its own output goes to the log.

    It runs from the program's own folder, as ctest runs it: from there it
    finds the build's content with the cooked shaders, and from the
    repository it would find the source tree's, which has none.
    """
    with tempfile.TemporaryDirectory() as folder:
        out = Path(folder) / "figures.json"
        command = [str(executable), "--json-out", str(out)]
        print(f"Running: {' '.join(command)}", flush=True)
        code = subprocess.run(
            command, check=False, cwd=executable.parent).returncode
        if code != 0 or not out.is_file():
            raise RuntimeError(f"{executable.name} ended with code {code} "
                               f"and wrote {'its' if out.is_file() else 'no'} "
                               "figures")
        with out.open("r", encoding="utf-8") as file:
            return {name: float(value)
                    for name, value in json.load(file).items()}


def problem_of(name: str, value: float | None,
               baseline: dict[str, dict[str, float]]) -> str | None:
    """Why the figure fails the gate, or None."""
    if value is None:
        return "the benchmark did not report it"
    if not math.isfinite(value) or value <= 0.0:
        return f"it must be positive and finite, not {value}"
    if name not in baseline:
        return "the baseline has no entry for it"
    typical = float(baseline[name].get("typical", math.nan))
    allowed = float(baseline[name].get("allowed", math.nan))
    if not (math.isfinite(typical) and typical > 0.0 and
            typical < allowed < 2.0 * typical):
        return (f"its baseline allows {allowed} where {typical} is typical: "
                "the limit must lie between that and twice that, or code "
                "twice as slow passes")
    if value > allowed:
        return f"{value:.4f} is over the {allowed:.4f} allowed"
    if value < 0.5 * typical:
        return (f"{value:.4f} is under half of the typical {typical:.4f}: "
                "record the gain in the baseline, or it can be lost unseen")
    return None


def over_limit(figures: dict[str, float], names: tuple[str, ...],
               baseline: dict[str, dict[str, float]]) -> bool:
    """Whether another run could still bring one of `names` in."""
    return any(figures[name] > float(baseline.get(name, {}).get(
        "allowed", math.inf)) for name in names if name in figures)


def measure(executable: Path, names: tuple[str, ...],
            baseline: dict[str, dict[str, float]],
            attempts: int, runner=run_benchmark) -> dict[str, float]:
    """The least of each figure over at most `attempts` runs."""
    best: dict[str, float] = {}
    for _ in range(attempts):
        for name, value in runner(executable).items():
            best[name] = min(value, best.get(name, math.inf))
        if not over_limit(best, names, baseline):
            break
    return best


def measure_all(benchmarks: dict[str, tuple[str, ...]], build_dir: Path,
                baseline: dict[str, dict[str, float]], attempts: int,
                runner=run_benchmark) -> dict[str, float]:
    """Every program's figures. One that is not there or fails has none,
    which evaluate() refuses, and the others still run: their figures are
    what tells a slow machine from a broken benchmark."""
    figures: dict[str, float] = {}
    for program, names in benchmarks.items():
        try:
            figures.update(measure(find_executable(build_dir, program), names,
                                   baseline, attempts, runner))
        except (OSError, RuntimeError, ValueError) as error:
            print(f"FAIL: {error}")
    return figures


def evaluate(figures: dict[str, float], names: list[str],
             baseline: dict[str, dict[str, float]]) -> bool:
    """Prints each gated figure's verdict; True when all of them pass."""
    print("\nPerformance gate:")
    passed = True
    for name in names:
        problem = problem_of(name, figures.get(name), baseline)
        if problem is not None:
            print(f"- {name}: FAIL {problem}")
            passed = False
            continue
        print(f"- {name}: {figures[name]:.4f}, typically "
              f"{baseline[name]['typical']:.4f}, at most "
              f"{baseline[name]['allowed']:.4f}")
    for name in sorted(set(baseline) - set(names)):
        print(f"- {name}: FAIL the baseline has it and no benchmark does")
        passed = False
    return passed


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Run the benchmarks and compare them to the baseline")
    parser.add_argument("--build-dir", required=True, type=Path)
    parser.add_argument("--baseline", required=True, type=Path)
    parser.add_argument("--attempts", type=int, default=3,
                        help="most runs of one benchmark; the least counts")
    parser.add_argument("--json-out", type=Path,
                        help="where to write every figure measured")
    args = parser.parse_args()
    if args.attempts < 1:
        print(f"FAIL: --attempts must be at least 1, not {args.attempts}")
        return 1

    with args.baseline.open("r", encoding="utf-8") as file:
        baseline = json.load(file)
    figures = measure_all(
        BENCHMARKS, args.build_dir.resolve(), baseline, args.attempts)
    gated = [name for names in BENCHMARKS.values() for name in names]
    if args.json_out is not None:
        args.json_out.parent.mkdir(parents=True, exist_ok=True)
        args.json_out.write_text(
            json.dumps(figures, indent=2) + "\n", encoding="utf-8")

    if not evaluate(figures, gated, baseline):
        print("\nFAIL: the performance gate")
        return 1
    print("\nPASS: the performance gate")
    return 0


if __name__ == "__main__":
    sys.exit(main())
