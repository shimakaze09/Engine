#!/usr/bin/env python3
# Self-tests for the tooling quality gates: each gate is fed input that
# holds the defect it exists to catch and must reject it, and clean
# input it must pass. Covered: the coverage and perf gates, the asset
# metadata path and identity audits, the Lua binding generator, module
# dependencies, dependency pins, shader variants, content attributes,
# test timing, comment quality, error handling, portable fopen,
# duplicate primitives, document references, array value-init,
# component cycles, product reach, VFS bypasses and code size. Run from
# ctest as engine_integration_tool_gates.

import importlib.util
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

from source_roots import ENGINE_SOURCE_ROOTS

TOOLS = Path(__file__).resolve().parent
REPO = TOOLS.parent

failures = []


def check(condition, message):
    if not condition:
        failures.append(message)
        print(f"FAIL: {message}")


def run(script_args):
    proc = subprocess.run([sys.executable] + script_args,
                          capture_output=True, text=True)
    return proc.returncode


def run_captured(script_args):
    """Runs a gate and returns its exit code with its combined output."""
    proc = subprocess.run([sys.executable] + script_args,
                          capture_output=True, text=True)
    return proc.returncode, proc.stdout + proc.stderr


def check_checkout(script_args, message):
    """Runs a gate over this checkout and requires it to pass, printing the
    gate's own findings when it does not. The checkout is whatever the
    working tree holds while the suite runs, so a file edited mid-run can
    fail here; the findings say which file and why."""
    code, output = run_captured(script_args)
    check(code == 0, message)
    if code != 0:
        print(output.rstrip())


def test_coverage_gate():
    cov = str(TOOLS / "ci" / "check_coverage_threshold.py")
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        good = tmp / "good.json"
        good.write_text('{"line_percent": 82.5}', encoding="utf-8")
        nan_report = tmp / "nan.json"
        nan_report.write_text('{"line_percent": NaN}', encoding="utf-8")
        text_report = tmp / "text.json"
        text_report.write_text('{"line_percent": "high"}', encoding="utf-8")

        check(run([cov, "--summary", str(good), "--min-line", "50"]) == 0,
              "coverage: good report above threshold passes")
        check(run([cov, "--summary", str(good), "--min-line", "90"]) != 0,
              "coverage: report below threshold fails")
        check(run([cov, "--summary", str(nan_report), "--min-line", "50"]) != 0,
              "coverage: NaN report fails")
        check(run([cov, "--summary", str(text_report), "--min-line", "50"]) != 0,
              "coverage: non-numeric report fails")
        check(run([cov, "--summary", str(tmp / "missing.json"),
                   "--min-line", "50"]) != 0,
              "coverage: missing report fails")
        check(run([cov, "--summary", str(good), "--min-line", "nan"]) != 0,
              "coverage: NaN threshold fails")


def load_perf_gate():
    spec = importlib.util.spec_from_file_location(
        "run_perf_gate", TOOLS / "ci" / "run_perf_gate.py")
    perf = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(perf)
    return perf


def test_perf_gate_verdicts():
    perf = load_perf_gate()
    nan = float("nan")

    def refused(value, typical=10.0, allowed=15.0):
        baseline = {"m": {"typical": typical, "allowed": allowed}}
        return not perf.evaluate({"m": value}, ["m"], baseline)

    check(not refused(10.0), "perf: a typical figure passes")
    check(not refused(15.0), "perf: a figure at its limit passes")
    check(refused(15.1), "perf: a figure over its limit fails")
    check(refused(4.9), "perf: a gain nobody recorded fails")
    for value in (nan, float("inf"), 0.0, -1.0):
        check(refused(value), f"perf: a figure of {value} fails")
    check(refused(10.0, allowed=20.0),
          "perf: a limit that passes code twice as slow is refused")
    check(refused(10.0, allowed=10.0),
          "perf: a limit with no room at all is refused")
    for bad in (nan, float("inf"), 0.0):
        check(refused(10.0, typical=bad), f"perf: a baseline of {bad} fails")
    check(not perf.evaluate({}, ["m"], {"m": {"typical": 1, "allowed": 1.5}}),
          "perf: a figure the benchmark did not report fails")
    check(not perf.evaluate({"m": 1.0}, ["m"], {}),
          "perf: a figure without a baseline fails")
    check(not perf.evaluate({}, [], {"m": {"typical": 1, "allowed": 1.5}}),
          "perf: a baseline no benchmark reports fails")


def test_perf_gate_attempts():
    perf = load_perf_gate()
    baseline = {"a": {"typical": 10.0, "allowed": 15.0},
                "b": {"typical": 1.0, "allowed": 1.5}}

    def measured(runs, attempts):
        """The figures kept, and how many of `runs` it took."""
        left = list(runs)
        best = perf.measure(Path("bench"), ("a", "b"), baseline, attempts,
                            runner=lambda _: left.pop(0))
        return best, len(runs) - len(left)

    noisy = [{"a": 20.0, "b": 1.0}, {"a": 11.0, "b": 1.4}, {"a": 9.0, "b": 2.0}]
    check(measured(noisy, 3) == ({"a": 11.0, "b": 1.0}, 2),
          "perf: runs stop once every figure's least is within its limit")
    check(measured(noisy, 1) == ({"a": 20.0, "b": 1.0}, 1),
          "perf: no more runs than allowed")
    check(measured([{"a": 9.0, "b": 1.0}], 3)[1] == 1,
          "perf: a run within its limits is not repeated")


def test_perf_gate_outlives_a_failed_benchmark():
    perf = load_perf_gate()
    baseline = {"a": {"typical": 10.0, "allowed": 15.0},
                "b": {"typical": 1.0, "allowed": 1.5}}

    def runner(executable):
        if executable.stem == "bench_broken":
            raise RuntimeError("bench_broken ended with code 2")
        return {"b": 1.0}

    with tempfile.TemporaryDirectory() as tmp:
        for name in ("bench_broken", "bench_sound"):
            program = Path(tmp) / f"{name}.exe"
            program.write_text("", encoding="utf-8")
            program.chmod(0o755)
        figures = perf.measure_all(
            {"bench_missing": ("a",), "bench_broken": ("a",),
             "bench_sound": ("b",)}, Path(tmp), baseline, 3, runner)
    check(figures == {"b": 1.0},
          "perf: the benchmarks after a missing or broken one still run")
    check(not perf.evaluate(figures, ["a", "b"], baseline),
          "perf: and the gate is red for it")


def ungated_benchmarks(cmake_text, benchmarks):
    """The benchmark programs built and not gated, or gated and not built."""
    built = re.findall(r"engine_add_test_executable\((engine_bench_\w+)",
                       cmake_text)
    return sorted(set(built) ^ set(benchmarks))


def test_perf_gate_covers_every_benchmark():
    perf = load_perf_gate()
    folder = REPO / "tests" / "benchmark"
    cmake_text = (folder / "CMakeLists.txt").read_text(encoding="utf-8")
    left_out = ungated_benchmarks(cmake_text, perf.BENCHMARKS)
    check(not left_out, f"perf: gated and built benchmarks differ: {left_out}")
    check(ungated_benchmarks(
              cmake_text + "engine_add_test_executable(engine_bench_new\n",
              perf.BENCHMARKS) == ["engine_bench_new"],
          "perf: a benchmark the gate does not run is found")

    baseline = json.loads(
        (folder / "perf_baseline.json").read_text(encoding="utf-8"))
    gated = [name for names in perf.BENCHMARKS.values() for name in names]
    check(sorted(gated) == sorted(baseline),
          "perf: every gated figure has a baseline, and no other has")
    typical = {name: entry["typical"] for name, entry in baseline.items()}
    check(perf.evaluate(typical, gated, baseline),
          "perf: the baseline's own figures pass the gate")


def test_metadata_path_check():
    spec = importlib.util.spec_from_file_location(
        "check_asset_metadata_paths",
        TOOLS / "ci" / "check_asset_metadata_paths.py")
    meta = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(meta)

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        windows_abs = tmp / "windows.cookmeta"
        windows_abs.write_text(
            '{"source":"D:\\\\dev\\\\Engine\\\\assets\\\\a.gltf"}',
            encoding="utf-8")
        unix_abs = tmp / "unix.cookmeta"
        unix_abs.write_text('{"source":"/home/dev/Engine/assets/a.gltf"}',
                            encoding="utf-8")
        relative = tmp / "relative.cookmeta"
        relative.write_text('{"source":"assets/props/a.gltf",'
                            '"output":"assets/props/a.mesh"}',
                            encoding="utf-8")
        scheme = tmp / "scheme.cookmeta"
        scheme.write_text('{"source":"asset://props/a.gltf"}',
                          encoding="utf-8")

        check(meta.scan_file(windows_abs),
              "metadata: Windows drive path is flagged")
        check(meta.scan_file(unix_abs),
              "metadata: Unix home path is flagged")
        check(not meta.scan_file(relative),
              "metadata: repo-relative paths pass")
        check(not meta.scan_file(scheme),
              "metadata: URI scheme is not a drive letter")

    check(meta.main() == 0,
          "metadata: tracked asset metadata is free of absolute paths")


def test_binding_generator():
    gen = str(TOOLS / "binding_generator" / "generate_bindings.py")
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        good = tmp / "good.h"
        good.write_text("// LUA_BIND: ping(count: int) -> int\n"
                        "int ping(int count);\n", encoding="utf-8")
        out = tmp / "out.cpp"
        check((run([gen, str(good), "-o", str(out)]) == 0) and out.exists(),
              "bindgen: valid header generates output")

        dup = tmp / "dup.h"
        dup.write_text("// LUA_BIND: ping() -> void\nvoid ping();\n"
                       "// LUA_BIND: ping() -> void\nvoid ping_again();\n",
                       encoding="utf-8")
        check(run([gen, str(dup), "-o", str(tmp / "dup.cpp")]) != 0,
              "bindgen: duplicate lua name fails")

        bad = tmp / "bad.h"
        bad.write_text("// LUA_BIND: f(x = 0; y: int) -> void\n"
                       "void f(int x);\n", encoding="utf-8")
        check(run([gen, str(bad), "-o", str(tmp / "bad.cpp")]) != 0,
              "bindgen: non-identifier parameter name fails")

        reserved = tmp / "reserved.h"
        reserved.write_text("// LUA_BIND: g(L: int) -> void\n"
                            "void g(int value);\n", encoding="utf-8")
        check(run([gen, str(reserved), "-o", str(tmp / "reserved.cpp")]) != 0,
              "bindgen: reserved parameter name fails")


def write_source(root, relative, includes):
    """Plants a commented source file naming the given quoted includes."""
    path = root / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    body = "// Synthetic fixture for the module dependency gate.\n"
    body += "".join(f'#include "{name}"\n' for name in includes)
    path.write_text(body, encoding="utf-8")
    return path


