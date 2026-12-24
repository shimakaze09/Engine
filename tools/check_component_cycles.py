#!/usr/bin/env python3
# Rejects circular dependencies between components, the unit John Lakos's
# levelization builds on: a component is a module's files that share one
# stem (world.h, world.cpp, and world_test_hooks.h, which opens it to the
# tests), and component A depends on B when any of A's files includes B's
# header. check_module_deps keeps the modules acyclic;
# this gate does the same one level down, so no system inside a module
# calls into another that calls back into it, and every component can be
# built, tested and understood with only the ones below it.
#
# The cycles on the tree when the gate was added are recorded in
# tools/component_cycles_baseline.json, one group per cycle. The baseline
# only shrinks: a cycle the baseline does not hold, or a group that grew or
# merged with another, is a finding, and so is a group that shrank or went
# while the baseline still lists it, so each fix records its progress.
#
# Usage:
#   python tools/check_component_cycles.py                  # report, exit 1 on findings
#   python tools/check_component_cycles.py --update-baseline # record shrinkage
#     (with no baseline file yet it records the tree's cycles as found)
#   python tools/check_component_cycles.py --root DIR --baseline FILE

from __future__ import annotations

import argparse
import json
import pathlib
import sys
from collections import deque

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from check_module_deps import (  # noqa: E402  (shares the module list)
    ALLOWED_DEPENDENCIES,
    CPP_SUFFIXES,
    INCLUDE_RE,
    MODULE_SOURCE_DIRS,
)

ROOT = pathlib.Path(__file__).resolve().parent.parent
DEFAULT_BASELINE = ROOT / "tools" / "component_cycles_baseline.json"

Edge = tuple[str, str]
Graph = dict[str, dict[str, str]]  # component -> {dependency: "file:line include"}


# What a component opens to the tests stands in files of its own.
HOOK_SUFFIX = "_test_hooks"


def component_files(root: pathlib.Path) -> dict[pathlib.Path, str]:
    """Maps every audited source and header to its component, module:stem.
    Tests live outside the modules and are not components."""
    files: dict[pathlib.Path, str] = {}
    for module in sorted(ALLOWED_DEPENDENCIES):
        module_dir = root / module
        if not module_dir.is_dir():
            continue
        for path in sorted(module_dir.rglob("*")):
            if path.is_file() and path.suffix.lower() in CPP_SUFFIXES:
                files[path] = f"{module}:{path.stem.removesuffix(HOOK_SUFFIX)}"
    return files


def resolve_include(
    root: pathlib.Path, source: pathlib.Path, module: str, include: str,
    files: dict[pathlib.Path, str],
) -> str | None:
    """The component an include names inside the source's own module, or
    None for another module's header, a system or third-party one."""
    candidates = [source.parent / include]
    candidates += [root / module / d / include for d in MODULE_SOURCE_DIRS]
    for candidate in candidates:
        resolved = candidate.resolve()
        component = files.get(resolved)
        if component is not None and component.startswith(f"{module}:"):
            return component
    return None


def read_lines(path: pathlib.Path) -> list[str]:
    try:
        return path.read_text(encoding="utf-8").splitlines()
    except UnicodeDecodeError:
        return path.read_text(encoding="utf-8-sig").splitlines()


def build_graph(root: pathlib.Path) -> Graph:
    """Every same-module dependency between components, each with the first
    include that makes it, for a reader to start from."""
    root = root.resolve()
    files = {path.resolve(): c for path, c in component_files(root).items()}
    graph: Graph = {component: {} for component in files.values()}
    for path, component in sorted(files.items()):
        module = component.split(":", 1)[0]
        for number, line in enumerate(read_lines(path), start=1):
            match = INCLUDE_RE.match(line)
            if match is None:
                continue
            target = resolve_include(root, path, module, match.group(1), files)
            if target is not None and target != component:
                where = f"{path.relative_to(root).as_posix()}:{number}"
                graph[component].setdefault(target, where)
    return graph


