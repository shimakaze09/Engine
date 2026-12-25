#!/usr/bin/env python3
"""Keep code outside core from opening the files behind the VFS itself.

A path such as assets/ball.mesh is virtual: core/vfs.h finds what a mount
holds for it. Code that asks instead for the OS path behind it, and opens
that, works only while every asset is a loose file on disk. It has nothing
to open once a game reads from a package, or from an Android APK, so each
such call has to be rewritten first (#862). This gate stops new ones.

A call to any function of RESOLVERS outside core/ is one. They are the
functions a header offers that turn a virtual path into an OS path and hand
it on, and their list is closed: a new one has to call one of these, which
is refused.
What stands under ENGINE_TEST_HOOKS is no product source and is not counted,
nor are the C++ tools, which work on loose files and mount nothing.

The calls that were there when the gate arrived stand in
tools/vfs_bypass_baseline.json, counted by file, which only shrinks: a file
with fewer than it records is a finding until --update-baseline records
that, and the option never records one more. A call that moved to another
file of its module keeps its place in the count.

Read a file with vfs_read_binary, vfs_read_binary_bounded or vfs_read_text.
The editor also writes, moves and watches the loose files of a project, for
which it needs their OS paths: a feature there that has no other way raises
its file's count in the baseline by hand, where a reviewer sees it.

Usage:
  python tools/check_vfs_bypass.py                    # exit 1 on findings
  python tools/check_vfs_bypass.py --update-baseline  # record shrinkage
    (with no baseline file yet it records the tree as found)
  python tools/check_vfs_bypass.py --root DIR --baseline FILE
"""

from __future__ import annotations

import argparse
import json
import pathlib
import sys
from collections import Counter

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from check_product_reach import (  # noqa: E402  (one reader of C++ names)
    HOOK_FOLDER, NAME_RE, Scan, sources, split_hooks, without_literals)
from source_roots import ENGINE_SOURCE_ROOTS  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parent.parent
DEFAULT_BASELINE = ROOT / "tools" / "vfs_bypass_baseline.json"

AUDITED_ROOTS = tuple(root for root in ENGINE_SOURCE_ROOTS if root != "core")
RESOLVERS = (
    "vfs_resolve_os_path",             # core/vfs.h, what the others call
    "resolve_document_path",           # runtime/src/serialization_util.h
    "resolve_script_os_path",          # scripting/src/script_chunk.h
    "find_primary_output_os_path",     # content/source_contents.h
    "editor_primary_output_os_path",   # runtime/editor_asset_service.h
    "agent_asset_os_path",             # editor/src/editor_asset_index.h
)

Counts = dict[str, int]


def calls_in(text: str) -> tuple[int, list[int]]:
    """How many times `text` names a resolver other than to declare or
    define it, and the lines that hold one."""
    product, macros = split_hooks(without_literals(text))
    scan = Scan(product, macros)
    lines = {number
             for number, line in enumerate(product.splitlines(), start=1)
             for name in NAME_RE.findall(line)
             if name in RESOLVERS and scan.declared.get(name) != number}
    return sum(scan.used[name] for name in RESOLVERS), sorted(lines)


def bypasses(root: pathlib.Path) -> dict[str, tuple[int, list[int]]]:
    """Each audited file that asks for an OS path: calls_in of it."""
    found = {}
    for path in sources(root, AUDITED_ROOTS):
        relative = path.relative_to(root)
        if HOOK_FOLDER in relative.parts:
            continue
        calls = calls_in(path.read_text(encoding="utf-8-sig"))
        if calls[0] > 0:
            found[relative.as_posix()] = calls
    return found


def compare(current: Counts, recorded: Counts) -> tuple[Counts, Counts]:
    """(grown, shrunk): how many calls more, and how many fewer, each file
    has than the baseline records. What moved inside a module is not
    growth, only shrinkage left to record."""
    grown: Counts = {}
    shrunk: Counts = {}
    for path in sorted(current.keys() | recorded.keys()):
        change = current.get(path, 0) - recorded.get(path, 0)
        if change != 0:
            (grown if change > 0 else shrunk)[path] = abs(change)
    moving: Counter[str] = Counter()
    for path, count in shrunk.items():
        moving[path.split("/")[0]] += count
    for path in list(grown):
        module = path.split("/")[0]
        moved = min(grown[path], moving[module])
        moving[module] -= moved
        grown[path] -= moved
    return {path: count for path, count in grown.items() if count}, shrunk


def load_baseline(path: pathlib.Path) -> Counts:
    if not path.is_file():
        return {}
    return json.loads(path.read_text(encoding="utf-8"))["calls"]


def save_baseline(path: pathlib.Path, current: Counts) -> None:
    path.write_text(
        json.dumps({"calls": dict(sorted(current.items()))}, indent=2) + "\n",
        encoding="utf-8")


def report_growth(found: dict[str, tuple[int, list[int]]],
                  grown: Counts) -> None:
    for path, count in grown.items():
        places = ", ".join(str(line) for line in found[path][1])
        print(f"{path}: {count} more call(s) for an OS path than recorded, "
              f"among line(s) {places}: read the file through core/vfs.h, "
              f"which a package can serve too")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=pathlib.Path, default=ROOT)
    parser.add_argument("--baseline", type=pathlib.Path,
                        default=DEFAULT_BASELINE)
    parser.add_argument("--update-baseline", action="store_true")
    args = parser.parse_args(argv)

    found = bypasses(args.root)
    current = {path: count for path, (count, _) in found.items()}
    adopting = args.update_baseline and not args.baseline.is_file()
    grown, shrunk = compare(current, load_baseline(args.baseline))
    if args.update_baseline:
        if grown and not adopting:
            report_growth(found, grown)
            print("refusing to record calls the baseline does not hold")
            return 1
        save_baseline(args.baseline, current)
        print(f"baseline holds {sum(current.values())} call(s)")
        return 0
    report_growth(found, grown)
    for path, count in shrunk.items():
        print(f"{path}: {count} fewer call(s) than recorded, gone or moved; "
              f"run --update-baseline")
    findings = len(grown) + len(shrunk)
    print(f"VFS bypass audit: {sum(current.values())} call(s) for an OS path "
          f"outside core, {findings} finding(s)")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