def test_module_dependency_gate():
    """The declared-graph gate (issue #311) must reject every edge the
    dependency rule forbids, accept the legal downward ones, and hold its
    allowlist to exactly today's tracked violations."""
    script = str(TOOLS / "check_module_deps.py")

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)

        # A legal tree: downward edges only, including one that skips a
        # tier (editor -> renderer), plus own-module and third-party
        # includes the gate must not care about.
        clean = tmp / "clean"
        write_source(clean, "core/src/logging.cpp", ["engine/core/logging.h"])
        write_source(clean, "math/src/mat4.h", ["engine/core/entity.h"])
        write_source(clean, "content/src/store.cpp", ["engine/core/vfs.h"])
        write_source(clean, "renderer/src/flush.cpp",
                     ["engine/core/cvar.h", "engine/math/mat4.h",
                      "engine/content/asset_id.h", "pch.h"])
        write_source(clean, "renderer/src/pch.h", [])
        write_source(clean, "runtime/src/world.cpp",
                     ["engine/physics/collider.h", "engine/scripting/vm.h"])
        write_source(clean, "editor/src/panels.cpp",
                     ["engine/runtime/world.h", "engine/renderer/device.h"])
        # SDL where it belongs: the platform layer, and the one editor TU
        # that drives the ImGui SDL3 backend.
        write_source(clean, "core/src/platform.cpp", ["SDL3/SDL.h"])
        write_source(clean, "core/src/platform_file_dialogs.cpp", ["SDL3/SDL.h"])
        write_source(clean, "editor/src/editor.cpp",
                     ["backends/imgui_impl_sdl3.h", "SDL3/SDL.h"])
        check(run([script, "--root", str(clean)]) == 0,
              "module deps: a strictly downward tree passes")

        # SDL anywhere else is the platform layer leaking (issue #312). The
        # tracked users are excused only for this checkout, so an alternate
        # root sees the pipeline's pump as the violation it is.
        sdl_runtime = tmp / "sdl_runtime"
        write_source(sdl_runtime, "runtime/src/engine_pipeline.cpp",
                     ["SDL3/SDL.h"])
        check(run([script, "--root", str(sdl_runtime)]) != 0,
              "module deps: SDL included outside the platform layer fails")

        # The ImGui SDL3 backend header declares SDL types, so including it
        # from another editor TU is the same leak by a side door -- the one
        # seven panels used with no call into it.
        sdl_backend = tmp / "sdl_backend"
        write_source(sdl_backend, "editor/src/editor_panels_main.cpp",
                     ["backends/imgui_impl_sdl3.h"])
        check(run([script, "--root", str(sdl_backend)]) != 0,
              "module deps: the ImGui SDL3 backend outside editor.cpp fails")

        # The web macro is the platform layer's alone (issue #312 item 10):
        # a branch on it in the platform's own sources passes, one in the
        # runtime fails.
        web_ok = tmp / "web_ok"
        write_source(web_ok, "core/src/platform.cpp", [])
        with open(web_ok / "core/src/platform.cpp", "a", encoding="utf-8") as f:
            f.write("#if defined(ENGINE_PLATFORM_WEB)\n#endif\n")
        check(run([script, "--root", str(web_ok)]) == 0,
              "module deps: the platform layer may branch on the web macro")
        web_runtime = tmp / "web_runtime"
        write_source(web_runtime, "runtime/src/engine.cpp", [])
        with open(web_runtime / "runtime/src/engine.cpp", "a",
                  encoding="utf-8") as f:
            f.write("#if defined(ENGINE_PLATFORM_WEB)\n#endif\n")
        check(run([script, "--root", str(web_runtime)]) != 0,
              "module deps: a web-macro branch outside the platform fails")

        # Scripting's service domains (issue #1316): a binding file calls
        # World access and the domains listed for it; the aggregate is the
        # binder's alone.
        domains_ok = tmp / "domains_ok"
        write_source(domains_ok, "scripting/src/audio_bindings.cpp",
                     ["engine/scripting/services/audio_services.h",
                      "engine/scripting/services/world_services.h"])
        write_source(domains_ok, "scripting/src/runtime_binding.cpp",
                     ["engine/scripting/runtime_services.h"])
        write_source(domains_ok, "runtime/src/scripting_bridge.cpp",
                     ["engine/scripting/runtime_services.h"])
        check(run([script, "--root", str(domains_ok)]) == 0,
              "module deps: listed domains, World and the binder pass")
        domain_crossed = tmp / "domain_crossed"
        write_source(domain_crossed, "scripting/src/audio_bindings.cpp",
                     ["engine/scripting/services/physics_services.h"])
        check(run([script, "--root", str(domain_crossed)]) != 0,
              "module deps: a binding including another domain fails")
        domain_unlisted = tmp / "domain_unlisted"
        write_source(domain_unlisted, "scripting/src/new_bindings.cpp",
                     ["engine/scripting/services/save_services.h"])
        check(run([script, "--root", str(domain_unlisted)]) != 0,
              "module deps: an unlisted file including a domain fails")
        aggregate = tmp / "aggregate"
        write_source(aggregate, "scripting/src/physics_bindings.cpp",
                     ["engine/scripting/runtime_services.h"])
        check(run([script, "--root", str(aggregate)]) != 0,
              "module deps: a binding including every domain at once fails")

        # Scripting's core reach (issue #1317): leaf utilities anywhere, a
        # core system only in the files listed for it, and a core header in
        # neither list refused until classified.
        core_ok = tmp / "core_ok"
        write_source(core_ok, "scripting/src/input_bindings.cpp",
                     ["engine/core/input.h", "engine/core/logging.h"])
        write_source(core_ok, "scripting/src/physics_bindings.cpp",
                     ["engine/core/logging.h", "engine/core/string_util.h"])
        check(run([script, "--root", str(core_ok)]) == 0,
              "module deps: core input in the input bindings passes")
        core_crossed = tmp / "core_crossed"
        write_source(core_crossed, "scripting/src/physics_bindings.cpp",
                     ["engine/core/input.h"])
        check(run([script, "--root", str(core_crossed)]) != 0,
              "module deps: core input in the physics bindings fails")
        core_unclassified = tmp / "core_unclassified"
        write_source(core_unclassified, "scripting/src/input_bindings.cpp",
                     ["engine/core/cvar.h"])
        check(run([script, "--root", str(core_unclassified)]) != 0,
              "module deps: an unclassified core header in scripting fails")

        # Upward: the issue #309 class, a subsystem reaching into runtime.
        upward = tmp / "upward"
        write_source(upward, "scripting/src/bindings.cpp",
                     ["engine/runtime/world.h"])
        check(run([script, "--root", str(upward)]) != 0,
              "module deps: an upward subsystem -> runtime edge fails")

        # Sideways: the issue #310 class, two mid-tier siblings meeting
        # outside runtime.
        sideways = tmp / "sideways"
        write_source(sideways, "scripting/src/spawn.cpp",
                     ["engine/physics/primitive_hulls.h"])
        check(run([script, "--root", str(sideways)]) != 0,
              "module deps: a sideways subsystem -> subsystem edge fails")

        # The bottom tier has a direction too: math -> core, never back.
        reversed_bottom = tmp / "reversed_bottom"
        write_source(reversed_bottom, "core/src/logging.cpp",
                     ["engine/math/vec3.h"])
        check(run([script, "--root", str(reversed_bottom)]) != 0,
              "module deps: core -> math reverses the bottom tier and fails")

        # content is the generic asset layer and depends only on core.
        impure_content = tmp / "impure_content"
        write_source(impure_content, "content/src/store.cpp",
                     ["engine/math/vec3.h"])
        check(run([script, "--root", str(impure_content)]) != 0,
              "module deps: content -> math breaks content purity and fails")

        # A private header is not a public surface, even downward.
        private_header = tmp / "private_header"
        write_source(private_header, "runtime/src/component_registry.h", [])
        write_source(private_header, "editor/src/inspector.cpp",
                     ["component_registry.h"])
        check(run([script, "--root", str(private_header)]) != 0,
              "module deps: including another module's private header fails")

        # Nor are the hooks a module gives its tests; its own sources
        # include them.
        foreign_hook = tmp / "foreign_hook"
        write_source(foreign_hook, "core/test_hooks/vfs_test_hooks.h", [])
        write_source(foreign_hook, "core/src/vfs.cpp", ["vfs_test_hooks.h"])
        check(run([script, "--root", str(foreign_hook)]) == 0,
              "module deps: a module's own test hooks are not a crossing")
        write_source(foreign_hook, "editor/src/inspector.cpp",
                     ["vfs_test_hooks.h"])
        code, out = run_captured([script, "--root", str(foreign_hook)])
        check(code != 0 and "from core/test_hooks" in out,
              "module deps: including another module's test hooks fails")

        # A relative path can climb out of the module while still
        # resolving next to the including file; the owner is decided by
        # where it lands, not by the include spelling.
        climbing = tmp / "climbing"
        write_source(climbing, "runtime/src/component_registry.h", [])
        write_source(climbing, "editor/src/inspector.cpp",
                     ["../../runtime/src/component_registry.h"])
        check(run([script, "--root", str(climbing)]) != 0,
              "module deps: a '..' path out of the module is still a crossing")

        # A same-named private header in the including module resolves
        # locally and is not a crossing.
        shadowed = tmp / "shadowed"
        write_source(shadowed, "runtime/src/pch.h", [])
        write_source(shadowed, "editor/src/pch.h", [])
        write_source(shadowed, "editor/src/panels.cpp", ["pch.h"])
        check(run([script, "--root", str(shadowed)]) == 0,
              "module deps: a module's own private header is not a crossing")

        # An angle-bracket first-party include names a module just as a
        # quoted one does, and must not bypass the direction rule.
        angled = tmp / "angled"
        write_source(angled, "scripting/src/vm.cpp",
                     ["engine/runtime/world.h"])
        (angled / "scripting" / "src" / "vm.cpp").write_text(
            "// Synthetic fixture for the module dependency gate.\n"
            "#include <engine/runtime/world.h>\n", encoding="utf-8")
        check(run([script, "--root", str(angled)]) != 0,
              "module deps: an angle-bracket first-party include is audited")

        # A hand-wired foreign include dir grants headers without
        # declaring the dependency. Each spelling below reaches the same
        # directory, so each must be judged the same way.
        def grant_case(name, lines, leaf="CMakeLists.txt"):
            case = tmp / name
            write_source(case, "editor/src/panels.cpp", [])
            target = case / "editor" / leaf
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(
                "# Synthetic fixture for the module dependency gate.\n"
                "engine_add_module_library(engine_editor\n"
                "    PRIVATE_INCLUDE_DIRS\n"
                + "".join(f"    {line}\n" for line in lines)
                + ")\n", encoding="utf-8")
            return case

        check(run([script, "--root", str(grant_case(
            "grant", ["${CMAKE_SOURCE_DIR}/runtime/include"]))]) != 0,
              "module deps: a hand-wired foreign include dir fails")
        check(run([script, "--root", str(grant_case(
            "grant_hooks", ["${CMAKE_SOURCE_DIR}/runtime/test_hooks"]))]) != 0,
              "module deps: another module's test hooks hand-wired fail")
        check(run([script, "--root", str(grant_case(
            "grant_project", ["${PROJECT_SOURCE_DIR}/runtime/include"]))]) != 0,
              "module deps: the PROJECT_SOURCE_DIR spelling fails too")
        check(run([script, "--root", str(grant_case(
            "grant_relative",
            ["${CMAKE_CURRENT_SOURCE_DIR}/../runtime/include"]))]) != 0,
              "module deps: the relative spelling fails too")
        # Nested, because a grant in a subdirectory is the same grant —
        # three lived in tools/asset_packer/CMakeLists.txt unseen.
        check(run([script, "--root", str(grant_case(
            "grant_nested", ["${CMAKE_SOURCE_DIR}/runtime/include"],
            leaf="sub/CMakeLists.txt"))]) != 0,
              "module deps: a grant in a nested CMakeLists fails")

        # Two more spellings of the same directory. CMake treats these as
        # identical to the flagged `../runtime/include`, so a verdict that
        # differs between them would be judging spelling, not location.
        check(run([script, "--root", str(grant_case(
            "grant_dot_relative", ["./../runtime/include"]))]) != 0,
              "module deps: a './..' spelling fails too")
        check(run([script, "--root", str(grant_case(
            "grant_through_subdir",
            ["sub/../../runtime/include"]))]) != 0,
              "module deps: a path through a subdirectory fails too")

        # CMake is whitespace-insensitive, so a line's verdict must not
        # depend on token order: an own-module directory listed first must
        # not excuse a foreign one after it.
        check(run([script, "--root", str(grant_case("grant_own_first", [
            "${CMAKE_SOURCE_DIR}/editor/include "
            "${CMAKE_SOURCE_DIR}/runtime/include",
        ]))]) != 0,
              "module deps: an own-module dir first does not excuse the rest "
              "of the line")

        # And every foreign grant on a line is reported, not just the
        # first — an under-reporting finding list invites the same
        # hand-enumeration error the allowlist already made once.
        code, output = run_captured([script, "--root", str(grant_case(
            "grant_two_foreign", [
                "${CMAKE_SOURCE_DIR}/runtime/include "
                "${CMAKE_SOURCE_DIR}/core/include",
            ]))])
        check(code != 0 and "runtime/include" in output
              and "core/include" in output,
              "module deps: both grants on one line are reported")

        # The other direction: a module's own include dir, in every
        # spelling, and a third-party variable, are not foreign grants.
        check(run([script, "--root", str(grant_case("grant_own", [
            "${CMAKE_CURRENT_SOURCE_DIR}/include",
            "${CMAKE_SOURCE_DIR}/editor/include",
            "${ENGINE_STB_INCLUDE_DIR}",
        ]))]) == 0,
              "module deps: a module's own and third-party dirs are not "
              "grants")
        # Same, all on one line, since the per-token filter is what makes
        # that safe now.
        check(run([script, "--root", str(grant_case("grant_own_same_line", [
            "${CMAKE_CURRENT_SOURCE_DIR}/include ./include ../editor/include",
        ]))]) == 0,
              "module deps: own-module dirs sharing a line are not grants")

        # The player runs a game without the editor (decision 0016): an
        # editor include is an upward edge, and a link to engine_editor
        # (check 6) is one too although no header names it.
        player_include = tmp / "player_include"
        write_source(player_include, "player/main.cpp",
                     ["engine/editor/editor.h"])
        check(run([script, "--root", str(player_include)]) != 0,
              "module deps: the player including an editor header fails")

        def link_case(name, module, line):
            case = tmp / name
            write_source(case, f"{module}/main.cpp", ["engine/runtime/world.h"])
            (case / module / "CMakeLists.txt").write_text(
                "# Synthetic fixture for the module dependency gate; the\n"
                "# player never links engine_editor.\n"
                f"{line}\n", encoding="utf-8")
            return case

        check(run([script, "--root", str(link_case(
            "player_links_editor", "player",
            "target_link_libraries(engine_player PRIVATE "
            "$<LINK_LIBRARY:WHOLE_ARCHIVE,engine_editor>)"))]) != 0,
              "module deps: the player linking engine_editor fails")
        check(run([script, "--root", str(link_case(
            "runtime_links_editor", "runtime",
            "engine_add_module_library(engine_runtime PUBLIC_DEPS "
            "engine_editor)"))]) != 0,
              "module deps: an upward link from runtime fails")
        check(run([script, "--root", str(link_case(
            "player_links_runtime", "player",
            "engine_add_executable_target(engine_player PRIVATE_DEPS "
            "engine_runtime engine_core)"))]) == 0,
              "module deps: the player linking the runtime passes, and a "
              "comment naming engine_editor is not a link")
        check(run([script, "--root", str(link_case(
            "app_links_editor", "app",
            "target_link_libraries(engine_editor_app PRIVATE "
            "$<LINK_LIBRARY:WHOLE_ARCHIVE,engine_editor>)"))]) == 0,
              "module deps: the editor app linking the editor passes")

        # Public-header dependency visibility (check 4). A module whose
        # public headers include another module's headers must declare
        # that dep PUBLIC; PRIVATE leaves consumers compiling through
        # somebody else's transitive usage requirements, which is how
        # engine_physics reached core through engine_math.
        def visibility_case(name, deps_lines, header_includes=None,
                            source_includes=None, body=None):
            case = tmp / name
            write_source(case, "physics/include/engine/physics/context.h",
                         header_includes
                         if header_includes is not None
                         else ["engine/core/entity.h"])
            if source_includes is not None:
                write_source(case, "physics/src/collider.cpp",
                             source_includes)
            lists_file = case / "physics" / "CMakeLists.txt"
            lists_file.parent.mkdir(parents=True, exist_ok=True)
            lists_file.write_text(
                "# Synthetic fixture for the module dependency gate.\n"
                + (body if body is not None else
                   "engine_add_module_library(engine_physics\n"
                   "    SOURCES\n"
                   "    src/collider.cpp\n"
                   "    PUBLIC_INCLUDE_DIRS\n"
                   "    ${CMAKE_CURRENT_SOURCE_DIR}/include\n"
                   + "".join(f"    {line}\n" for line in deps_lines)
                   + ")\n"),
                encoding="utf-8")
            return case

        check(run([script, "--root", str(visibility_case(
            "visibility_private", ["PRIVATE_DEPS", "engine_core"]))]) != 0,
              "module deps: a public header's dep declared PRIVATE fails")
        check(run([script, "--root", str(visibility_case(
            "visibility_absent", []))]) != 0,
              "module deps: a public header's undeclared dep fails")
        check(run([script, "--root", str(visibility_case(
            "visibility_public", ["PUBLIC_DEPS", "engine_core"]))]) == 0,
              "module deps: a public header's dep declared PUBLIC passes")
        # PUBLIC_DEPS is a section, so the entries after it all count —
        # a per-line reading would see only the keyword's own line.
        check(run([script, "--root", str(visibility_case(
            "visibility_public_section",
            ["PUBLIC_DEPS", "engine_math", "engine_core",
             "PRIVATE_DEPS", "engine_lua"]))]) == 0,
              "module deps: every entry in the PUBLIC_DEPS section counts")
        # PRIVATE is right when only the module's own sources include it.
        check(run([script, "--root", str(visibility_case(
            "visibility_private_source_only",
            ["PRIVATE_DEPS", "engine_core"],
            header_includes=[],
            source_includes=["engine/core/entity.h"]))]) == 0,
              "module deps: a dep only src/ includes may stay PRIVATE")
        # The raw spelling of the same property.
        check(run([script, "--root", str(visibility_case(
            "visibility_raw_link", [], body=(
                "engine_add_module_library(engine_physics\n"
                "    SOURCES src/collider.cpp\n"
                ")\n"
                "target_link_libraries(engine_physics PUBLIC engine_core)\n"
            )))]) == 0,
              "module deps: target_link_libraries PUBLIC declares it too")
        check(run([script, "--root", str(visibility_case(
            "visibility_raw_link_private", [], body=(
                "engine_add_module_library(engine_physics\n"
                "    SOURCES src/collider.cpp\n"
                ")\n"
                "target_link_libraries(engine_physics PRIVATE engine_core)\n"
            )))]) != 0,
              "module deps: target_link_libraries PRIVATE does not")
        # INTERFACE propagates usage requirements to consumers exactly as
        # PUBLIC does, and on a header-only target it is the ONLY spelling
        # CMake accepts — flagging it would name a remedy CMake rejects.
        header_only = tmp / "visibility_interface"
        write_source(header_only, "math/include/engine/math/vec.h",
                     ["engine/core/entity.h"])
        lists_file = header_only / "math" / "CMakeLists.txt"
        lists_file.parent.mkdir(parents=True, exist_ok=True)
        lists_file.write_text(
            "# Synthetic fixture for the module dependency gate.\n"
            "add_library(engine_math INTERFACE)\n"
            "target_link_libraries(engine_math INTERFACE engine_core)\n",
            encoding="utf-8")
        check(run([script, "--root", str(header_only)]) == 0,
              "module deps: an INTERFACE target's dep is declared publicly")
        # A commented-out declaration declares nothing, and prose naming
        # a target must not be read as a declaration either.
        check(run([script, "--root", str(visibility_case(
            "visibility_commented", [], body=(
                "engine_add_module_library(engine_physics\n"
                "    SOURCES src/collider.cpp\n"
                "    # PUBLIC_DEPS engine_core\n"
                ")\n"
            )))]) != 0,
              "module deps: a commented-out PUBLIC_DEPS declares nothing")
        # Another target's deps in the same file say nothing about the
        # module's own library.
        check(run([script, "--root", str(visibility_case(
            "visibility_other_target", [], body=(
                "engine_add_module_library(engine_physics\n"
                "    SOURCES src/collider.cpp\n"
                ")\n"
                "engine_add_module_library(engine_physics_tool\n"
                "    SOURCES src/tool.cpp\n"
                "    PUBLIC_DEPS engine_core\n"
                ")\n"
            )))]) != 0,
              "module deps: another target's PUBLIC_DEPS does not count")
        # An edge the graph forbids outright belongs to check 1, which
        # says to delete it — not to check 4, which would say to declare
        # it. One finding, not two contradictory ones.
        forbidden = tmp / "visibility_forbidden"
        write_source(forbidden, "scripting/include/engine/scripting/vm.h",
                     ["engine/runtime/world.h"])
        code, output = run_captured([script, "--root", str(forbidden)])
        check(code != 0 and "PUBLIC dep" not in output,
              "module deps: a forbidden edge is reported as direction only")

    # The real tree: green today, and the allowlist is load-bearing.
    spec = importlib.util.spec_from_file_location(
        "check_module_deps", TOOLS / "check_module_deps.py")
    deps = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(deps)

    argv = sys.argv
    sys.argv = ["check_module_deps.py"]
    try:
        check(deps.main() == 0,
              "module deps: this checkout passes with its tracked allowlist")

        # Dropping an entry must turn the site it excused red, which is
        # what makes the gate red on the base revision of each #309/#310
        # fix rather than merely documenting the debt.
        excused = ("editor/src/editor_component_registry.h",
                   "component_registry.h")
        reason = deps.KNOWN_VIOLATIONS.pop(excused)
        check(deps.main() != 0,
              "module deps: an unexcused tracked violation fails the gate")
        deps.KNOWN_VIOLATIONS[excused] = reason

        # And an entry that excuses nothing must fail too, so the list
        # can only shrink as the migration lands.
        stale = ("scripting/src/nothing_here.cpp", "engine/runtime/world.h")
        deps.KNOWN_VIOLATIONS[stale] = "stale fixture"
        check(deps.main() != 0,
              "module deps: a stale allowlist entry fails the gate")
        del deps.KNOWN_VIOLATIONS[stale]

        check(deps.main() == 0,
              "module deps: the allowlist is restored and the gate is green")
    finally:
        sys.argv = argv

    # ENGINE_HELPER_KEYWORDS mirrors the library helpers' signatures, and
    # drift fails OPEN: tokens_in_section treats an unknown keyword as a
    # section value, so a keyword added to a helper and written after
    # PUBLIC_DEPS would silently join the declared-PUBLIC set and hide a
    # real under-declaration. Assert the mirror against the source.
    helpers = (TOOLS.parent / "cmake" / "EngineHelpers.cmake").read_text(
        encoding="utf-8")
    declared_keywords = set()
    for helper in ("engine_add_module_library", "engine_add_header_library"):
        body = helpers.split(f"function({helper} target)", 1)[1]
        body = body.split("endfunction()", 1)[0]
        for kind in ("oneValueArgs", "multiValueArgs"):
            match = re.search(rf"set\({kind}([^)]*)\)", body)
            if match is not None:
                declared_keywords |= set(match.group(1).split())
    check(declared_keywords == set(deps.ENGINE_HELPER_KEYWORDS),
          "module deps: ENGINE_HELPER_KEYWORDS matches the helper signatures "
          f"(helpers declare {sorted(declared_keywords)}, gate knows "
          f"{sorted(deps.ENGINE_HELPER_KEYWORDS)})")