def cycles(graph: Graph) -> list[list[str]]:
    """The strongly connected groups of more than one component, each
    sorted, largest first (Tarjan's algorithm, iterative)."""
    index: dict[str, int] = {}
    low: dict[str, int] = {}
    on_stack: set[str] = set()
    stack: list[str] = []
    groups: list[list[str]] = []
    counter = 0
    for start in sorted(graph):
        if start in index:
            continue
        work = [(start, iter(sorted(graph[start])))]
        index[start] = low[start] = counter
        counter += 1
        stack.append(start)
        on_stack.add(start)
        while work:
            node, children = work[-1]
            child = next(children, None)
            if child is not None:
                if child not in index:
                    index[child] = low[child] = counter
                    counter += 1
                    stack.append(child)
                    on_stack.add(child)
                    work.append((child, iter(sorted(graph[child]))))
                elif child in on_stack:
                    low[node] = min(low[node], index[child])
                continue
            work.pop()
            if work:
                parent = work[-1][0]
                low[parent] = min(low[parent], low[node])
            if low[node] == index[node]:
                group = []
                while True:
                    member = stack.pop()
                    on_stack.discard(member)
                    group.append(member)
                    if member == node:
                        break
                if len(group) > 1:
                    groups.append(sorted(group))
    return sorted(groups, key=lambda g: (-len(g), g))


def cycle_path(graph: Graph, group: list[str]) -> list[str]:
    """One concrete cycle inside a group, as the include behind each step:
    the shortest way from the group's first component back to itself."""
    members = set(group)
    start = group[0]
    previous: dict[str, str] = {}
    queue = deque([start])
    while queue:
        node = queue.popleft()
        for child in sorted(graph[node]):
            if child not in members:
                continue
            if child == start:
                steps = [f"{node} -> {start} ({graph[node][start]})"]
                while node != start:
                    parent = previous[node]
                    steps.append(f"{parent} -> {node} ({graph[parent][node]})")
                    node = parent
                return list(reversed(steps))
            if child not in previous:
                previous[child] = node
                queue.append(child)
    return []


def compare(current: list[list[str]], baseline: list[list[str]]) -> tuple[list[str], list[str]]:
    """(blocking, shrunk): a current cycle no baseline group contains blocks;
    a baseline group no longer matched exactly has shrunk or gone."""
    blocking: list[str] = []
    shrunk: list[str] = []
    for group in current:
        if not any(set(group) <= set(known) for known in baseline):
            blocking.append(", ".join(group))
    current_sets = [set(group) for group in current]
    for known in baseline:
        if set(known) not in current_sets:
            shrunk.append(", ".join(known))
    return blocking, shrunk


def load_baseline(path: pathlib.Path) -> list[list[str]]:
    if not path.is_file():
        return []
    return [sorted(group) for group in json.loads(path.read_text())["cycles"]]


def save_baseline(path: pathlib.Path, groups: list[list[str]]) -> None:
    lines = ['{', '  "cycles": [']
    lines += [f"    {json.dumps(group)}," for group in groups]
    if groups:
        lines[-1] = lines[-1].rstrip(",")
    lines += ["  ]", "}"]
    path.write_text("\n".join(lines) + "\n")


def report(graph: Graph, blocking: list[str], shrunk: list[str]) -> None:
    for group in blocking:
        members = group.split(", ")
        print(f"new or grown component cycle: {group}")
        for step in cycle_path(graph, members):
            print(f"  {step}")
    for group in shrunk:
        print(f"cycle shrank or went; run --update-baseline: {group}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=pathlib.Path, default=ROOT)
    parser.add_argument("--baseline", type=pathlib.Path, default=DEFAULT_BASELINE)
    parser.add_argument("--update-baseline", action="store_true")
    args = parser.parse_args(argv)

    graph = build_graph(args.root)
    current = cycles(graph)
    blocking, shrunk = compare(current, load_baseline(args.baseline))
    if args.update_baseline:
        # Adopting the gate on a tree records what is there; every later
        # update may only shrink it.
        if blocking and args.baseline.is_file():
            report(graph, blocking, [])
            print("refusing to record new or grown cycles in the baseline")
            return 1
        save_baseline(args.baseline, current)
        print(f"baseline holds {len(current)} cycle(s)")
        return 0
    report(graph, blocking, shrunk)
    findings = len(blocking) + len(shrunk)
    in_cycles = sum(len(group) for group in current)
    print(f"component cycle audit: {len(graph)} components, {len(current)} "
          f"cycle(s) holding {in_cycles}, {findings} finding(s)")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
