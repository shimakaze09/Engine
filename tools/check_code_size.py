#!/usr/bin/env python3
"""Hold engine code to small functions and small files (decision 0025).

CLAUDE.md's size rule: an engine function body stays within 60 lines,
takes at most 6 parameters, nests at most 4 levels and keeps a cognitive
complexity of at most 25; an engine source file stays within 1,000
lines. Functions are measured by clang-tidy's readability-function-size
and readability-function-cognitive-complexity checks, which read the
syntax tree rather than counting braces. Files are measured by lines.

Code that broke these limits when the gate arrived is recorded in
tools/code_size_baseline.json, and the baseline only shrinks:

- a violation the baseline does not hold is a finding (new code obeys
  the limits);
- a recorded violation that grew is a finding;
- a recorded violation that shrank or disappeared is a finding too, so
  the change that improves the code also tightens the baseline, which
  `--update-baseline` does. That option refuses to write while any new
  or grown violation remains, so it cannot record a regression.

A file clang-tidy cannot read is a finding by itself: nobody measured its
functions, and none of them has shrunk.

Violations are matched by file, function name and measure, never by line,
so moving code inside a file changes nothing. Lambdas are matched by file
alone: the largest current lambda is held to the largest recorded one,
and so on down.

Usage:
  python tools/check_code_size.py files [--update-baseline]
  python tools/check_code_size.py functions -p BUILD_DIR [--jobs N]
      [--clang-tidy EXE] [--update-baseline]
  python tools/check_code_size.py functions --from-output FILE
      (parses saved clang-tidy output; used by the gate's self-test)
"""

from __future__ import annotations

import argparse
import concurrent.futures
import json
import os
import pathlib
import re
import subprocess
import sys

ENGINE_DIRS = ("app", "audio", "content", "core", "editor", "math",
               "navigation", "physics", "player", "renderer", "runtime",
               "scripting")
SOURCE_SUFFIXES = {".cpp", ".h"}
MAX_FILE_LINES = 1000
LIMITS = {"lines": 60, "parameters": 6, "nesting": 4, "cognitive": 25}
BASELINE_NAME = "tools/code_size_baseline.json"

WARNING_RE = re.compile(
    r"^(?P<path>.+?):(?P<line>\d+):(?P<col>\d+): warning: "
    r"(?:function '(?P<name>[^']+)'|(?P<lambda>lambda)) "
    r"(?:has cognitive complexity of (?P<cognitive>\d+)|exceeds recommended)")
NOTE_RE = re.compile(
    r"^(?P<path>.+?):\d+:\d+: note: (?:(?P<lines>\d+) lines including"
    r"|(?P<parameters>\d+) parameters|nesting level (?P<nesting>\d+) starts)")


def relative_engine_path(root: pathlib.Path, path: str) -> str | None:
    """Returns `path` relative to the repository when it is an engine
    source, or None for third-party, generated, test and tool code."""
    try:
        rel = pathlib.Path(path).resolve().relative_to(root)
    except ValueError:
        return None
    if not rel.parts or rel.parts[0] not in ENGINE_DIRS:
        return None
    return rel.as_posix()


def engine_sources(root: pathlib.Path) -> list[pathlib.Path]:
    """Lists every C++ source and header under the engine directories."""
    found = []
    for directory in ENGINE_DIRS:
        base = root / directory
        if base.is_dir():
            found += [p for p in base.rglob("*")
                      if p.suffix in SOURCE_SUFFIXES and p.is_file()]
    return sorted(found)


def measure_files(root: pathlib.Path) -> dict:
    """Maps each engine source over the file limit to its line count."""
    over = {}
    for path in engine_sources(root):
        with path.open(encoding="utf-8", errors="replace") as handle:
            count = sum(1 for _ in handle)
        if count > MAX_FILE_LINES:
            over[path.relative_to(root).as_posix()] = count
    return over