def write_pin_fixture(root, cmake_body=None, workflow_body=None):
    """Plants a minimal tree with one CMake listfile and one workflow."""
    root.mkdir(parents=True, exist_ok=True)
    if cmake_body is not None:
        (root / "CMakeLists.txt").write_text(
            "# Synthetic fixture for the dependency pin gate.\n" + cmake_body,
            encoding="utf-8")
    if workflow_body is not None:
        workflows = root / ".github" / "workflows"
        workflows.mkdir(parents=True, exist_ok=True)
        (workflows / "ci.yml").write_text(
            "# Synthetic fixture for the dependency pin gate.\n"
            + workflow_body, encoding="utf-8")
    return root


PIN_SHA = "0123456789abcdef0123456789abcdef01234567"


def test_dependency_pin_gate():
    """The pin gate (issue #352) must accept only content-addressed
    FetchContent declarations and SHA-pinned action references, ignore
    what it should not audit, and hold its allowlist to exactly today's
    mutable action tags."""
    script = str(TOOLS / "check_dependency_pins.py")

    def declare(tag_line):
        return ("include(FetchContent)\n"
                "FetchContent_Declare(\n"
                "    dep\n"
                "    GIT_REPOSITORY https://example.invalid/dep.git\n"
                f"{tag_line}"
                ")\n")

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)

        check(run([script, "--root", str(write_pin_fixture(
            tmp / "clean", declare(f"    GIT_TAG {PIN_SHA} # v1.2\n"),
            f"    steps:\n      - uses: actions/checkout@{PIN_SHA} # v6\n"
        ))]) == 0,
              "pins: a SHA-pinned tree passes")
        check(run([script, "--root", str(write_pin_fixture(
            tmp / "tag", declare("    GIT_TAG v1.2\n")))]) != 0,
              "pins: a GIT_TAG naming a tag fails")
        check(run([script, "--root", str(write_pin_fixture(
            tmp / "variable", declare("    GIT_TAG ${DEP_TAG}\n")))]) != 0,
              "pins: a GIT_TAG naming a variable fails")
        check(run([script, "--root", str(write_pin_fixture(
            tmp / "missing", declare("")))]) != 0,
              "pins: a git declaration with no GIT_TAG fails")
        check(run([script, "--root", str(write_pin_fixture(
            tmp / "commented", declare(f"    # GIT_TAG {PIN_SHA}\n")))]) != 0,
              "pins: a commented-out GIT_TAG is not a pin")
        check(run([script, "--root", str(write_pin_fixture(
            tmp / "quoted", declare(f'    GIT_TAG "{PIN_SHA}"\n')))]) == 0,
              "pins: a quoted SHA is still a SHA")
        check(run([script, "--root", str(write_pin_fixture(
            tmp / "url_unhashed",
            "FetchContent_Declare(dep URL https://example.invalid/d.zip)\n"
        ))]) != 0,
              "pins: a URL download without URL_HASH fails")
        check(run([script, "--root", str(write_pin_fixture(
            tmp / "url_hashed",
            "FetchContent_Declare(dep URL https://example.invalid/d.zip\n"
            f"    URL_HASH SHA256={PIN_SHA}{PIN_SHA[:24]})\n"))]) == 0,
              "pins: a URL download with a literal SHA256 URL_HASH passes")
        check(run([script, "--root", str(write_pin_fixture(
            tmp / "url_sha1",
            "FetchContent_Declare(dep URL https://example.invalid/d.zip\n"
            f"    URL_HASH SHA1={PIN_SHA})\n"))]) == 0,
              "pins: a literal SHA1 URL_HASH of SHA1's length passes")
        # A hash the build can re-key from outside the commit is no pin:
        # a variable, a generator expression, a digest of the wrong
        # length, or an algorithm CMake does not know.
        check(run([script, "--root", str(write_pin_fixture(
            tmp / "url_variable",
            "FetchContent_Declare(dep URL https://example.invalid/d.zip\n"
            "    URL_HASH ${DEP_HASH})\n"))]) != 0,
              "pins: a URL_HASH naming a variable fails")
        check(run([script, "--root", str(write_pin_fixture(
            tmp / "url_genex",
            "FetchContent_Declare(dep URL https://example.invalid/d.zip\n"
            "    URL_HASH SHA256=$<TARGET_PROPERTY:dep,HASH>)\n"))]) != 0,
              "pins: a URL_HASH carrying a generator expression fails")
        check(run([script, "--root", str(write_pin_fixture(
            tmp / "url_short",
            "FetchContent_Declare(dep URL https://example.invalid/d.zip\n"
            f"    URL_HASH SHA256={PIN_SHA})\n"))]) != 0,
              "pins: a SHA256 URL_HASH with a SHA1-length digest fails")
        check(run([script, "--root", str(write_pin_fixture(
            tmp / "url_algorithm",
            "FetchContent_Declare(dep URL https://example.invalid/d.zip\n"
            f"    URL_HASH CRC32={PIN_SHA[:8]})\n"))]) != 0,
              "pins: a URL_HASH algorithm CMake does not accept fails")
        check(run([script, "--root", str(write_pin_fixture(
            tmp / "source_dir",
            "FetchContent_Declare(dep SOURCE_DIR ${CMAKE_SOURCE_DIR}/x)\n"
        ))]) == 0,
              "pins: a declaration that downloads nothing is not audited")

        # A build tree's fetched CMake files are not this repository's
        # declarations, whatever they pin.
        build_tree = write_pin_fixture(tmp / "build_tree",
                                       declare(f"    GIT_TAG {PIN_SHA}\n"))
        write_pin_fixture(build_tree / "build" / "_deps" / "x-src",
                          declare("    GIT_TAG main\n"))
        check(run([script, "--root", str(build_tree)]) == 0,
              "pins: fetched dependencies under build/ are skipped")

        # Actions: the mutable tag is the finding; a local action and a
        # commented-out step are not references the runner resolves.
        check(run([script, "--root", str(write_pin_fixture(
            tmp / "action_tag", workflow_body=(
                "    steps:\n      - uses: actions/checkout@v6\n")))]) != 0,
              "pins: an action referenced by tag fails outside the allowlist")
        check(run([script, "--root", str(write_pin_fixture(
            tmp / "action_none", workflow_body=(
                "    steps:\n      - uses: actions/checkout\n")))]) != 0,
              "pins: an action with no version reference fails")
        check(run([script, "--root", str(write_pin_fixture(
            tmp / "action_ok", workflow_body=(
                "    steps:\n"
                "      - uses: ./.github/actions/local\n"
                "      # - uses: actions/checkout@v6\n"
                f"      - uses: 'actions/checkout@{PIN_SHA}'\n"
                "        with:\n          fetch-depth: 0\n")))]) == 0,
              "pins: local, commented-out, and SHA-pinned actions pass")

        # Composite actions: a workflow that reaches a remote action
        # through a local composite manifest runs it with the same
        # privileges, so the manifest is audited like a workflow, however
        # deep under .github/actions/ it sits.
        def write_composite(root, reference):
            write_pin_fixture(root, workflow_body=(
                "    steps:\n      - uses: ./.github/actions/nested/setup\n"))
            action = root / ".github" / "actions" / "nested" / "setup"
            action.mkdir(parents=True, exist_ok=True)
            (action / "action.yml").write_text(
                "name: setup\nruns:\n  using: composite\n  steps:\n"
                f"    - uses: {reference}\n", encoding="utf-8")
            return root

        check(run([script, "--root", str(write_composite(
            tmp / "composite_tag", "actions/checkout@v6"))]) != 0,
              "pins: a mutable tag inside a composite action fails")
        check(run([script, "--root", str(write_composite(
            tmp / "composite_sha", f"actions/checkout@{PIN_SHA} # v6"))]) == 0,
              "pins: a SHA-pinned composite action step passes")

    # The real tree: green today, and the allowlist is load-bearing in
    # both directions: it is empty (every reference is pinned), so a
    # mutable reference fails unless an entry excuses it, and an entry
    # that excuses nothing fails.
    spec = importlib.util.spec_from_file_location(
        "check_dependency_pins", TOOLS / "check_dependency_pins.py")
    pins = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(pins)

    argv = sys.argv
    sys.argv = ["check_dependency_pins.py"]
    try:
        check(pins.main() == 0,
              "pins: this checkout passes the gate")
        check(not pins.KNOWN_UNPINNED_ACTIONS,
              "pins: this checkout has no allowlisted mutable action tags")

        stale = "example/nothing@v0"
        pins.KNOWN_UNPINNED_ACTIONS[stale] = "stale fixture"
        check(pins.main() != 0,
              "pins: a stale allowlist entry fails the gate")
        del pins.KNOWN_UNPINNED_ACTIONS[stale]

        check(pins.main() == 0,
              "pins: the allowlist is restored and the gate is green")
    finally:
        sys.argv = argv


def write_attribute_fixture(root, attributes, tracked):
    """A throwaway git work tree with the given .gitattributes text and
    the given tracked files staged (no commit or identity needed)."""
    root.mkdir(parents=True, exist_ok=True)
    subprocess.run(["git", "-C", str(root), "init", "-q"], check=True,
                   capture_output=True)
    if attributes is not None:
        (root / ".gitattributes").write_text(attributes, encoding="utf-8")
    for relative in tracked:
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"x\n")
    subprocess.run(["git", "-C", str(root), "add", "-A"], check=True,
                   capture_output=True)
    return root


def write_identity_fixture(root, files, untracked=None):
    """A throwaway git work tree carrying a copy of the real asset type
    table (the gate reads its suffixes from there) plus the given staged
    files, each a {relative path: contents} pair. `untracked` files are
    written after staging, so they are present on disk and not tracked —
    the shape a .gitignore rule produces."""
    root.mkdir(parents=True, exist_ok=True)
    subprocess.run(["git", "-C", str(root), "init", "-q"], check=True,
                   capture_output=True)
    table = REPO / "content" / "include" / "engine" / "content" / \
        "asset_type_table.h"
    destination = root / "content" / "include" / "engine" / "content"
    destination.mkdir(parents=True, exist_ok=True)
    (destination / "asset_type_table.h").write_text(
        table.read_text(encoding="utf-8"), encoding="utf-8")
    for relative, contents in files.items():
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(contents, encoding="utf-8")
    subprocess.run(["git", "-C", str(root), "add", "-A"], check=True,
                   capture_output=True)
    for relative, contents in (untracked or {}).items():
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(contents, encoding="utf-8")
    return root


def sidecar_text(guid):
    """A minimal valid sidecar document claiming `guid`."""
    return '{"schemaVersion": 1, "guid": "%s"}\n' % guid


def cook_stamp_text(guid, outputs):
    """A cook stamp claiming `outputs`, each path relative to the stamp,
    in the ASSET plus OUTPUT shape the packer writes."""
    lines = ["SCHEMA 5", "TOOL_VERSION 4", "SOURCE_HASH 0123456789abcdef",
             "SOURCE_GUID %s" % guid]
    for index, relative in enumerate(outputs):
        lines.append("OUTPUT %016x %s" % (index + 1, relative))
        lines.append("ASSET %016x %s" % (index + 1, relative))
    return "\n".join(lines) + "\n"


def test_asset_identity_gate():
    """The identity gate must fail an identity-bearing asset with no
    committed sidecar, two sidecars claiming one GUID (naming every
    colliding path and picking no winner), two tracked paths that differ
    only by case, and a tracked cooked output no tracked cook stamp claims
    (issue #631); and pass on this checkout."""
    script = str(TOOLS / "check_asset_identity.py")
    one = "11111111-1111-4111-8111-111111111111"
    two = "22222222-2222-4222-8222-222222222222"

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)

        check(run([script, "--root", str(write_identity_fixture(
            tmp / "clean", {
                "samples/island/assets/props/coin.gltf": "x\n",
                "samples/island/assets/props/coin.gltf.meta": sidecar_text(one),
                "samples/island/assets/scripts/hop.lua": "x\n",
                "samples/island/assets/scripts/hop.lua.meta": sidecar_text(two),
                # A cooked output owns no identity of its own, so it needs
                # no sidecar and must not be reported as missing one — but
                # it does need the stamp that says whose output it is.
                "samples/island/assets/props/coin.mesh": "x\n",
                "samples/island/assets/props/coin.mesh.cookstamp":
                    cook_stamp_text(one, ["coin.mesh"]),
            }))]) == 0,
              "identity: every source with a committed sidecar passes")

        # Issue #1093: a stamp keyed to the host that cooked it is stale on
        # every other OS, so each cook there rewrites it; the neutral tag
        # passes.
        def platform_fixture(name, platform):
            stamp = cook_stamp_text(one, ["coin.mesh"]).replace(
                "SOURCE_GUID", "PLATFORM %s\nSOURCE_GUID" % platform)
            return write_identity_fixture(tmp / name, {
                "samples/island/assets/props/coin.gltf": "x\n",
                "samples/island/assets/props/coin.gltf.meta": sidecar_text(one),
                "samples/island/assets/props/coin.mesh": "x\n",
                "samples/island/assets/props/coin.mesh.cookstamp": stamp,
            })
        check(run([script, "--root", str(platform_fixture("neutral", "Any"))])
              == 0, "identity: a stamp keyed to no platform passes")
        completed = subprocess.run(
            [sys.executable, script, "--root",
             str(platform_fixture("hostkeyed", "Linux"))],
            capture_output=True, text=True)
        check(completed.returncode != 0,
              "identity: a committed stamp keyed to a host fails")
        check("PLATFORM Linux" in completed.stdout,
              "identity: the finding names the platform the stamp is keyed to")

        # Issue #631: the stamp is on the machine that cooked it and in no
        # clone, so the output's identity is unnameable everywhere else.
        orphan = write_identity_fixture(
            tmp / "orphan", {
                "samples/island/assets/props/coin.gltf": "x\n",
                "samples/island/assets/props/coin.gltf.meta": sidecar_text(one),
                "samples/island/assets/props/coin.mesh": "x\n",
            },
            untracked={
                "samples/island/assets/props/coin.mesh.cookstamp":
                    cook_stamp_text(one, ["coin.mesh"]),
            })
        completed = subprocess.run(
            [sys.executable, script, "--root", str(orphan)],
            capture_output=True, text=True)
        check(completed.returncode != 0,
              "identity: a cooked output whose stamp is untracked fails")
        check("coin.mesh.cookstamp" in completed.stdout,
              "identity: the orphan finding names the untracked stamp")

        check(run([script, "--root", str(write_identity_fixture(
            tmp / "nostamp", {
                "samples/island/assets/props/coin.gltf": "x\n",
                "samples/island/assets/props/coin.gltf.meta": sidecar_text(one),
                "samples/island/assets/props/coin.mesh": "x\n",
            }))]) != 0,
              "identity: a cooked output with no stamp at all fails")

        # A stamp's claims resolve against the stamp's own directory, so a
        # like-named claim one directory over must not cover this output.
        check(run([script, "--root", str(write_identity_fixture(
            tmp / "elsewhere", {
                "samples/island/assets/props/coin.gltf": "x\n",
                "samples/island/assets/props/coin.gltf.meta": sidecar_text(one),
                "samples/island/assets/props/coin.mesh": "x\n",
                "samples/island/assets/other/coin.mesh.cookstamp":
                    cook_stamp_text(one, ["coin.mesh"]),
            }))]) != 0,
              "identity: a stamp in another directory claims nothing here")

        # A stamp claims its siblings too, so one stamp covers the whole
        # kit a single source cooked into.
        check(run([script, "--root", str(write_identity_fixture(
            tmp / "siblings", {
                "samples/island/assets/hero.gltf": "x\n",
                "samples/island/assets/hero.gltf.meta": sidecar_text(one),
                "samples/island/assets/hero.mesh": "x\n",
                "samples/island/assets/hero.skel": "x\n",
                "samples/island/assets/hero.idle.anim": "x\n",
                "samples/island/assets/hero.mesh.cookstamp": cook_stamp_text(
                    one, ["hero.mesh", "hero.skel", "hero.idle.anim"]),
            }))]) == 0,
              "identity: one stamp claiming its whole cooked kit passes")

        check(run([script, "--root", str(write_identity_fixture(
            tmp / "missing", {
                "samples/island/assets/props/coin.gltf": "x\n",
            }))]) != 0,
              "identity: a source with no sidecar fails")

        duplicate = write_identity_fixture(tmp / "duplicate", {
            "samples/island/assets/props/coin.gltf": "x\n",
            "samples/island/assets/props/coin.gltf.meta": sidecar_text(one),
            "samples/island/assets/props/gem.gltf": "x\n",
            "samples/island/assets/props/gem.gltf.meta": sidecar_text(one),
        })
        completed = subprocess.run(
            [sys.executable, script, "--root", str(duplicate)],
            capture_output=True, text=True)
        check(completed.returncode != 0,
              "identity: two sidecars claiming one GUID fail")
        check(("coin.gltf.meta" in completed.stdout) and
              ("gem.gltf.meta" in completed.stdout),
              "identity: a duplicate names every colliding path")

        across = write_identity_fixture(tmp / "across_roots", {
            "samples/island/assets/props/coin.gltf": "x\n",
            "samples/island/assets/props/coin.gltf.meta": sidecar_text(one),
            "engine_assets/triangle.glb": "x\n",
            "engine_assets/triangle.glb.meta": sidecar_text(one),
        })
        check(run([script, "--root", str(across)]) != 0,
              "identity: a GUID claimed in both the game's and the engine's "
              "content fails, since both are catalogued together")
        unsidecared = write_identity_fixture(tmp / "engine_no_sidecar", {
            "engine_assets/triangle.glb": "x\n",
        })
        check(run([script, "--root", str(unsidecared)]) != 0,
              "identity: engine content without a sidecar fails too")

        collision = write_identity_fixture(tmp / "case", {
            "samples/island/assets/props/coin.gltf": "x\n",
            "samples/island/assets/props/coin.gltf.meta": sidecar_text(one),
            "samples/island/assets/props/Coin.gltf": "x\n",
            "samples/island/assets/props/Coin.gltf.meta": sidecar_text(two),
        })
        # A case-insensitive filesystem cannot hold the pair, so the case
        # is only meaningful where it can; skipping beats a false pass.
        if (collision / "assets" / "props" / "Coin.gltf").exists() and \
                (collision / "assets" / "props" / "coin.gltf").read_text(
                    encoding="utf-8") == "x\n":
            tracked = subprocess.run(
                ["git", "-C", str(collision), "ls-files"],
                capture_output=True, text=True, check=True).stdout
            if ("samples/island/assets/props/Coin.gltf" in tracked) and \
                    ("samples/island/assets/props/coin.gltf" in tracked):
                check(run([script, "--root", str(collision)]) != 0,
                      "identity: paths differing only by case fail")

        check_checkout([script], "identity: this checkout passes")


SURFACE_COOK_SETS = '{}, {"PBR_FULL"}'

# The engine's variant defines as shader_defines.h names them: constant,
# define and the stages it changes.
VARIANT_DEFINES = [("kSkinnedDefine", "SKINNED", "Vertex"),
                   ("kPbrFullDefine", "PBR_FULL", "Fragment"),
                   ("kToonDefine", "ENGINE_SHADING_TOON", "Fragment"),
                   ("kUnlitDefine", "ENGINE_SHADING_UNLIT", "Fragment")]


def write_variant_fixture(root, models, rows, variants,
                          surface_sets=SURFACE_COOK_SETS,
                          vertex_variants=(["SKINNED"],),
                          defines=VARIANT_DEFINES):
    """A tree with just the files the shader-variant gate reads: the
    engine's defines, the ShadingModel enum, the engine's variant table and
    its authored-surface requests, the cook manifest, and the surface cook's
    variant list."""
    header = root / "renderer" / "include" / "engine" / "renderer"
    header.mkdir(parents=True, exist_ok=True)
    enumerators = ", ".join("%s = %dU" % (name, index)
                            for index, name in enumerate(models))
    (header / "material.h").write_text(
        "enum class ShadingModel : std::uint8_t { %s };\n" % enumerators,
        encoding="utf-8")

    source = root / "renderer" / "src"
    source.mkdir(parents=True, exist_ok=True)
    (source / "shader_defines.h").write_text(
        "".join('inline constexpr ShaderDefine %s{"%s", "1",\n'
                '    ShaderStages::%s};\n' % define for define in defines),
        encoding="utf-8")
    table = ",\n".join(
        '        {ShadingModel::%s, &%s, "%s"}' % (model, define,
                                                   model.lower())
        for model, define in rows)
    (source / "forward_programs.cpp").write_text(
        "    const ModelVariant kModelVariants[] = {\n%s};\n" % table +
        "  load_authored_variant(programs, surfacePath, nullptr);\n"
        "  load_authored_variant(programs, surfacePath, &kSkinnedDefine);\n",
        encoding="utf-8")
    packer = root / "tools" / "asset_packer"
    packer.mkdir(parents=True, exist_ok=True)
    (packer / "surface_importer.cpp").write_text(
        "std::vector<std::vector<std::string>> surface_variants() {\n"
        "  return {%s};\n}\n" % surface_sets, encoding="utf-8")

    manifest = root / "engine_assets" / "shaders" / "bgfx"
    manifest.mkdir(parents=True, exist_ok=True)
    (manifest / "shaders.manifest").write_text(
        json.dumps({"shaders": [
            {"source": "pbr_skinned.vs.sc", "type": "vertex",
             "output": "pbr.vert", "variants": list(vertex_variants)},
            {"source": "pbr.fs.sc", "type": "fragment",
             "output": "pbr.frag", "variants": variants}]}),
        encoding="utf-8")
    return root


def test_shader_variant_gate():
    """The shader-variant gate must fail when the engine can request a
    define set the manifest does not cook, when a shading model has no row
    in the variant table at all (#635/#615), and when a variant is cooked
    that no program can ask for, which is a copy of another under a second
    name (#479). It must pass on this checkout."""
    script = str(TOOLS / "check_shader_variants.py")
    every = [[], ["PBR_FULL"],
             ["ENGINE_SHADING_TOON"], ["ENGINE_SHADING_TOON", "PBR_FULL"],
             ["ENGINE_SHADING_UNLIT"], ["ENGINE_SHADING_UNLIT", "PBR_FULL"]]
    rows = [("Toon", "kToonDefine"), ("Unlit", "kUnlitDefine")]

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)

        check(run([script, "--root", str(write_variant_fixture(
            tmp / "clean", ["Pbr", "Toon", "Unlit"], rows, every))]) == 0,
              "variants: every requestable set cooked passes")

        # PBR_FULL is chosen at runtime by the sampler budget, so cooking
        # only one form of a model's set leaves a device without its program.
        check(run([script, "--root", str(write_variant_fixture(
            tmp / "half", ["Pbr", "Toon", "Unlit"], rows,
            [v for v in every if v != ["ENGINE_SHADING_TOON", "PBR_FULL"]]
            ))]) != 0,
              "variants: a model cooked without its PBR_FULL form fails")

        missing = write_variant_fixture(
            tmp / "missing", ["Pbr", "Toon", "Unlit"], rows,
            [v for v in every if "ENGINE_SHADING_UNLIT" not in v])
        completed = subprocess.run(
            [sys.executable, script, "--root", str(missing)],
            capture_output=True, text=True)
        check(completed.returncode != 0,
              "variants: an uncooked model define fails")
        check("ENGINE_SHADING_UNLIT" in completed.stdout,
              "variants: the finding names the uncooked define")

        # A model in the enum with no variant-table row loads no program of
        # its own, which is the same gap one layer earlier.
        untabled = write_variant_fixture(
            tmp / "untabled", ["Pbr", "Toon", "Unlit", "Sketch"], rows,
            every)
        completed = subprocess.run(
            [sys.executable, script, "--root", str(untabled)],
            capture_output=True, text=True)
        check(completed.returncode != 0,
              "variants: a model with no variant-table row fails")
        check("Sketch" in completed.stdout,
              "variants: the finding names the untabled model")

        # A surface's program is asked for with and without PBR_FULL, so a
        # surface cook missing one leaves a device without it.
        uncooked = write_variant_fixture(
            tmp / "surface", ["Pbr", "Toon", "Unlit"], rows, every, "{}")
        completed = subprocess.run(
            [sys.executable, script, "--root", str(uncooked)],
            capture_output=True, text=True)
        check(completed.returncode != 0,
              "variants: a surface cook missing a requested set fails")
        check('"PBR_FULL"' in completed.stdout,
              "variants: the finding names the uncooked surface set")

        # A sibling of the surface's program that changes its fragment too
        # is asked for as a variant of that fragment.
        masked = write_variant_fixture(
            tmp / "sibling", ["Pbr", "Toon", "Unlit"], rows, every,
            defines=[("kSkinnedDefine", "SKINNED", "Both")] +
            VARIANT_DEFINES[1:])
        completed = subprocess.run(
            [sys.executable, script, "--root", str(masked)],
            capture_output=True, text=True)
        check((completed.returncode != 0) and
              ('"PBR_FULL-SKINNED"' in completed.stdout),
              "variants: a surface sibling's fragment define must be cooked")

        # A define its stage does not read makes a second copy of another
        # variant, which nothing looks up.
        copies = [
            ("a fragment cooked with a vertex define",
             dict(variants=every + [["SKINNED"]]), "pbr.fs.sc"),
            ("a vertex stage cooked with a fragment define",
             dict(vertex_variants=(["SKINNED"], ["PBR_FULL", "SKINNED"])),
             "pbr_skinned.vs.sc"),
            ("a surface cooked with a vertex define",
             dict(surface_sets='{}, {"PBR_FULL"}, {"SKINNED"}'),
             "surface_variants()"),
            ("a variant with a define the engine does not have",
             dict(variants=every + [["ENGINE_SHADING_CLOTH"]]),
             "ENGINE_SHADING_CLOTH")]
        for index, (what, lists, named) in enumerate(copies):
            fixture = dict(models=["Pbr", "Toon", "Unlit"], rows=rows,
                           variants=every)
            fixture.update(lists)
            completed = subprocess.run(
                [sys.executable, script, "--root", str(write_variant_fixture(
                    tmp / ("copy%d" % index), **fixture))],
                capture_output=True, text=True)
            check((completed.returncode != 0) and
                  (named in completed.stdout),
                  "variants: %s fails, named" % what)

        # A define nothing is cooked with fails every program that asks for
        # it, whichever pass that is.
        completed = subprocess.run(
            [sys.executable, script, "--root", str(write_variant_fixture(
                tmp / "nowhere", ["Pbr", "Toon", "Unlit"], rows, every,
                vertex_variants=([],)))],
            capture_output=True, text=True)
        check((completed.returncode != 0) and
              ("SKINNED" in completed.stdout),
              "variants: a define no source is cooked with fails")

        # The default model is what everything else falls back to, so it
        # needs no define and no row.
        check(run([script, "--root", str(write_variant_fixture(
            tmp / "default_only", ["Pbr"], rows, every))]) == 0,
              "variants: the default model needs no define of its own")

    check_checkout([script], "variants: this checkout passes")


def test_content_attributes_gate():
    """The attributes gate (issue #590) must hold every tracked
    content-hashed file to `text` unset, accept both `-text` and the
    `binary` macro, ignore untracked and unhashed files, fail when git
    cannot answer, and pass on this checkout."""
    script = str(TOOLS / "check_content_attributes.py")

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)

        check(run([script, "--root", str(write_attribute_fixture(
            tmp / "clean", "*.gltf -text\n*.mesh binary\n*.cookmeta -text\n",
            ["props/coin.gltf", "props/coin.mesh",
             "props/coin.mesh.cookmeta", "scene.json"]))]) == 0,
              "attributes: -text and binary marks on every hashed file pass")

        check(run([script, "--root", str(write_attribute_fixture(
            tmp / "missing", "*.mesh binary\n",
            ["props/coin.gltf", "props/coin.mesh"]))]) != 0,
              "attributes: a hashed suffix with no attribute fails")

        check(run([script, "--root", str(write_attribute_fixture(
            tmp / "no_file", None, ["props/coin.gltf"]))]) != 0,
              "attributes: a tree without .gitattributes fails")

        check(run([script, "--root", str(write_attribute_fixture(
            tmp / "marked_text", "*.gltf text\n", ["props/coin.gltf"]))]) != 0,
              "attributes: a hashed file marked text fails")

        check(run([script, "--root", str(write_attribute_fixture(
            tmp / "sidecar", "*.gltf -text\n*.json -text\n*.cookmeta text\n",
            ["props/coin.gltf", "props/coin.mesh.cookmeta"]))]) != 0,
              "attributes: a later text mark on a sidecar suffix fails")

        untracked = write_attribute_fixture(
            tmp / "untracked", "*.gltf -text\n", ["props/coin.gltf"])
        (untracked / "stray.mesh").write_bytes(b"x\n")
        check(run([script, "--root", str(untracked)]) == 0,
              "attributes: an untracked hashed file is not audited")

        plain = tmp / "plain"
        plain.mkdir()
        check(run([script, "--root", str(plain)]) != 0,
              "attributes: a directory that is not a work tree fails")

    check(run([script, "--root", str(TOOLS.parent)]) == 0,
          "attributes: this checkout passes the gate")


def write_timing_fixture(root, relative, body):
    """Plants one test source at `relative` under a synthetic tree root."""
    path = root / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("// Synthetic fixture for the test timing gate.\n" + body,
                    encoding="utf-8")
    return root


def test_test_timing_gate():
    """The timing gate (issue #354) must reject an unclassified clock read
    in a functional test, accept a read classified by a marker on its own
    line or within the two lines above it, reject a marker with no read
    beside it, ignore benchmark sources and sleeps, and pass this
    checkout."""
    script = str(TOOLS / "check_test_timing.py")
    read = "  const auto t = std::chrono::steady_clock::now();\n"

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)

        check(run([script, "--root", str(write_timing_fixture(
            tmp / "unmarked", "tests/unit/a_test.cpp", read))]) != 0,
              "timing: an unclassified clock read in a unit test fails")
        check(run([script, "--root", str(write_timing_fixture(
            tmp / "alias", "tests/integration/a_test.cpp",
            "using Clock = std::chrono::high_resolution_clock;\n"
            "  const auto t = Clock::now();\n"))]) != 0,
              "timing: a read through a clock alias fails")
        check(run([script, "--root", str(write_timing_fixture(
            tmp / "same_line", "tests/unit/a_test.cpp",
            "  const auto t = std::chrono::steady_clock::now();"
            " // wall-clock: diagnostic\n"))]) == 0,
              "timing: a same-line marker classifies the read")
        check(run([script, "--root", str(write_timing_fixture(
            tmp / "above", "tests/unit/a_test.cpp",
            "  // wall-clock: harness-timeout\n"
            "  auto deadline =\n"
            "      std::chrono::steady_clock::now() + timeout;\n"))]) == 0,
              "timing: a marker two lines above classifies the read")
        check(run([script, "--root", str(write_timing_fixture(
            tmp / "too_far", "tests/unit/a_test.cpp",
            "  // wall-clock: harness-timeout\n"
            "  int a = 0;\n"
            "  int b = 0;\n"
            + read))]) != 0,
              "timing: a marker outside the two-line window classifies "
              "nothing (both the read and the marker are findings)")
        check(run([script, "--root", str(write_timing_fixture(
            tmp / "stale", "tests/unit/a_test.cpp",
            "  // wall-clock: diagnostic\n  int a = 0;\n"))]) != 0,
              "timing: a marker with no read beside it fails")
        check(run([script, "--root", str(write_timing_fixture(
            tmp / "benchmark", "tests/benchmark/a_test.cpp", read))]) == 0,
              "timing: benchmark sources are outside the gate")
        check(run([script, "--root", str(write_timing_fixture(
            tmp / "sleep", "tests/unit/a_test.cpp",
            "  std::this_thread::sleep_for(std::chrono::milliseconds(1));\n"
            "  // steady_clock::now() mentioned in prose is not a read\n"
        ))]) == 0,
              "timing: sleeping and prose mentions are not reads")
        check(run([script, "--root", str(tmp / "empty")]) == 0,
              "timing: a tree with no functional tests passes")

    check_checkout([script],
          "timing: this checkout passes the gate")


def write_comment_fixture(root, rel, body):
    """Plants one source file under a fixture tree and returns the root."""
    path = root / rel
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(body, encoding="utf-8")
    return root