def tidy_config() -> str:
    """The clang-tidy configuration holding exactly the size checks."""
    options = {
        "readability-function-size.LineThreshold": LIMITS["lines"],
        "readability-function-size.ParameterThreshold": LIMITS["parameters"],
        "readability-function-size.NestingThreshold": LIMITS["nesting"],
        "readability-function-cognitive-complexity.Threshold":
            LIMITS["cognitive"],
        "readability-function-cognitive-complexity.DescribeBasicIncrements":
            False,
    }
    return json.dumps({
        "Checks": "-*,readability-function-size,"
                  "readability-function-cognitive-complexity",
        "CheckOptions": options,
    })


def translation_units(root: pathlib.Path, build_dir: pathlib.Path) -> list:
    """Lists the engine translation units in the build's compile database."""
    database = json.loads((build_dir / "compile_commands.json").read_text())
    units = {entry["file"] for entry in database
             if relative_engine_path(root, entry["file"]) is not None}
    return sorted(units)


def unread(root, unit, proc) -> str | None:
    """The finding for a unit clang-tidy exited on, which it does for one it
    cannot parse and not for one with warnings; None for one it read."""
    if proc.returncode == 0:
        return None
    said = [line for line in (proc.stdout + proc.stderr).splitlines()
            if line.strip()]
    reason = next((line for line in said if "error" in line),
                  said[0] if said else f"exit code {proc.returncode}")
    return (f"{relative_engine_path(root, unit)}: clang-tidy could not read "
            f"it, so its functions are not measured: {reason}")


def run_clang_tidy(root, build_dir, clang_tidy, jobs) -> tuple[str, list]:
    """Runs the size checks over every engine translation unit; returns their
    combined output, and a finding for each unit that has none."""
    header_filter = ".*/(" + "|".join(ENGINE_DIRS) + ")/.*"
    command = [clang_tidy, "-p", str(build_dir), "--quiet",
               f"--config={tidy_config()}",
               f"--header-filter={header_filter}"]

    def one(unit):
        proc = subprocess.run(command + [unit], capture_output=True,
                              text=True, cwd=root)
        return proc.stdout, unread(root, unit, proc)

    units = translation_units(root, build_dir)
    if not units:
        return "", [f"{build_dir}/compile_commands.json names no engine source"]
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        results = list(pool.map(one, units))
    return ("".join(output for output, _ in results),
            [finding for _, finding in results if finding])


def parse_tidy(output: str, root: pathlib.Path) -> dict:
    """Turns clang-tidy diagnostics into {path: {name: {measure: values}}}.
    A header's functions are reported once per translation unit that
    includes them; keying each function by its position counts it once."""
    functions, current = {}, None
    for line in output.splitlines():
        warning = WARNING_RE.match(line)
        if warning:
            current = warning_target(root, warning)
            if current and warning.group("cognitive"):
                functions.setdefault(current, {})["cognitive"] = int(
                    warning.group("cognitive"))
            continue
        note = NOTE_RE.match(line)
        if note and current:
            measure, value = note_measure(note)
            measures = functions.setdefault(current, {})
            # Nesting is noted at every place it passes the limit; the
            # deepest level is the function's measure.
            measures[measure] = max(value, measures.get(measure, 0))
    return group_by_name(functions)


def warning_target(root, match) -> tuple | None:
    """Identifies the function a warning names: (path, name, position)."""
    path = relative_engine_path(root, match.group("path"))
    if path is None:
        return None
    name = match.group("name") or "<lambda>"
    return (path, name, match.group("line") + ":" + match.group("col"))


def note_measure(note) -> tuple[str, int]:
    """Reads which measure a size note reports, and its value."""
    for measure in ("lines", "parameters", "nesting"):
        if note.group(measure):
            return measure, int(note.group(measure))
    raise ValueError("unrecognised note")


def group_by_name(functions: dict) -> dict:
    """Groups per-function measures by file and name, each measure's
    values sorted largest first so that matching pairs like with like."""
    found = {}
    for (path, name, _), measures in sorted(functions.items()):
        for measure, value in measures.items():
            found.setdefault(path, {}).setdefault(name, {}).setdefault(
                measure, []).append(value)
    for names in found.values():
        for measures in names.values():
            for measure in measures:
                measures[measure].sort(reverse=True)
    return found