def test_source_comment_prefixes():
    """A shell script opens with the shell's comment, and a bgfx shader
    include, which has the same extension, with the shader language's."""
    spec = importlib.util.spec_from_file_location(
        "check_source_comments", TOOLS / "check_source_comments.py")
    gate = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(gate)
    for path, prefix in ((".github/scripts/deps.sh", "#"),
                         ("engine_assets/shaders/bgfx/surface.sh", "//"),
                         ("tests/gpu_shaders/raster_scene.sh", "//")):
        check(prefix in gate.comment_prefixes(Path(path)),
              f"source comments: {path} opens with {prefix}")


def test_comment_quality_gate():
    """The comment gate must flag every objective class — filler, doc
    comments attached to the wrong line, commented-out code, untracked
    TODOs, issue numbers outside a tracked marker — accept prose and
    tracked markers, keep a documented data format out of the
    commented-out-code class, and pass this checkout with no allowlist."""
    script = str(TOOLS / "check_comment_quality.py")
    header = "// Purpose comment.\n"

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)

        def case(name, rel, body):
            return str(write_comment_fixture(tmp / name, rel, header + body))

        check(run([script, "--root", case(
            "clean", "core/src/a.cpp",
            "// The registry exists for the process lifetime.\nint a;\n")]) == 0,
              "comments: a standard-conforming comment passes")
        check(run([script, "--root", case(
            "todo_marker", "core/src/a.cpp",
            "// TODO(#184): Remove the compatibility path.\nint a;\n")]) == 0,
              "comments: TODO(#n) may cite its issue")
        check(run([script, "--root", case(
            "fixme_marker", "core/src/a.cpp",
            "// FIXME(#231): Overflows past 32767 cells.\nint a;\n")]) == 0,
              "comments: FIXME(#n) may cite its issue")
        check(run([script, "--root", case(
            "vague", "core/src/a.cpp", "// TODO: fix this.\nint a;\n")]) != 0,
              "comments: a TODO without an issue is a finding")
        check(run([script, "--root", case(
            "code", "core/src/a.cpp",
            "// oldRenderer.Draw(mesh);\nint a;\n")]) != 0,
              "comments: a commented-out call statement is a finding")
        check(run([script, "--root", case(
            "block_code", "core/src/a.cpp",
            "/* legacy notes */\n// if (x) {\nint a;\n")]) != 0,
              "comments: commented-out control flow is a finding")
        check(run([script, "--root", case(
            "prose_call", "core/src/a.cpp",
            "// Calls reset() once per frame so the pool never grows.\n"
            "int a;\n")]) == 0,
              "comments: prose mentioning a call is not code")
        # A documented JSON or data format closes its braces in prose, so a
        # lone closing brace is not evidence that code was commented out.
        check(run([script, "--root", case(
            "schema", "core/src/a.h",
            "// Schema:\n//   {\n//     \"version\": 1\n//   }\nint a;\n")]) == 0,
              "comments: a documented data format is not commented-out code")
        check(run([script, "--root", case(
            "filler", "core/src/a.h",
            "/// Handles frobnication.\nvoid frobnicate();\n")]) != 0,
              "comments: a tautology template is a finding")
        check(run([script, "--root", case(
            "misplaced", "core/src/a.h",
            "class A {\n /// Owns nothing.\n public:\n  int x;\n};\n")]) != 0,
              "comments: a doc comment above an access specifier is a finding")
        check(run([script, "--root", str(write_comment_fixture(
            tmp / "cmake_code", "CMakeLists.txt",
            "# Build options.\n# set(ENGINE_OLD ON)\nproject(x)\n"))]) != 0,
              "comments: a commented-out CMake command is a finding")
        # Comment prose — dates, loose wording, history — is authoring-time
        # guidance in the `comment` skill, not a gate. A shared per-file
        # allowlist for it serialized every concurrent change on one file
        # (docs/decisions/0006, 0009).
        check(run([script, "--root", case(
            "prose", "core/src/a.cpp",
            "// Rebuilt as arrays; formerly a map, 2026-08-22.\n"
            "int a;\n")]) == 0,
              "comments: comment prose is not mechanically policed")
        # An issue number is the one prose token a machine can judge: outside
        # TODO(#n)/FIXME(#n) it points a reader at the tracker instead of
        # describing the code, and the rule needs no allowlist.
        check(run([script, "--root", case(
            "issue_ref", "core/src/a.cpp",
            "// Rebuilt for the #301 arrays.\nint a;\n")]) != 0,
              "comments: an issue number outside a tracked marker is a finding")
        check(run([script, "--root", case(
            "issue_ref_doc", "core/include/engine/core/a.h",
            "/// Bounded since #86 L-01.\nvoid f();\n")]) != 0,
              "comments: an issue number in a doc comment is a finding")
        check(run([script, "--root", str(write_comment_fixture(
            tmp / "issue_ref_cmake", "CMakeLists.txt",
            "# Pinned per #310.\nproject(x)\n"))]) != 0,
              "comments: an issue number in a CMake comment is a finding")
        check(run([script, "--root", case(
            "issue_ref_test", "tests/unit/a_test.cpp",
            "// Regression for #301: the map must stay bounded.\nint a;\n")]) == 0,
              "comments: a test may cite the issue it reproduces")
        check(run([script, "--root", case(
            "small_number", "core/src/a.cpp",
            "// Slot #3 is the fallback.\nint a;\n")]) == 0,
              "comments: a one-digit ordinal is not an issue reference")
        check(run([script, "--root", str(tmp / "empty")]) == 0,
              "comments: an empty tree passes")

    check_checkout([script],
          "comments: this checkout passes the gate with no allowlist")


def test_error_handling_gate():
    """The error-handling gate must reject `.value()` in first-party C++,
    ignore it inside a comment, ignore trees outside the audited module
    roots, and pass this checkout."""
    script = str(TOOLS / "check_error_handling.py")

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)

        def case(name, rel, body):
            return str(write_comment_fixture(tmp / name, rel, body))

        check(run([script, "--root", case(
            "call", "core/src/a.cpp",
            "// Purpose.\nint f() { return e.value(); }\n")]) != 0,
              "error handling: a .value() call is a finding")
        check(run([script, "--root", case(
            "spaced", "core/src/a.cpp",
            "// Purpose.\nint f() { return e . value ( ); }\n")]) != 0,
              "error handling: whitespace does not hide the call")
        check(run([script, "--root", case(
            "header", "renderer/include/engine/renderer/a.h",
            "// Purpose.\ninline int f() { return e.value(); }\n")]) != 0,
              "error handling: public headers are audited too")
        check(run([script, "--root", case(
            "comment", "core/src/a.cpp",
            "// Never call .value() here.\nint f() { return *e; }\n")]) == 0,
              "error handling: .value() named in a comment is not a finding")
        check(run([script, "--root", case(
            "block", "core/src/a.cpp",
            "/* .value() aborts */\nint f() { return *e; }\n")]) == 0,
              "error handling: a block comment is stripped too")
        check(run([script, "--root", case(
            "safe", "core/src/a.cpp",
            "// Purpose.\nint f() { return e.has_value() ? *e : 0; }\n")]) == 0,
              "error handling: the safe accessors pass")
        check(run([script, "--root", case(
            "outside", "tests/unit/a_test.cpp",
            "// Purpose.\nint f() { return e.value(); }\n")]) == 0,
              "error handling: trees outside the audited roots are ignored")
        check(run([script, "--root", str(tmp / "empty")]) == 0,
              "error handling: an empty tree passes")

    check_checkout([script],
          "error handling: this checkout passes the gate")


def test_portable_fopen_gate():
    """The portability gate must reject a bare call to any deprecated CRT
    function that a Windows lane would compile, accept one in a branch
    Windows skips, ignore comments, strings and look-alike names, and pass
    this checkout."""
    script = str(TOOLS / "check_portable_fopen.py")

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)

        def case(name, rel, body):
            return str(write_comment_fixture(tmp / name, rel, body))

        check(run([script, "--root", case(
            "bare", "tests/unit/a_test.cpp",
            "// Purpose.\nvoid f() { std::FILE *g = std::fopen(p, \"wb\"); }\n")]) != 0,
              "portable fopen: a bare std::fopen in a test is a finding")
        check(run([script, "--root", case(
            "engine", "core/src/a.cpp",
            "// Purpose.\nvoid f() { FILE *g = fopen(p, \"rb\"); }\n")]) != 0,
              "portable fopen: engine code is audited, unqualified too")
        check(run([script, "--root", case(
            "winbranch", "core/src/a.cpp",
            "// Purpose.\n#ifdef _WIN32\nFILE *g = fopen(p, m);\n#endif\n")]) != 0,
              "portable fopen: the Windows branch itself is still a finding")
        check(run([script, "--root", case(
            "idiom", "tests/unit/a_test.cpp",
            "// Purpose.\n#ifdef _WIN32\nfopen_s(&g, p, m);\n#else\n"
            "g = std::fopen(p, m);\n#endif\n")]) == 0,
              "portable fopen: the fopen_s/#else idiom passes")
        check(run([script, "--root", case(
            "msc", "tests/benchmark/a_test.cpp",
            "// Purpose.\n#if defined(_MSC_VER)\nfopen_s(&g, p, m);\n#else\n"
            "g = std::fopen(p, m);\n#endif\n")]) == 0,
              "portable fopen: _MSC_VER selects the Windows branch as well")
        check(run([script, "--root", case(
            "negated", "core/src/a.cpp",
            "// Purpose.\n#ifndef _WIN32\ng = std::fopen(p, m);\n#endif\n")]) == 0,
              "portable fopen: the body of a negated conditional passes")
        check(run([script, "--root", case(
            "afterelse", "core/src/a.cpp",
            "// Purpose.\n#ifndef _WIN32\nint x;\n#else\ng = std::fopen(p, m);\n#endif\n")]) != 0,
              "portable fopen: the #else of a negated conditional is Windows")
        check(run([script, "--root", case(
            "linux", "core/src/a.cpp",
            "// Purpose.\n#if defined(_WIN32)\nint x;\n#elif defined(__linux__)\n"
            "g = std::fopen(p, m);\n#endif\n")]) == 0,
              "portable fopen: a branch that requires another platform passes")
        check(run([script, "--root", case(
            "afterendif", "core/src/a.cpp",
            "// Purpose.\n#ifdef _WIN32\nint x;\n#else\nint y;\n#endif\n"
            "FILE *g = std::fopen(p, m);\n")]) != 0,
              "portable fopen: a call after the #endif is unguarded again")
        check(run([script, "--root", case(
            "posixfile", "core/src/platform_os_posix.cpp",
            "// Purpose.\nvoid f() { FILE *g = std::fopen(p, m); }\n")]) == 0,
              "portable fopen: a *_posix.cpp file is a branch Windows skips")
        check(run([script, "--root", case(
            "lookalike", "core/src/a.cpp",
            "// Never call fopen( here.\nvoid f() { fopen_s(&g, p, m); my_fopen(p); "
            "log(\"fopen(\"); }\n")]) == 0,
              "portable fopen: comments, strings and look-alike names pass")
        check(run([script, "--root", case(
            "tools", "tools/asset_packer/a.cpp",
            "// Purpose.\nvoid f() { FILE *g = std::fopen(p, m); }\n")]) == 0,
              "portable fopen: tools/ is outside the audited roots")
        # The rest of the deprecated family the MSVC CRT rejects, which
        # cost a Windows lane once (a test's std::sscanf).
        check(run([script, "--root", case(
            "sscanf", "tests/unit/a_test.cpp",
            "// Purpose.\nvoid f() { std::sscanf(t, \"%d\", &v); }\n")]) != 0,
              "portable fopen: a bare std::sscanf is a finding")
        check(run([script, "--root", case(
            "sprintf", "core/src/a.cpp",
            "// Purpose.\nvoid f() { sprintf(buffer, \"%d\", v); }\n")]) != 0,
              "portable fopen: sprintf is a finding")
        check(run([script, "--root", case(
            "strcpy", "core/src/a.cpp",
            "// Purpose.\nvoid f() { strcpy(dst, src); }\n")]) != 0,
              "portable fopen: strcpy is a finding")
        check(run([script, "--root", case(
            "getenv", "core/src/a.cpp",
            "// Purpose.\nvoid f() { const char *v = std::getenv(\"HOME\"); }\n")]) != 0,
              "portable fopen: getenv is a finding")
        check(run([script, "--root", case(
            "sscanf_guarded", "core/src/a.cpp",
            "// Purpose.\n#ifndef _WIN32\nstd::sscanf(t, \"%d\", &v);\n#endif\n")]) == 0,
              "portable fopen: a guarded sscanf passes")
        check(run([script, "--root", case(
            "safe_family", "core/src/a.cpp",
            "// Purpose.\nvoid f() { std::snprintf(b, n, \"%d\", v); "
            "sscanf_s(t, \"%d\", &v); my_strcpy(d, s); }\n")]) == 0,
              "portable fopen: the safe variants and look-alikes pass")
        check(run([script, "--root", str(tmp / "empty")]) == 0,
              "portable fopen: an empty tree passes")

    check_checkout([script],
          "portable fopen: this checkout passes the gate")


def test_duplicate_primitive_gate():
    """The duplicate-primitive gate must reject a re-implemented primitive
    in first-party C++ and in the engine's shaders, accept the canonical
    owner, leave the test tree alone, and — the case that broke the first
    draft — still match a literal carrying a ULL suffix."""
    script = str(TOOLS / "check_duplicate_primitives.py")

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)

        def case(name, rel, body):
            return str(write_comment_fixture(tmp / name, rel, body))

        check(run([script, "--root", case(
            "copy", "core/src/a.cpp",
            "// Purpose.\nconstexpr auto p = 1099511628211ULL;\n")]) != 0,
              "duplicate primitives: a copied FNV prime is a finding")
        # A trailing \b cannot match here: digit and 'U' are both word
        # characters, so the first draft of this rule passed over every
        # real copy in the tree.
        check(run([script, "--root", case(
            "suffixed", "tools/t/a.cpp",
            "// Purpose.\nauto h = 14695981039346656037ULL;\n")]) != 0,
              "duplicate primitives: a ULL-suffixed literal still matches")
        check(run([script, "--root", case(
            "truncated", "core/src/a.cpp",
            "// Purpose.\nauto h = 1469598103934665603ULL;\n")]) != 0,
              "duplicate primitives: the mistyped offset is a finding too")
        check(run([script, "--root", case(
            "longer", "core/src/a.cpp",
            "// Purpose.\nauto h = 210995116282113ULL;\n")]) == 0,
              "duplicate primitives: a longer number containing the prime "
              "is not a finding")
        check(run([script, "--root", case(
            "clean", "core/src/a.cpp",
            "// Purpose.\nauto h = core::fnv1a_64(\"x\");\n")]) == 0,
              "duplicate primitives: using the primitive passes")
        check(run([script, "--root", case(
            "spawn", "tools/t/a.cpp",
            "// Purpose.\nint r = posix_spawnp(&pid, p, 0, 0, a, e);\n")]) != 0,
              "duplicate primitives: a hand-written spawn is a finding")
        check(run([script, "--root", case(
            "shell", "tests/unit/a.cpp",
            "// Purpose.\nint r = std::system(command.c_str());\n")]) != 0,
              "duplicate primitives: a test running a tool through a shell "
              "is a finding")
        check(run([script, "--root", case(
            "runner", "editor/src/a.cpp",
            "// Purpose.\nauto r = core::run_process(spec, child);\n")]) == 0,
              "duplicate primitives: the core process runner passes")
        check(run([script, "--root", case(
            "path_id", "renderer/src/a.cpp",
            "// Purpose.\nauto id = content::make_asset_id_from_path(p);\n")]) != 0,
              "duplicate primitives: hashing a path into a session id is a "
              "finding")
        check(run([script, "--root", case(
            "catalog_id", "renderer/src/a.cpp",
            "// Purpose.\nauto id = content::asset_id_for_path(catalog, p);\n")]) == 0,
              "duplicate primitives: asking the catalog for a path's id "
              "passes")
        check(run([script, "--root", case(
            "cooked_shader_folder", "editor/src/a.cpp",
            "// Purpose.\nauto p = dir + \"/bgfx/cooked/\" + name;\n")]) != 0,
              "duplicate primitives: spelling the cooked shader folder is a "
              "finding")
        check(run([script, "--root", case(
            "cooked_shader_comment", "editor/src/a.cpp",
            "// Purpose.\n// \"<dir>/bgfx/cooked/x\" is where it goes.\n"
            "bool ok = cooked_shader_base_path(p, out, n);\n")]) == 0,
              "duplicate primitives: asking for the cooked path passes")
        check(run([script, "--root", case(
            "tilde_back", "tools/t/a.cpp",
            "// Purpose.\nbool h = name.back() == '~';\n")]) != 0,
              "duplicate primitives: a trailing '~' test is a finding")
        check(run([script, "--root", case(
            "tilde_index", "editor/src/a.cpp",
            "// Purpose.\nbool h = name[n - 1] == '~';\n")]) != 0,
              "duplicate primitives: an indexed '~' test is a finding")
        check(run([script, "--root", case(
            "bare_bind", "renderer/src/a.cpp",
            "// Purpose.\ndev->bind_render_target(target);\n")]) != 0,
              "duplicate primitives: a bare target bind is a finding")
        check(run([script, "--root", case(
            "pass_bind", "renderer/src/a.cpp",
            "// Purpose.\nbind_pass_target(dev, target, {0, 0, w, h});\n")]) == 0,
              "duplicate primitives: binding through the primitive passes")
        check(run([script, "--root", case(
            "content_hidden", "tools/t/a.cpp",
            "// Purpose.\nbool h = is_hidden_content_path(rel);\n")]) == 0,
              "duplicate primitives: the content-path predicate passes")
        check(run([script, "--root", case(
            "text_colour", "editor/src/a.cpp",
            "// Purpose.\nImGui::TextColored(ImVec4(1.0F, 0.5F, 0.2F, 1.0F), "
            "\"x\");\n")]) != 0,
              "duplicate primitives: a literal status text colour is a finding")
        check(run([script, "--root", case(
            "named_colour", "editor/src/a.cpp",
            "// Purpose.\nconst ImVec4 kProblemColor(1.0F, 0.6F, 0.3F, 1.0F);\n")]) != 0,
              "duplicate primitives: a named literal colour is a finding")
        check(run([script, "--root", case(
            "tone_colour", "editor/src/a.cpp",
            "// Purpose.\nImGui::TextColored(theme_tone_color(ThemeTone::Danger), "
            "\"x\");\n")]) == 0,
              "duplicate primitives: a theme tone passes")
        check(run([script, "--root", case(
            "space_pad", "editor/src/a.cpp",
            "// Purpose.\nconst float w = ImGui::CalcTextSize(\" \").x;\n")]) != 0,
              "duplicate primitives: measuring one space for padding is a "
              "finding")
        check(run([script, "--root", case(
            "collapsing_header", "editor/src/a.cpp",
            "// Purpose.\nif (ImGui::CollapsingHeader(\"Physics\")) {}\n")]) != 0,
              "duplicate primitives: a collapsing header is a finding")
        check(run([script, "--root", case(
            "section_header", "editor/src/a.cpp",
            "// Purpose.\nif (section_header(\"Physics\", Symbol::Physics)) {}\n")]) == 0,
              "duplicate primitives: the section header passes")
        check(run([script, "--root", case(
            "imgui_combo", "editor/src/a.cpp",
            "// Purpose.\nif (ImGui::BeginCombo(\"##kind\", preview)) {}\n")]) != 0,
              "duplicate primitives: ImGui's own combo is a finding")
        check(run([script, "--root", case(
            "facet_combo", "editor/src/a.cpp",
            "// Purpose.\nif (begin_combo(\"##kind\", preview)) {}\n")]) == 0,
              "duplicate primitives: the Facet combo passes")
        check(run([script, "--root", case(
            "imgui_menu_row", "editor/src/a.cpp",
            "// Purpose.\nif (ImGui::MenuItem(\"Copy\", \"Ctrl+C\")) {}\n")]) != 0,
              "duplicate primitives: ImGui's own menu row is a finding")
        check(run([script, "--root", case(
            "imgui_submenu", "editor/src/a.cpp",
            "// Purpose.\nif (ImGui::BeginMenu(\"Light\")) {}\n")]) != 0,
              "duplicate primitives: ImGui's own submenu is a finding")
        check(run([script, "--root", case(
            "facet_menu_row", "editor/src/a.cpp",
            "// Purpose.\nif (ImGui::BeginMenuBar()) {\n"
            "  menu_item(Symbol::Copy, \"Copy\", \"Ctrl+C\");\n}\n")]) == 0,
              "duplicate primitives: a Facet row in a menu bar passes")
        check(run([script, "--root", case(
            "imgui_tooltip", "editor/src/a.cpp",
            "// Purpose.\nImGui::SetItemTooltip(\"Saves the scene\");\n")]) != 0,
              "duplicate primitives: ImGui's own tooltip is a finding")
        check(run([script, "--root", case(
            "facet_tooltip", "editor/src/a.cpp",
            "// Purpose.\nshow_item_tooltip(\"Saves the scene\");\n")]) == 0,
              "duplicate primitives: the Facet tooltip passes")
        check(run([script, "--root", case(
            "imgui_number", "editor/src/a.cpp",
            "// Purpose.\nImGui::DragFloat(\"Mass\", &mass, 0.1F);\n")]) != 0,
              "duplicate primitives: ImGui's own number field is a finding")
        check(run([script, "--root", case(
            "imgui_slider_track", "editor/src/editor_inspector_widgets.cpp",
            "// Purpose.\nImGui::SliderFloat(\"##track\", &v, 0.0F, 1.0F);\n")]) == 0,
              "duplicate primitives: the slider's track is allowed")
        check(run([script, "--root", case(
            "facet_number", "editor/src/a.cpp",
            "// Purpose.\nnumber_field(\"##mass\", ImGuiDataType_Float, &mass, "
            "drag);\n")]) == 0,
              "duplicate primitives: the editor's number field passes")
        check(run([script, "--root", case(
            "local_time_copy", "editor/src/a.cpp",
            "// Purpose.\nlocaltime_r(&now, &local);\n")]) != 0,
              "duplicate primitives: a local time conversion is a finding")
        check(run([script, "--root", case(
            "unlettered_vector", "editor/src/a.cpp",
            "// Purpose.\nImGui::DragFloat3(\"Offset\", v);\n")]) != 0,
              "duplicate primitives: an unlettered vector field is a finding")
        check(run([script, "--root", case(
            "unlettered_color", "editor/src/a.cpp",
            "// Purpose.\nImGui::ColorEdit3(\"Tint\", c);\n")]) != 0,
              "duplicate primitives: an unlettered colour field is a finding")
        check(run([script, "--root", case(
            "lettered_vector", "editor/src/a.cpp",
            "// Purpose.\ninspector_drag_float3(\"Offset\", v, 0.1F, 0.0F, 0.0F);\n")]) == 0,
              "duplicate primitives: the lettered field passes")
        check(run([script, "--root", case(
            "float_copy", "scripting/src/a.cpp",
            "// Purpose.\nfloat x = std::atof(arg);\n")]) != 0,
              "duplicate primitives: parsing a float by hand is a finding")
        check(run([script, "--root", case(
            "float_allowed", "core/src/json.cpp",
            "// Purpose.\nfloat x = std::strtof(b, &e);\n")]) == 0,
              "duplicate primitives: the JSON number reader is allowed")
        check(run([script, "--root", case(
            "inverse_rotation", "physics/src/a.cpp",
            "// Purpose.\nv = math::rotate_vector(w, math::conjugate(q));\n")]) != 0,
              "duplicate primitives: rotating by a conjugate is a finding")
        check(run([script, "--root", case(
            "axis_accessor", "runtime/src/a.cpp",
            "// Purpose.\nf = math::rotate_vector(math::Vec3(0.0F, 0.0F, "
            "-1.0F), q);\n")]) != 0,
              "duplicate primitives: rotating a basis vector is a finding")
        check(run([script, "--root", case(
            "axis_owner", "math/include/engine/math/quat.h",
            "// Purpose.\nreturn rotate_vector(Vec3(0.0F, 0.0F, -1.0F), q);\n")]) == 0,
              "duplicate primitives: the quaternion owner may spell its axes")
        check(run([script, "--root", case(
            "exp_blend", "renderer/src/a.cpp",
            "// Purpose.\nfloat k = 1.0F - std::exp(-rate * dt);\n")]) != 0,
              "duplicate primitives: a hand-written exponential blend is a "
              "finding")
        check(run([script, "--root", case(
            "det_exp_owner", "math/include/engine/math/interpolation.h",
            "// Purpose.\nreturn 1.0F - det_exp(-(rate * dt));\n")]) == 0,
              "duplicate primitives: the interpolation owner may compute it")
        check(run([script, "--root", case(
            "dt_lerp", "runtime/src/a.cpp",
            "// Purpose.\nx = math::lerp(x, goal, speed * dt);\n")]) != 0,
              "duplicate primitives: a step-scaled lerp is a finding")
        check(run([script, "--root", case(
            "plain_lerp", "runtime/src/a.cpp",
            "// Purpose.\nx = math::lerp(x, goal, t);\n")]) == 0,
              "duplicate primitives: a lerp by a plain fraction passes")
        check(run([script, "--root", case(
            "angle_wrap", "physics/src/a.cpp",
            "// Purpose.\nwhile (angle > kHingePi) {\n")]) != 0,
              "duplicate primitives: a hand-written angle wrap is a finding")
        check(run([script, "--root", case(
            "touch_wrap", "core/src/touch_input.cpp",
            "// Purpose.\nif (angleDelta > kPi) {\n")]) == 0,
              "duplicate primitives: core's touch gesture wrap is allowed")
        for name, line in (
                ("face_radians", "const Mat4 p = perspective_zero_one("
                 "1.57079637F, 1.0F, 0.1F, 100.0F);"),
                ("face_half_pi", "constexpr float kHalfPi = 3.14159265F / 2.0F;"),
                ("face_named", "const Mat4 p = math::perspective("
                 "math::kDetHalfPi, 1.0F, 0.1F, far);")):
            check(run([script, "--root", case(
                name, "renderer/src/a.cpp", f"// Purpose.\n{line}\n")]) != 0,
                  f"duplicate primitives: a cube face's own camera ({name}) is "
                  "a finding")
            check(run([script, "--root", case(
                f"{name}_owner", "renderer/src/cube_faces.cpp",
                f"// Purpose.\n{line}\n")]) == 0,
                  "duplicate primitives: cube_faces.cpp owns the camera "
                  f"({name})")
        check(run([script, "--root", case(
            "face_user", "renderer/src/a.cpp",
            "// Purpose.\nconst Mat4 p = cube_face_projection(0.1F, 100.0F);\n"
            "const Mat4 q = perspective_zero_one(fovRadians, 1.0F, near, far);\n"
            "constexpr float kGolden = 13.14159F / 2.5F;\n")]) == 0,
              "duplicate primitives: the shared camera and another field of "
              "view pass")
        bake = ("// Purpose.\nstate.renderTarget = "
                "dev->create_render_target(with_formats(desc, "
                "kBakeFaceFormats));\n")
        check(run([script, "--root", case(
            "bake_copy", "renderer/src/a.cpp", bake)]) != 0,
              "duplicate primitives: a second environment bake is a finding")
        check(run([script, "--root", case(
            "bake_owner", "renderer/src/command_buffer_ibl.cpp", bake)]) == 0,
              "duplicate primitives: command_buffer_ibl.cpp owns the bake")
        check(run([script, "--root", case(
            "bake_formats", "renderer/src/target_formats.h",
            "// Purpose.\ninline constexpr TargetFormats kBakeFaceFormats{\n"
            "    .colorCount = 1U, .colors = {TextureFormat::RGB16F}};\n")]) == 0,
              "duplicate primitives: declaring the bake's formats passes")
        parameter = ("// Purpose.\nparams.enabled = "
                     "dev->shader_param(program, \"uSpotShadowEnabled\");\n")
        check(run([script, "--root", case(
            "shadow_parameter", "renderer/src/a.cpp", parameter)]) != 0,
              "duplicate primitives: resolving a shadow parameter elsewhere "
              "is a finding")
        check(run([script, "--root", case(
            "shadow_parameter_owner", "renderer/src/shadow_lookup_params.cpp",
            parameter)]) == 0,
              "duplicate primitives: shadow_lookup_params.cpp resolves them")
        shaders = "engine_assets/shaders/bgfx/"
        tap = "float d = texture2DLod(uShadowAtlas, uv, 0.0).r;\n"
        convention = ("#if BGFX_SHADER_LANGUAGE_GLSL\n"
                      "#define TO_NDC(d) ((d) * 2.0 - 1.0)\n#endif\n")
        skinning = "mat4 skin = a_weight.x * uBones[int(a_indices.x)];\n"
        for name, owner, body in (
                ("shadow_tap", "shadow_lookup.sh", tap),
                ("convention", "depth_convention.sh", convention),
                ("skinning", "skinning.sh", skinning)):
            check(run([script, "--root", case(
                name, shaders + "a.fs.sc", body)]) != 0,
                  f"duplicate primitives: a stage's own copy ({name}) is a "
                  "finding")
            check(run([script, "--root", case(
                f"{name}_header", shaders + "a_common.sh", body)]) != 0,
                  f"duplicate primitives: a header's own copy ({name}) is a "
                  "finding")
            check(run([script, "--root", case(
                f"{name}_owner", shaders + owner, body)]) == 0,
                  f"duplicate primitives: {owner} owns its lookup")
        check(run([script, "--root", case(
            "shader_user", shaders + "a.fs.sc",
            "$input a_position, a_indices, a_weight\n"
            "#include \"shadow_lookup.sh\"\n"
            "float lit = compute_point_shadow(p, i);\n"
            "vec2 uv = ENGINE_NDC_XY_TO_UV(ndc.xy);\n"
            "mat4 skin = SKIN_MATRIX(uBones);\n")]) == 0,
              "duplicate primitives: a stage that includes the headers passes")
        check(run([script, "--root", case(
            "shell_script", "tools/ci/a.sh", convention + tap)]) == 0,
              "duplicate primitives: a shell script is no shader header")
        framing = "// Purpose.\nchar bytes[kMaxMcpMessageBytes * 2U] = {};\n"
        check(run([script, "--root", case(
            "mcp_framing", "tools/mcp_relay/main.cpp", framing)]) != 0,
              "duplicate primitives: a buffer of MCP messages outside "
              "McpLines is a finding")
        check(run([script, "--root", case(
            "mcp_framing_owner", "core/include/engine/core/mcp_server.h",
            framing)]) == 0,
              "duplicate primitives: McpLines' own buffer is the owner")
        sockets = "// Purpose.\nconst int fd = ::socket(AF_INET, SOCK_STREAM, 0);\n"
        check(run([script, "--root", case(
            "socket_copy", "scripting/src/dap_server.cpp", sockets)]) != 0,
              "duplicate primitives: a raw socket outside the loopback layer "
              "is a finding")
        check(run([script, "--root", case(
            "socket_owner", "core/src/loopback_socket_posix.cpp", sockets)]) == 0,
              "duplicate primitives: the loopback layer's OS file opens sockets")
        check(run([script, "--root", case(
            "tests_exempt", "tests/integration/a.cpp",
            "// Purpose.\nauto h = 1099511628211ULL;\n")]) == 0,
              "duplicate primitives: the test tree is out of scope")
        seam = "// Purpose.\nconst RenderDevice *render_device() noexcept {\n"
        check(run([script, "--root", case(
            "test_seam", "tests/unit/a_test.cpp", seam)]) != 0,
              "duplicate primitives: a test defining its own device seam is "
              "a finding")
        check(run([script, "--root", case(
            "test_seam_owner", "tests/fake_render_device.cpp", seam)]) == 0,
              "duplicate primitives: the shared fake owns the device seam")
        check(run([script, "--root", case(
            "prod_seam", "renderer/src/render_device.cpp", seam)]) == 0,
              "duplicate primitives: the real device defines the seam")
        walk = ("// Purpose.\nfor (const auto &candidate : candidates) {\n"
                "  const auto n = std::filesystem::weakly_canonical(candidate, ec);\n"
                "  if (std::filesystem::exists(n / \"assets/main.lua\", ec)) {}\n")
        check(run([script, "--root", case(
            "asset_walk", "tests/integration/a_test.cpp", walk)]) != 0,
              "duplicate primitives: a test walking up for assets is a "
              "finding")
        check(run([script, "--root", case(
            "asset_walk_owner", "tests/asset_root.h", walk)]) == 0,
              "duplicate primitives: tests/asset_root.h owns the walk")
        check(run([script, "--root", case(
            "asset_use", "tests/integration/b_test.cpp",
            "// Purpose.\nif (!engine::tests::enter_asset_root()) {}\n"
            "std::filesystem::exists(\"assets/x.lua\", ec);\n")]) == 0,
              "duplicate primitives: calling the helper or probing a "
              "relative asset path is not a walk")
        png = ("// Purpose.\nstd::uint32_t crc = 0xEDB88320U;\n"
               "put_chunk(&png, \"IHDR\", header);\n")
        check(run([script, "--root", case(
            "png_encoder", "tests/integration/a_test.cpp", png)]) != 0,
              "duplicate primitives: a test encoding its own PNG is a "
              "finding")
        check(run([script, "--root", case(
            "png_encoder_owner", "tests/png_fixture.h", png)]) == 0,
              "duplicate primitives: tests/png_fixture.h owns the encoder")
        prep = ("// Purpose.\nif (!engine::runtime::enqueue_render_prep_pipeline("
                "ctx, world, buf, db, reg, a, b, &f, &d, 1U, 8U, view, 1.0F, "
                "&m)) {}\n")
        check(run([script, "--root", case(
            "prep_driver", "tests/integration/a_test.cpp", prep)]) != 0,
              "duplicate primitives: a test enqueuing render prep by hand "
              "is a finding")
        check(run([script, "--root", case(
            "prep_driver_owner", "tests/render_prep_harness.h", prep)]) == 0,
              "duplicate primitives: tests/render_prep_harness.h owns the "
              "render prep driver")
        fold = ("// Purpose.\nif (std::tolower(static_cast<unsigned char>(a)) "
                "!= std::tolower(static_cast<unsigned char>(b))) {}\n")
        check(run([script, "--root", case(
            "case_fold", "editor/src/a.cpp", fold)]) != 0,
              "duplicate primitives: folding case with the C library is a "
              "finding")
        check(run([script, "--root", case(
            "case_shift", "content/src/a.cpp",
            "// Purpose.\nch = static_cast<char>(ch - 'A' + 'a');\n")]) != 0,
              "duplicate primitives: shifting a letter's case by hand is a "
              "finding")
        check(run([script, "--root", case(
            "hex_digit", "core/src/a.cpp",
            "// Purpose.\nreturn (value - 'A') + 10U;\n")]) == 0,
              "duplicate primitives: a hex digit's value is not a case shift")
        check(run([script, "--root", case(
            "case_fold_owner", "core/include/engine/core/string_util.h",
            "// Purpose.\nconstexpr char ascii_lower(char c) noexcept;\n")]) == 0,
              "duplicate primitives: the core helper itself is not a finding")
        token = ("// Purpose.\nconst bool ok = (c == '_') || (c == '-') || "
                 "(c == '.');\n")
        check(run([script, "--root", case(
            "name_token", "runtime/src/a.cpp", token)]) != 0,
              "duplicate primitives: a written-out name-token test is a "
              "finding")
        check(run([script, "--root", case(
            "name_token_owner", "core/include/engine/core/string_util.h",
            token)]) == 0,
              "duplicate primitives: string_util.h owns the name-token rule")
        pair = ("// Purpose.\nif ((a.collisionLayer & b.collisionMask) == 0U) "
                "{}\n")
        check(run([script, "--root", case(
            "pair_filter", "physics/src/a.cpp", pair)]) != 0,
              "duplicate primitives: a written-out pair filter is a finding")
        check(run([script, "--root", case(
            "pair_filter_owner", "physics/src/physics_internal.h", pair)]) == 0,
              "duplicate primitives: physics_internal.h owns the pair filter")
        colour = "// Purpose.\nImGui::ColorEdit3(\"Tint\", &tint.x);\n"
        check(run([script, "--root", case(
            "colour_field", "editor/src/a.cpp", colour)]) != 0,
              "duplicate primitives: a raw colour widget is a finding")
        check(run([script, "--root", case(
            "colour_field_owner", "editor/src/editor_inspector_widgets.cpp",
            colour)]) == 0,
              "duplicate primitives: the linear colour field owns the widget")
        check(run([script, "--root", case(
            "pixels", "editor/src/a.cpp",
            "// Purpose.\nImGui::SetNextItemWidth(72.0F);\n")]) != 0,
              "duplicate primitives: a literal pixel width is a finding")
        check(run([script, "--root", case(
            "pixels_pair", "editor/src/a.cpp",
            "// Purpose.\nImGui::Dummy(ImVec2(avail.x, 24.0F));\n")]) != 0,
              "duplicate primitives: a literal inside a size pair is a "
              "finding")
        check(run([script, "--root", case(
            "pixels_scaled", "editor/src/a.cpp",
            "// Purpose.\nImGui::SetNextItemWidth(editor_px(72.0F));\n"
            "ImGui::SameLine(0.0F, gap);\nImGui::SetNextItemWidth(-1.0F);\n"
            "ImGui::SetNextItemWidth(ImGui::CalcTextSize(\"100.00 m/s\").x);\n"
            )]) == 0,
              "duplicate primitives: editor_px, ImGui's auto and fill values "
              "and a size measured from text pass")
        catalog = ("// Purpose.\nstruct Holder {\n"
                   "  content::AssetCatalog catalog{};\n};\n")
        check(run([script, "--root", case(
            "catalog_member", "renderer/include/engine/renderer/a.h",
            catalog)]) != 0,
              "duplicate primitives: a second asset catalog held by value is "
              "a finding")
        check(run([script, "--root", case(
            "catalog_new", "editor/src/a.cpp",
            "// Purpose.\nauto *c = new content::AssetCatalog();\n")]) != 0,
              "duplicate primitives: allocating a second catalog is a finding")
        check(run([script, "--root", case(
            "catalog_pointer", "runtime/src/a.cpp",
            "// Purpose.\nvoid f(content::AssetCatalog *catalog,\n"
            "       const content::AssetCatalog &other);\n"
            "struct AssetCatalog final {\n};\n")]) == 0,
              "duplicate primitives: pointers, references and the type's "
              "declaration are not a second catalog")
        check(run([script, "--root", case(
            "catalog_owner", "runtime/src/engine_pipeline.cpp",
            "// Purpose.\nauto *c = new content::AssetCatalog();\n")]) == 0,
              "duplicate primitives: the pipeline owns the one catalog")
        check(run([script, "--root", case(
            "planes_columns", "runtime/src/a.cpp",
            "// Purpose.\nauto p = {c0.w + c0.x, c1.w + c1.x};\n")]) != 0,
              "duplicate primitives: a Gribb-Hartmann row combination on "
              "columns is a finding")
        check(run([script, "--root", case(
            "planes_array", "renderer/src/a.cpp",
            "// Purpose.\nauto p = vp[3] - vp[1];\n")]) != 0,
              "duplicate primitives: a row combination on a float array is "
              "a finding")
        check(run([script, "--root", case(
            "divide", "renderer/src/a.cpp",
            "// Purpose.\nworld.x /= world.w;\n")]) != 0,
              "duplicate primitives: a perspective divide is a finding")
        check(run([script, "--root", case(
            "reciprocal", "editor/src/a.cpp",
            "// Purpose.\nconst float invW = 1.0F / clip.w;\n")]) != 0,
              "duplicate primitives: a reciprocal of w is a finding")
        check(run([script, "--root", case(
            "not_planes", "physics/src/a.cpp",
            "// Purpose.\nauto q = a.w * b.x + a.x * b.w;\n"
            "auto v = a.w + b.x;\nauto r = m[3] + n[0];\n")]) == 0,
              "duplicate primitives: products and mixed operands are not a "
              "frustum or an unprojection")
        check(run([script, "--root", case(
            "point_copy", "physics/src/a.cpp",
            "// Purpose.\n[[nodiscard]] math::Vec3 transform_point(const "
            "math::Mat4 &m,\n")]) != 0,
              "duplicate primitives: a private transform_point is a finding")
        check(run([script, "--root", case(
            "point_call", "editor/src/a.cpp",
            "// Purpose.\nconst math::Vec3 p = math::transform_point(m, q);\n"
            "math::transform_aabb(m, c, h, &oc, &oh);\n")]) == 0,
              "duplicate primitives: calling the transforms is not a copy")
        check(run([script, "--root", case(
            "collider_copy", "scripting/src/a.cpp",
            "// Purpose.\nhullSource = runtime::HullSource::Pyramid;\n")]) != 0,
              "duplicate primitives: assigning a primitive hull is a copy")
        check(run([script, "--root", case(
            "pyramid_extents", "editor/src/a.cpp",
            "// Purpose.\nc.halfExtents = math::Vec3(0.5F, 0.5F, 0.58F);\n")]) != 0,
              "duplicate primitives: the pyramid's extents are a copy")
        check(run([script, "--root", case(
            "hull_range", "runtime/src/a.cpp",
            "// Purpose.\nif (v > static_cast<int>(HullSource::Pyramid)) {}\n"
            "Collider c = runtime::primitive_collider(shape);\n")]) == 0,
              "duplicate primitives: range-checking a hull source or asking "
              "the owner is not a copy")
        frustum_owner = write_comment_fixture(
            tmp / "frustum_owner", "math/include/engine/math/frustum.h",
            "// Purpose.\nauto p = c0.w + c0.x;\nfloat i = 1.0F / w.w;\n")
        check(run([script, "--root", str(frustum_owner)]) == 0,
              "duplicate primitives: the frustum header owns extraction and "
              "unprojection")
        owner = write_comment_fixture(
            tmp / "owner", "core/include/engine/core/hash.h",
            "// Purpose.\nconstexpr auto p = 1099511628211ULL;\n")
        check(run([script, "--root", str(owner)]) == 0,
              "duplicate primitives: the canonical owner may hold the "
              "constants")
        check(run([script, "--root", str(tmp / "empty")]) == 0,
              "duplicate primitives: an empty tree passes")

    check_checkout([script],
          "duplicate primitives: this checkout passes the gate")