def compare_values(where: str, current: list, recorded: list) -> list:
    """Compares one measure's values, both sorted largest first."""
    findings = []
    for index, value in enumerate(current):
        if index >= len(recorded):
            findings.append(f"new: {where} = {value}")
        elif value > recorded[index]:
            findings.append(f"grew: {where} = {value} (baseline "
                            f"{recorded[index]})")
        elif value < recorded[index]:
            findings.append(f"shrank: {where} = {value} (baseline "
                            f"{recorded[index]}); run --update-baseline")
    for value in recorded[len(current):]:
        findings.append(f"gone: {where} (baseline {value}); run "
                        "--update-baseline")
    return findings


def flatten(tree: dict) -> dict:
    """Flattens {path: {name: {measure: values}}} to {label: values}."""
    flat = {}
    for path, names in tree.items():
        for name, measures in names.items():
            for measure, values in measures.items():
                limit = LIMITS[measure]
                flat[f"{path}: {name} {measure} (limit {limit})"] = values
    return flat


def compare(current: dict, recorded: dict) -> list:
    """Every difference between current measurements and the baseline."""
    findings = []
    for label in sorted(set(current) | set(recorded)):
        findings += compare_values(label, current.get(label, []),
                                   recorded.get(label, []))
    return findings


def blocks_update(findings: list) -> list:
    """The findings an --update-baseline must never record."""
    return [f for f in findings if f.startswith(("new:", "grew:"))]


def load_baseline(root: pathlib.Path) -> dict:
    path = root / BASELINE_NAME
    if not path.is_file():
        return {"files": {}, "functions": {}}
    return json.loads(path.read_text(encoding="utf-8"))


def save_baseline(root: pathlib.Path, baseline: dict):
    """Writes the baseline with each list of values on one line, so a
    change to one function is a one-line diff."""
    text = json.dumps(baseline, indent=1, sort_keys=True)
    text = re.sub(r"\[\s+([\d,\s]+?)\s+\]",
                  lambda m: "[" + " ".join(m.group(1).split()) + "]", text)
    (root / BASELINE_NAME).write_text(text + "\n", encoding="utf-8")


def file_labels(files: dict) -> dict:
    return {f"{path}: file lines (limit {MAX_FILE_LINES})": [count]
            for path, count in files.items()}


def current_measurements(args, root: pathlib.Path) -> tuple[dict, list]:
    """Measures what the chosen mode covers; with a finding for each part of
    it that could not be read."""
    if args.mode == "files":
        return measure_files(root), []
    if args.from_output:
        output = pathlib.Path(args.from_output).read_text(encoding="utf-8")
        return parse_tidy(output, root), []
    output, unmeasured = run_clang_tidy(
        root, pathlib.Path(args.build_dir).resolve(), args.clang_tidy,
        args.jobs)
    return parse_tidy(output, root), unmeasured


def as_labels(mode: str, tree: dict) -> dict:
    return file_labels(tree) if mode == "files" else flatten(tree)


def parse_args(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("mode", choices=("files", "functions"))
    parser.add_argument("-p", "--build-dir", default="build")
    parser.add_argument("--clang-tidy", default="clang-tidy")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 2)
    parser.add_argument("--from-output")
    parser.add_argument("--root", default=str(
        pathlib.Path(__file__).resolve().parent.parent))
    parser.add_argument("--update-baseline", action="store_true")
    return parser.parse_args(argv)


def main(argv=None) -> int:
    args = parse_args(argv)
    root = pathlib.Path(args.root).resolve()
    baseline = load_baseline(root)
    current, unmeasured = current_measurements(args, root)
    findings = unmeasured or compare(
        as_labels(args.mode, current),
        as_labels(args.mode, baseline.get(args.mode, {})))
    if args.update_baseline and not unmeasured:
        blocking = blocks_update(findings)
        if not blocking:
            baseline[args.mode] = current
            save_baseline(root, baseline)
        findings = blocking
    for finding in findings:
        print(finding)
    print(f"code size audit ({args.mode}): {len(findings)} findings")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