def test_doc_reference_gate():
    """The document reference gate must reject a backticked path, a
    relative link and a test name that no longer exist, accept ones that
    do (and a ctest -R prefix), skip fenced code, templates and prose
    that only looks like a path, and pass this checkout."""
    script = str(TOOLS / "check_doc_references.py")

    def tree(tmp, name, doc_text, files=(), cmake=""):
        root = tmp / name
        (root / "docs").mkdir(parents=True)
        (root / "docs" / "guide.md").write_text(doc_text, encoding="utf-8")
        for rel in files:
            path = root / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("x\n", encoding="utf-8")
        (root / "tests").mkdir(exist_ok=True)
        (root / "tests" / "CMakeLists.txt").write_text(cmake,
                                                        encoding="utf-8")
        return str(root)

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        check(run([script, "--root", tree(
            tmp, "gone", "See `core/src/gone.cpp`.\n")]) != 0,
              "doc references: a backticked path that is gone is a finding")
        check(run([script, "--root", tree(
            tmp, "here", "See `core/src/here.cpp:12-20`.\n",
            files=["core/src/here.cpp"])]) == 0,
              "doc references: an existing path with a line range passes")
        check(run([script, "--root", tree(
            tmp, "link", "Read [the plan](missing.md).\n")]) != 0,
              "doc references: a dead relative link is a finding")
        check(run([script, "--root", tree(
            tmp, "linkok", "Read [the plan](plan.md#top) or "
            "[the site](https://example.com/x).\n",
            files=["docs/plan.md"])]) == 0,
              "doc references: live links and URLs pass")
        check(run([script, "--root", tree(
            tmp, "test", "Run `engine_unit_renamed`.\n",
            cmake="engine_add_test_executable(engine_unit_current)\n")]) != 0,
              "doc references: an unregistered test name is a finding")
        check(run([script, "--root", tree(
            tmp, "prefix", "Run `-R engine_unit_cur` and engine_unit_current.\n",
            cmake="engine_add_test_executable(engine_unit_current)\n")]) == 0,
              "doc references: a registered name and a -R prefix pass")
        check(run([script, "--root", tree(
            tmp, "skip", "```\ncat core/src/gone.cpp\n```\n"
            "Template `tools/<name>/x.py`, glob `core/*.h`, prose `and/or`.\n")]) == 0,
              "doc references: fenced code, templates and prose are skipped")

    check_checkout([script],
          "doc references: this checkout's documents reference only what exists")


def test_array_value_init_gate():
    """The array value-initialization gate must reject an empty braced
    initializer on a large or template-sized array of non-scalar type,
    pass scalar, enum-alias and small arrays and the parenthesized form,
    rewrite findings with --fix, and pass this checkout."""
    script = str(TOOLS / "check_array_value_init.py")

    def tree(tmp, name, text):
        root = tmp / name
        (root / "core" / "include").mkdir(parents=True)
        (root / "core" / "include" / "store.h").write_text(text, encoding="utf-8")
        return root

    head = ("#include <array>\n#include <cstdint>\n"
            "struct Node { float x = 0.0F; };\n"
            "enum class Kind : std::uint8_t { A };\n"
            "using Id = std::uint32_t;\n"
            "inline constexpr std::size_t kMaxNodes = 4096U;\n"
            "inline constexpr std::size_t kFew = 8U;\n")
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        check(run([script, "--root", str(tree(
            tmp, "large", head + "struct S { std::array<Node, kMaxNodes> nodes{}; };\n"))]) != 0,
              "array value-init: a braced large array of a class type is a finding")
        check(run([script, "--root", str(tree(
            tmp, "wrapped", head + "struct S { std::array<Node, kMaxNodes + 1U>\n"
            "      nodes{}; };\n"))]) != 0,
              "array value-init: a declaration that wraps is still read")
        check(run([script, "--root", str(tree(
            tmp, "template", head + "template <typename T, std::size_t N>\n"
            "struct S { std::array<T, N> items{}; };\n"))]) != 0,
              "array value-init: a template-sized array of a template type is a finding")
        check(run([script, "--root", str(tree(
            tmp, "scalar", head + "struct S { std::array<std::uint32_t, kMaxNodes> a{};\n"
            "  std::array<Kind, kMaxNodes> b{}; std::array<Id, kMaxNodes> c{};\n"
            "  std::array<const void *, kMaxNodes> d{};\n"
            "  std::array<std::array<char, 64>, kMaxNodes> e{}; };\n"))]) == 0,
              "array value-init: scalar, enum, alias, pointer and char-array elements pass")
        check(run([script, "--root", str(tree(
            tmp, "small", head + "struct S { std::array<Node, kFew> nodes{}; };\n"))]) == 0,
              "array value-init: an array below the threshold passes")
        check(run([script, "--root", str(tree(
            tmp, "paren", head + "struct S { std::array<Node, kMaxNodes> nodes =\n"
            "      std::array<Node, kMaxNodes>(); };\n"))]) == 0,
              "array value-init: the parenthesized form passes")
        fixed = tree(tmp, "fix", head + "struct S { std::array<Node, kMaxNodes> nodes{}; };\n")
        run([script, "--root", str(fixed), "--fix"])
        text = (fixed / "core" / "include" / "store.h").read_text(encoding="utf-8")
        check("nodes = std::array<Node, kMaxNodes>();" in text,
              "array value-init: --fix writes the parenthesized form")
        check(run([script, "--root", str(fixed)]) == 0,
              "array value-init: a fixed tree passes")

    check_checkout([script],
          "array value-init: this checkout has no braced large arrays")


def code_size_fixture(root, lines, baseline=None):
    """Plants one engine source of `lines` lines and, if given, a baseline;
    returns the fixture root."""
    source = root / "core" / "src" / "big.cpp"
    source.parent.mkdir(parents=True, exist_ok=True)
    source.write_text("int x;\n" * lines, encoding="utf-8")
    if baseline is not None:
        (root / "tools").mkdir(exist_ok=True)
        (root / "tools" / "code_size_baseline.json").write_text(
            json.dumps(baseline), encoding="utf-8")
    return root


def tidy_output(root, entries):
    """Builds clang-tidy size diagnostics for (path, name, line, cognitive,
    notes) entries under `root`; notes are the note texts to follow."""
    text = []
    for path, name, line, cognitive, notes in entries:
        where = f"{root}/{path}:{line}:6"
        subject = "lambda" if name is None else f"function '{name}'"
        if cognitive:
            text.append(f"{where}: warning: {subject} has cognitive "
                        f"complexity of {cognitive} (threshold 25) "
                        "[readability-function-cognitive-complexity]")
        if notes:
            text.append(f"{where}: warning: {subject} exceeds recommended "
                        "size/complexity thresholds [readability-function-size]")
            text += [f"{where}: note: {note}" for note in notes]
    return "\n".join(text) + "\n"


def test_code_size_files():
    """The file half of the size gate (decision 0025): a file over 1,000
    lines fails unless the baseline holds it at no more than its recorded
    size; a shrink fails until --update-baseline records it, and that
    option refuses to record a new or grown violation."""
    script = str(TOOLS / "check_code_size.py")
    recorded = {"files": {"core/src/big.cpp": 1200}, "functions": {}}
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        check(run([script, "files", "--root", str(code_size_fixture(
            tmp / "ok", 1000))]) == 0, "size: a 1,000-line file passes")
        check(run([script, "files", "--root", str(code_size_fixture(
            tmp / "new", 1001))]) != 0, "size: a new 1,001-line file fails")
        check(run([script, "files", "--root", str(code_size_fixture(
            tmp / "held", 1200, recorded))]) == 0,
              "size: a file at its recorded size passes")
        check(run([script, "files", "--root", str(code_size_fixture(
            tmp / "grew", 1201, recorded))]) != 0,
              "size: a recorded file that grew fails")
        shrunk = code_size_fixture(tmp / "shrank", 1100, recorded)
        check(run([script, "files", "--root", str(shrunk)]) != 0,
              "size: a shrink fails until the baseline records it")
        check(run([script, "files", "--root", str(shrunk),
                   "--update-baseline"]) == 0
              and run([script, "files", "--root", str(shrunk)]) == 0,
              "size: --update-baseline records a shrink")
        grown = code_size_fixture(tmp / "refuse", 1300, recorded)
        run([script, "files", "--root", str(grown), "--update-baseline"])
        check(run([script, "files", "--root", str(grown)]) != 0,
              "size: --update-baseline refuses to record growth")
    check_checkout([script, "files"],
                   "size: this checkout's engine files pass the gate")


def test_code_size_unread():
    """A file clang-tidy cannot read, or a compile database that names no
    engine source, has no long functions to report either. The size gate
    fails on both, and records neither as a tree whose functions all
    shrank."""
    script = str(TOOLS / "check_code_size.py")
    recorded = {"files": {}, "functions": {
        "core/src/big.cpp": {"big": {"lines": [90]}}}}
    with tempfile.TemporaryDirectory() as tmp:
        root = code_size_fixture(Path(tmp), 10, recorded)
        baseline = root / "tools" / "code_size_baseline.json"
        build = root / "build"
        build.mkdir()
        for name, said in (("core/src/big.cpp", "core/src/big.cpp"),
                           ("elsewhere/other.cpp", "no engine source")):
            (build / "compile_commands.json").write_text(json.dumps([
                {"directory": str(build), "command": "c++ -c x.cpp",
                 "file": str(root / name)}]), encoding="utf-8")
            # Python knows none of clang-tidy's options and exits with an
            # error, as clang-tidy does for a file it cannot parse.
            code, out = run_captured([
                script, "functions", "--root", str(root), "-p", str(build),
                "--clang-tidy", sys.executable, "--update-baseline"])
            check(code == 1 and said in out,
                  f"size: an unread {name} fails and is named")
            check(json.loads(baseline.read_text(encoding="utf-8")) == recorded,
                  f"size: an unread {name} leaves the baseline alone")


def test_code_size_functions():
    """The function half of the size gate, fed saved clang-tidy output: a
    header function reported by several translation units counts once,
    the deepest nesting is the measure, violations match by name rather
    than by line, and lambdas are held largest to largest."""
    script = str(TOOLS / "check_code_size.py")
    big = ("core/src/a.cpp", "big", 10, 40,
           ["90 lines including whitespace and comments (threshold 60)",
            "nesting level 5 starts here (threshold 4)",
            "nesting level 6 starts here (threshold 4)"])
    lam = ("core/src/a.cpp", None, 30, 30, [])
    header = ("core/include/engine/core/h.h", "inl", 3, 0,
              ["8 parameters (threshold 6)"])
    recorded = {"files": {}, "functions": {
        "core/src/a.cpp": {
            "big": {"cognitive": [40], "lines": [90], "nesting": [6]},
            "<lambda>": {"cognitive": [30]}},
        "core/include/engine/core/h.h": {"inl": {"parameters": [8]}}}}
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        root = code_size_fixture(tmp / "fn", 10, recorded)
        saved = tmp / "tidy.txt"

        def verdict(entries):
            saved.write_text(tidy_output(root, entries), encoding="utf-8")
            return run([script, "functions", "--root", str(root),
                        "--from-output", str(saved)])

        check(verdict([big, lam, header, header]) == 0,
              "size: recorded functions pass; a header counts once")
        moved = ("core/src/a.cpp", "big", 500) + big[3:]
        check(verdict([moved, lam, header]) == 0,
              "size: moving a function inside its file changes nothing")
        check(verdict([big, lam, header,
                       ("core/src/a.cpp", "fresh", 80, 26, [])]) != 0,
              "size: a new over-limit function fails")
        check(verdict([big, ("core/src/a.cpp", None, 30, 31, []), header])
              != 0, "size: a recorded lambda that grew fails")
        check(verdict([big, lam]) != 0,
              "size: a recorded violation that disappeared fails until "
              "the baseline drops it")


def test_component_cycle_gate():
    """Two components that include each other are a cycle; a baseline that
    holds the cycle lets it through, one that does not refuses it, a cycle
    that grew past its baseline group is refused, and a baseline group the
    tree no longer has is reported so the baseline keeps shrinking."""
    gate = str(TOOLS / "check_component_cycles.py")
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        src = root / "core" / "src"
        src.mkdir(parents=True)
        (src / "a.h").write_text("#pragma once\n")
        (src / "a.cpp").write_text('#include "a.h"\n#include "b.h"\n')
        (src / "b.h").write_text("#pragma once\n")
        (src / "b.cpp").write_text('#include "b.h"\n')
        empty = root / "empty.json"
        empty.write_text('{"cycles": []}\n')
        check(run([gate, "--root", tmp, "--baseline", str(empty)]) == 0,
              "component cycles: an acyclic tree passes")
        (src / "b.cpp").write_text('#include "b.h"\n#include "a.h"\n')
        code, out = run_captured([gate, "--root", tmp, "--baseline", str(empty)])
        check(code == 1 and "core:a, core:b" in out and "src/b.cpp:2" in out,
              "component cycles: a new cycle is refused with its include")
        held = root / "held.json"
        held.write_text('{"cycles": [["core:a", "core:b"]]}\n')
        check(run([gate, "--root", tmp, "--baseline", str(held)]) == 0,
              "component cycles: a cycle the baseline holds passes")
        hooks = root / "core" / "test_hooks"
        hooks.mkdir()
        (hooks / "a_test_hooks.h").write_text("#pragma once\n")
        (src / "b.cpp").write_text('#include "b.h"\n'
                                   '#include "a_test_hooks.h"\n')
        check(run([gate, "--root", tmp, "--baseline", str(empty)]) == 1,
              "component cycles: a component's test hooks are its own files")
        (src / "c.h").write_text('#pragma once\n#include "a.h"\n')
        (src / "a.cpp").write_text('#include "a.h"\n#include "b.h"\n'
                                   '#include "c.h"\n')
        (src / "b.cpp").write_text('#include "b.h"\n#include "c.h"\n')
        check(run([gate, "--root", tmp, "--baseline", str(held)]) == 1,
              "component cycles: a cycle that grew past its group is refused")
        check(run([gate, "--root", tmp, "--baseline", str(held),
                   "--update-baseline"]) == 1,
              "component cycles: a grown cycle is never recorded")
        for name in ("a.cpp", "b.cpp"):
            (src / name).write_text(f'#include "{name[0]}.h"\n')
        code, out = run_captured([gate, "--root", tmp, "--baseline", str(held)])
        check(code == 1 and "shrank or went" in out,
              "component cycles: a fixed cycle still in the baseline is reported")
        check(run([gate, "--root", tmp, "--baseline", str(held),
                   "--update-baseline"]) == 0 and
              json.loads(held.read_text()) == {"cycles": []},
              "component cycles: recording the fix empties the baseline")


def test_product_reach_gate():
    """What only tests call stays out of the product. A function no product
    source calls is refused, in a public header or a private one, and a
    call under ENGINE_TEST_HOOKS is none; a hook no test uses and a product
    function named for tests are refused too; and the baseline of older
    functions only shrinks."""
    gate = str(TOOLS / "check_product_reach.py")
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        held = root / "held.json"
        header = "core/include/engine/core/thing.h"

        def write(path, text):
            target = root / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(text, encoding="utf-8")

        def record(rows):
            held.write_text(json.dumps({"unreached": rows}), encoding="utf-8")

        def audit(*options):
            return run_captured([gate, "--root", tmp, "--baseline", str(held),
                                 *options])

        def thing(calls="", declares=""):
            """A module: `called` has a caller, and `declares` is added to
            its public header, `calls` to its source."""
            write(header, "#pragma once\nnamespace engine {\n"
                          "int called(int value) noexcept;\n" + declares +
                          "struct Thing {\n  int size() const { return 1; }\n"
                          "};\n}\n")
            write("core/src/thing.cpp",
                  "namespace engine {\n"
                  "int called(int value) noexcept { return value; }\n"
                  "int lone() noexcept { return 2; }\n"
                  "int run(const Thing &t) { return called(t.size()); }\n" +
                  calls + "}\n")

        lone = "int lone() noexcept;\n"
        write("tests/thing_test.cpp", "int main() { return lone(); }\n")
        record({})
        thing()
        check(audit()[0] == 0, "product reach: a tree whose every function "
                               "has a caller passes")
        thing(declares=lone)
        code, out = audit()
        check(code == 1 and header + ":4: lone:" in out and "called" not in out,
              "product reach: a function only a test calls is refused")
        thing(declares=lone, calls="// lone();\nconst char *k = \"lone()\";\n")
        check(audit()[0] == 1,
              "product reach: a comment and a literal are no call")
        thing(declares=lone, calls="int more() { return lone(); }\n")
        check(audit()[0] == 0, "product reach: a call from the product passes")
        thing(declares=lone, calls="#if defined(ENGINE_TEST_HOOKS)\n"
                                   "int more() { return lone(); }\n#endif\n")
        check(audit()[0] == 1,
              "product reach: a call under ENGINE_TEST_HOOKS is none")
        thing(declares=lone, calls="#if defined(ENGINE_TEST_HOOKS)\n"
                                   "int more();\n#else\n"
                                   "int more() { return lone(); }\n#endif\n")
        check(audit()[0] == 0,
              "product reach: a call in a build without the tests passes")
        thing(declares="// LUA_BIND: lone() -> int\n" + lone)
        check(audit()[0] == 0,
              "product reach: the generated bindings call what they bind")
        thing()
        write("core/src/detail.h", "#pragma once\n" + lone)
        code, out = audit()
        check(code == 1 and "core/src/detail.h:2: lone:" in out,
              "product reach: a private header is held to the same")

        # The baseline: it lets its own functions through, follows one to
        # another header, reports one that is called by now, and takes no
        # new one.
        record({"core/src/detail.h": ["lone"]})
        check(audit()[0] == 0, "product reach: a recorded function passes")
        (root / "core/src/detail.h").unlink()
        write("core/src/other.h", "#pragma once\n" + lone)
        check(audit()[0] == 1 and audit("--update-baseline")[0] == 0
              and json.loads(held.read_text(encoding="utf-8")) ==
              {"unreached": {"core/src/other.h": ["lone"]}},
              "product reach: a recorded function that moved is recorded there")
        thing(calls="int more() { return lone(); }\n")
        code, out = audit()
        check(code == 1 and "run --update-baseline" in out,
              "product reach: a recorded function called by now is reported")
        check(audit("--update-baseline")[0] == 0 and
              json.loads(held.read_text(encoding="utf-8")) == {"unreached": {}},
              "product reach: recording it empties the baseline")
        thing()
        check(audit("--update-baseline")[0] == 1 and
              json.loads(held.read_text(encoding="utf-8")) == {"unreached": {}},
              "product reach: a new function is never recorded")
        (root / "core/src/other.h").unlink()

        # Hooks: one a test uses passes, one none uses is refused, and a
        # function named for tests stands under ENGINE_TEST_HOOKS or fails.
        write("core/test_hooks/thing_test_hooks.h", "#pragma once\n" + lone)
        check(audit()[0] == 0, "product reach: a hook a test uses passes")
        write("core/test_hooks/thing_test_hooks.h",
              "#pragma once\n" + lone + "void forgotten() noexcept;\n")
        code, out = audit()
        check(code == 1 and "forgotten: no test uses this hook" in out,
              "product reach: a hook no test uses is refused")
        (root / "core/test_hooks/thing_test_hooks.h").unlink()
        named = "void reset_for_tests() {}\n"
        thing(calls=named)
        check(audit()[0] == 1,
              "product reach: a product function named for tests is refused")
        thing(calls="#if defined(ENGINE_TEST_HOOKS)\n" + named + "#endif\n")
        check(audit()[0] == 0,
              "product reach: the same under ENGINE_TEST_HOOKS passes")
    check_checkout([gate], "product reach: this checkout passes the gate")


def test_vfs_bypass_gate():
    """Code outside core reads its files through the VFS. A call for the OS
    path behind a virtual one is refused, a wrapper's call among them, and
    one in core, a comment and a literal are none; and the baseline of older
    calls only shrinks, following one that moves inside its module."""
    gate = str(TOOLS / "check_vfs_bypass.py")
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        held = root / "held.json"

        def write(path, text):
            target = root / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(text, encoding="utf-8")

        def record(calls):
            held.write_text(json.dumps({"calls": calls}), encoding="utf-8")

        def recorded():
            return json.loads(held.read_text(encoding="utf-8"))["calls"]

        def audit(*options):
            return run_captured([gate, "--root", tmp, "--baseline", str(held),
                                 *options])

        def loader(*body, path="renderer/src/loader.cpp"):
            write(path, "bool load(const char *path) {\n  char os[64] = {};\n" +
                  "".join(body) + "  return true;\n}\n")

        resolve = "  core::vfs_resolve_os_path(path, os, sizeof(os));\n"
        write("core/src/vfs.cpp",
              "bool vfs_resolve_os_path(const char *path, char *out);\n"
              "bool open(const char *path, char *out) {\n"
              "  return vfs_resolve_os_path(path, out);\n}\n")
        record({})
        loader()
        check(audit()[0] == 0, "vfs bypass: core resolves its own paths")
        loader(resolve)
        code, out = audit()
        check(code == 1 and "renderer/src/loader.cpp: 1 more" in out and
              "line(s) 3:" in out,
              "vfs bypass: a new call is refused, with its line")
        loader("  // core::vfs_resolve_os_path(path, os, 64);\n",
               '  log("vfs_resolve_os_path(");\n')
        check(audit()[0] == 0,
              "vfs bypass: a comment and a literal are no call")
        loader("  resolve_document_path(path, os, sizeof(os));\n")
        check(audit()[0] == 1, "vfs bypass: a wrapper's call is refused")
        write("renderer/src/loader.cpp",
              "bool resolve_document_path(const char *path, char *out);\n")
        check(audit()[0] == 0,
              "vfs bypass: a wrapper's own declaration is no call")

        # The baseline: it lets the calls it counts through, and not one
        # more; it reports one that is gone, and records no new one.
        record({"renderer/src/loader.cpp": 1})
        loader(resolve)
        check(audit()[0] == 0, "vfs bypass: a recorded call passes")
        loader(resolve, resolve)
        check(audit()[0] == 1 and audit("--update-baseline")[0] == 1 and
              recorded() == {"renderer/src/loader.cpp": 1},
              "vfs bypass: one more in the same file is refused, not recorded")
        loader()
        loader(resolve, path="renderer/src/reader.cpp")
        code, out = audit()
        check(code == 1 and "more call(s)" not in out,
              "vfs bypass: a call that moved in its module is no new one")
        check(audit("--update-baseline")[0] == 0 and
              recorded() == {"renderer/src/reader.cpp": 1},
              "vfs bypass: it is recorded where it went")
        loader(path="renderer/src/reader.cpp")
        loader(resolve, path="audio/src/loader.cpp")
        check(audit("--update-baseline")[0] == 1,
              "vfs bypass: a call in another module is a new one")
        loader(path="audio/src/loader.cpp")
        check(audit()[0] == 1 and audit("--update-baseline")[0] == 0 and
              recorded() == {},
              "vfs bypass: a call that is gone leaves the baseline")
    spec = importlib.util.spec_from_file_location("check_vfs_bypass", gate)
    bypass = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(bypass)
    headers = "".join(path.read_text(encoding="utf-8-sig")
                      for path in bypass.sources(REPO, ENGINE_SOURCE_ROOTS)
                      if path.suffix == ".h")
    check(all(f"{name}(" in headers for name in bypass.RESOLVERS),
          "vfs bypass: every resolver it counts still exists")
    check_checkout([gate], "vfs bypass: this checkout passes the gate")


def main():
    test_coverage_gate()
    test_perf_gate_verdicts()
    test_perf_gate_attempts()
    test_perf_gate_outlives_a_failed_benchmark()
    test_perf_gate_covers_every_benchmark()
    test_metadata_path_check()
    test_binding_generator()
    test_module_dependency_gate()
    test_dependency_pin_gate()
    test_content_attributes_gate()
    test_test_timing_gate()
    test_source_comment_prefixes()
    test_comment_quality_gate()
    test_error_handling_gate()
    test_portable_fopen_gate()
    test_duplicate_primitive_gate()
    test_asset_identity_gate()
    test_shader_variant_gate()
    test_doc_reference_gate()
    test_array_value_init_gate()
    test_code_size_files()
    test_code_size_functions()
    test_code_size_unread()
    test_component_cycle_gate()
    test_product_reach_gate()
    test_vfs_bypass_gate()
    if failures:
        print(f"\nFAILED ({len(failures)} failure(s))")
        return 1
    print("\nAll tool gate self-tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
