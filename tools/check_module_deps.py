#!/usr/bin/env python3
"""Audit first-party include edges against the declared module graph.

CLAUDE.md requires dependencies to "flow strictly downward, no cycles or
sideways deps". Until now that rule was [REVIEW]-only, which is how the
issue #309 cycle accumulated 37 upward include sites across 20 scripting
TUs without tripping anything. This gate makes the target graph the
enforced source of truth, in the shape of the existing comment audits:
it reports findings and exits non-zero, and CI holds it at zero.

Nine checks, one root cause each:

  1. Declared-graph direction. Every `#include "engine/<module>/..."`
     — quoted or angle-bracketed — is validated against
     ALLOWED_DEPENDENCIES below. The declared chain in
     CLAUDE.md describes DIRECTION, not adjacency, so reaching past a
     tier downward (editor -> renderer) is legal while anything upward
     (scripting -> runtime) or sideways (scripting -> physics) is not.

  2. Cross-module private headers. An include that resolves only into
     another module's src/ or test_hooks/ bypasses that module's public
     surface.
     The one sanctioned case is editor -> runtime/src/component_registry.h
     (issue #156), which is allowlisted rather than special-cased.

  3. Hand-wired foreign include directories. A `*_INCLUDE_DIRS` entry
     pointing into another module grants header access without declaring
     the dependency, so CMake's usage requirements stop being the source
     of truth. A dependency is expressed only as a dep on the target.

  4. Public-header dependency visibility. A module whose PUBLIC headers
     include `engine/<other>/...` must declare `engine_<other>` as a
     PUBLIC dep. Declaring it PRIVATE (or not at all) leaves consumers
     compiling through some other dep's transitive usage requirements —
     `engine_physics` reached core only via `engine_math`, so dropping
     math's core dep would have broken every physics consumer at once.
     Same root cause as check 3, one level up: the dep graph, not luck,
     has to carry the headers a public surface needs.

  5. SDL containment. SDL is the platform layer's implementation detail
     (issue #312): an `#include <SDL3/...>` -- or of the ImGui SDL3
     backend header, which declares SDL types -- is legal only in the
     files SANCTIONED_SDL_USERS names, the platform layer itself and the
     one editor TU that drives the ImGui backend. Every other user is a
     place the rest of the engine learned SDL's vocabulary, and each one
     that exists today is listed in KNOWN_SDL_USERS with the #312 item
     that removes it -- none remain. Includes are what spread it: seven
     editor TUs carried SDL and the backend header with no symbol from
     either, and nothing noticed until an audit counted them.

  6. Link edges. Every `engine_<module>` target an audited module's
     CMakeLists names (a dependency list, a target_link_libraries line, a
     WHOLE_ARCHIVE link) must be one its declared set allows. Checks 1-4
     read headers, and a link needs none: the player (decision 0016,
     point 4) linking engine_editor whole-archive would pass them all.

  7. Web branches. An `#if` on ENGINE_PLATFORM_WEB is legal only in the
     platform layer's own sources (core/src/platform*). Elsewhere what a
     platform does differently is a PlatformCaps field or a per-OS
     translation unit chosen in CMake (issue #312 item 10).

  8. Scripting service domains. Scripting reaches the runtime through one
     table per domain (engine/scripting/services/), and a scripting file
     includes only the domains SCRIPTING_SERVICE_DOMAINS lists for it,
     plus World access, which every binding builds on (issue #1316). The
     aggregate RuntimeServices is the binder's alone. One table of 125
     functions had every binding file seeing, and recompiling for, every
     domain. An entry its file stopped using is a finding.

  9. Scripting's core reach. Core is below scripting, so including it is
     a legal edge, but a core system (input, touch, the console registry,
     the VFS) is engine state a script reaches around the World tables.
     Leaf utilities in SCRIPTING_OPEN_CORE are open to every scripting
     file; each system in SCRIPTING_CORE_SYSTEMS only to the files listed
     for it (issue #1317). Eight binding files included core input and
     called none of it before this check.

Today's known violations are listed in KNOWN_VIOLATIONS with the issue
that tracks each. An entry that no longer matches anything is itself a
finding, so entries cannot be left behind once fixed: the fix that
removes the last site of a tracked edge must delete its entries in the
same commit, and the gate is red on that fix's base revision. Adding a
new entry is not mechanically prevented — that half stays [REVIEW].

Check 4 carries no allowlist: the two gaps it found on the tree
(engine_physics -> core, engine_runtime -> content) are fixed in the
commit that adds it, so it starts and stays at zero.

What this gate still does NOT see: the opposite visibility direction, a
PUBLIC dep no public header needs (issue #311 lists `engine_lua` on
engine_scripting, fixed by hand alongside check 4). Deciding that a dep
is unnecessary means proving no consumer relies on the propagation,
which include edges alone cannot show — and for a third-party target
like `engine_lua` there is no `engine/<module>/` include to count in the
first place. That direction remains a [REVIEW] concern.

Tests are deliberately out of scope: test targets legitimately reach
into module src/ directories through PRIVATE_INCLUDE_DIRS to exercise
internal APIs, which is the established pattern, not a layering break.

Usage:
  python tools/check_module_deps.py           # report, exit 1 on findings
  python tools/check_module_deps.py --root DIR  # audit an alternate tree
"""

from __future__ import annotations

import argparse
import pathlib
import re
from collections.abc import Iterator

# Every dependency each module may express, as the transitive downward
# closure of the CLAUDE.md chain
# (app -> editor -> runtime -> renderer/physics/scripting/audio ->
#  content -> core/math) with the two documented narrowings applied:
# `content` depends only on `core`, and within the bottom tier the
# direction is math -> core, never the reverse. The mid-tier
# subsystem modules are siblings and so are absent from each other's
# sets; they meet only in `runtime`, which owns the bridges.
ALLOWED_DEPENDENCIES: dict[str, frozenset[str]] = {
    "core": frozenset(),
    "math": frozenset({"core"}),
    "content": frozenset({"core"}),
    "renderer": frozenset({"content", "core", "math"}),
    "physics": frozenset({"content", "core", "math"}),
    # The navigation mesh is pure geometry over math and core; the runtime
    # feeds it the level through a sampler, so it never sees physics.
    "navigation": frozenset({"core", "math"}),
    "scripting": frozenset({"content", "core", "math"}),
    "audio": frozenset({"content", "core", "math"}),
    "runtime": frozenset(
        {
            "renderer",
            "physics",
            "navigation",
            "scripting",
            "audio",
            "content",
            "core",
            "math",
        }
    ),
    "editor": frozenset(
        {
            "runtime",
            "renderer",
            "physics",
            "navigation",
            "scripting",
            "audio",
            "content",
            "core",
            "math",
        }
    ),
    "app": frozenset(
        {
            "editor",
            "runtime",
            "renderer",
            "physics",
            "navigation",
            "scripting",
            "audio",
            "content",
            "core",
            "math",
        }
    ),
    # The player runs a game without the editor (decision 0016, point 4):
    # the runtime and everything under it, and nothing from editor/.
    "player": frozenset(
        {
            "runtime",
            "renderer",
            "physics",
            "navigation",
            "scripting",
            "audio",
            "content",
            "core",
            "math",
        }
    ),
    # Offline tools sit above the engine and consume it like an
    # application would; they are never consumed by it.
    "tools": frozenset(
        {
            "editor",
            "runtime",
            "renderer",
            "physics",
            "navigation",
            "scripting",
            "audio",
            "content",
            "core",
            "math",
        }
    ),
}

# Directories that carry a module's own headers, in resolution order, and
# those of them no other module may read: its implementation, and what it
# opens to the suites in tests/ alone.
MODULE_SOURCE_DIRS: tuple[str, ...] = ("include", "src", "test_hooks")
MODULE_PRIVATE_DIRS: tuple[str, ...] = ("src", "test_hooks")

CPP_SUFFIXES = frozenset({".cpp", ".cc", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl"})

# Both include forms. Angle brackets are matched too: `#include
# <engine/runtime/world.h>` names a first-party header just as surely as
# the quoted spelling, and would otherwise bypass the direction, sibling
# and content-purity rules entirely. There are no angle-bracket
# first-party includes in the tree today, so this closes the hole before
# it is used rather than after.
INCLUDE_RE = re.compile(r'^\s*#\s*include\s+["<]([^">]+)[">]')
ENGINE_INCLUDE_RE = re.compile(r"^engine/([a-z_]+)/")

# A CMake path token ending at a module header directory, in any of the
# spellings that reach the same place: ${CMAKE_SOURCE_DIR}/runtime/include,
# its PROJECT_SOURCE_DIR synonym, and the relative forms
# (${CMAKE_CURRENT_SOURCE_DIR}/../runtime/include, ../runtime/include).
# Matching the spelling is not enough — the path is resolved below, so
# every form is judged by where it lands.
CMAKE_DIR_TOKEN_RE = re.compile(
    r"(?:\$\{(?P<variable>[A-Za-z0-9_]+)\})?(?P<path>[A-Za-z0-9_./]*)"
    r"/(?P<subdirectory>include|src|test_hooks)\b"
)

# A CMake call, for the visibility check: the command name and the
# opening paren, from which the matching close paren is scanned.
CMAKE_CALL_RE = re.compile(r"(?P<command>[A-Za-z_][A-Za-z0-9_]*)\s*\(")

# The helpers in cmake/EngineHelpers.cmake that declare a module's
# library, and every keyword that ends one of their sections.
ENGINE_LIBRARY_HELPERS = frozenset(
    {"engine_add_module_library", "engine_add_header_library"}
)
ENGINE_HELPER_KEYWORDS = frozenset(
    {
        "SOURCES",
        "PUBLIC_INCLUDE_DIRS",
        "PRIVATE_INCLUDE_DIRS",
        "PUBLIC_DEPS",
        "PRIVATE_DEPS",
        "PCH",
    }
)

# The visibility keywords of a raw target_link_libraries call.
CMAKE_LINK_VISIBILITIES = frozenset({"PUBLIC", "PRIVATE", "INTERFACE"})

# The CMake variables this gate can resolve. Anything else (a
# third-party ${ENGINE_STB_INCLUDE_DIR}, say) names no module and is
# skipped rather than guessed at.
CMAKE_ROOT_VARIABLES = frozenset({"CMAKE_SOURCE_DIR", "PROJECT_SOURCE_DIR"})
CMAKE_CURRENT_VARIABLES = frozenset(
    {"CMAKE_CURRENT_SOURCE_DIR", "CMAKE_CURRENT_LIST_DIR"}
)

# Violations that exist today, each tracked by an open issue. Entries are
# exact so that fixing one site removes exactly one line; a stale entry
# fails the audit, which is what keeps the list shrinking to empty.
#
# Direction and private-header findings: (source file, included path).
KNOWN_VIOLATIONS: dict[tuple[str, str], str] = {
    # Sanctioned exception, recorded in docs/architecture.md rather than pending a
    # fix: the editor generates its Inspector dispatch from the runtime's
    # X-macro component table so a new persistent component cannot skip
    # the Inspector (issue #156). Kept here, not hard-coded, so it stays
    # visible as the single crossing it is.
    (
        "editor/src/editor_component_registry.h",
        "component_registry.h",
    ): "sanctioned: issue #156 Inspector metadata generated from the runtime registry",
}

# Hand-wired foreign include directories that exist today:
# (CMakeLists path, granted module, granted subdirectory).
KNOWN_CMAKE_GRANTS: dict[tuple[str, str, str], str] = {
    (
        "editor/CMakeLists.txt",
        "runtime",
        "src",
    ): "sanctioned: issue #156 component registry, paired with the include above",
}


# Check 5: an include that brings SDL's types into a file.
SDL_INCLUDE_RE = re.compile(r"^(SDL3/|backends/imgui_impl_sdl3\.h$)")

# Where SDL belongs. Part of the rule rather than exceptions to it, so they
# hold on any root, the gate's self-tests included.
SANCTIONED_SDL_USERS: dict[str, str] = {
    "core/src/platform.cpp": "the platform layer SDL is the implementation of",
    "core/src/platform_cursor.cpp":
        "the platform layer's mouse capture and cursor modes",
    "core/src/platform_desktop.cpp":
        "the user's folders and the system's file manager, asked through SDL",
    "core/src/platform_file_dialogs.cpp":
        "SDL's native dialogs and their filter and window types",
    "core/src/platform_process_sdl.cpp":
        "SDL's process API, the child-process runner's POSIX backend (#421)",
    "core/src/platform_splash.cpp":
        "the window shown as a splash while a run opens",
    "core/src/platform_synthetic_input.cpp":
        "the simulated keys, text and pointer steps, which are SDL events",
    "core/src/platform_window_frame.cpp":
        "SDL's borderless windows and hit testing for the app-drawn frame",
    "core/src/platform_window_icon.cpp":
        "the icon a window carries itself, set through SDL",
    "editor/src/editor.cpp": "the ImGui SDL3 backend's one driver",
}

# Where SDL is today and should not be, each with the issue that removes
# it. Empty: the typed platform event took SDL out of input, touch and the
# frame pipeline, and the window surface took it out of the editor's
# document code. An entry that stops matching is a finding, so this stays
# empty unless someone deliberately adds a tracked exception.
KNOWN_SDL_USERS: dict[str, str] = {}


# Check 7: a build-time branch on the web platform macro. What differs per
# platform is a PlatformCaps field or a per-OS translation unit chosen in
# CMake (issue #312 item 10), so the macro is the platform layer's alone.
WEB_PLATFORM_BRANCH_RE = re.compile(
    r"^\s*#\s*(?:if|ifdef|ifndef|elif)\b.*\bENGINE_PLATFORM_WEB\b", re.MULTILINE
)


def sanctioned_web_platform_branch(relative: str) -> bool:
    """The platform layer's own sources may branch on the web macro."""
    return relative.startswith("core/src/platform")


class Finding:
    """One layering violation, rendered as a single report line."""

    def __init__(self, location: str, message: str) -> None:
        self.location = location
        self.message = message

    def __str__(self) -> str:
        return f"  {self.location}: {self.message}"


def module_of(root: pathlib.Path, path: pathlib.Path) -> str | None:
    """Returns the audited module a file belongs to, if any."""
    try:
        relative = path.relative_to(root)
    except ValueError:
        return None
    top = relative.parts[0] if relative.parts else ""
    return top if top in ALLOWED_DEPENDENCIES else None


def audited_sources(root: pathlib.Path) -> list[pathlib.Path]:
    """Returns every C++ source and header inside an audited module."""
    found: list[pathlib.Path] = []
    for module in sorted(ALLOWED_DEPENDENCIES):
        module_dir = root / module
        if not module_dir.is_dir():
            continue
        for path in sorted(module_dir.rglob("*")):
            if path.is_file() and path.suffix.lower() in CPP_SUFFIXES:
                found.append(path)
    return found


def included_paths(path: pathlib.Path) -> list[str]:
    """Returns the include paths a file names, in file order."""
    try:
        text = path.read_text(encoding="utf-8")
    except UnicodeDecodeError:
        text = path.read_text(encoding="utf-8-sig")
    includes: list[str] = []
    for line in text.splitlines():
        match = INCLUDE_RE.match(line)
        if match is not None:
            includes.append(match.group(1))
    return includes


def resolves_locally(
    root: pathlib.Path, source: pathlib.Path, module: str, include: str
) -> bool:
    """Returns whether an include resolves inside its own module."""
    neighbour = source.parent / include
    if neighbour.is_file():
        # A `..` path can climb out of the module while still resolving
        # next to the file, which would otherwise be the way around the
        # private-header check below.
        return is_inside(root / module, neighbour)
    return any(
        (root / module / directory / include).is_file()
        for directory in MODULE_SOURCE_DIRS
    )


def is_inside(directory: pathlib.Path, path: pathlib.Path) -> bool:
    """Returns whether a resolved path lies within a directory."""
    try:
        path.resolve().relative_to(directory.resolve())
    except ValueError:
        return False
    return True


def foreign_private_owner(
    root: pathlib.Path, source: pathlib.Path, module: str, include: str
) -> str | None:
    """Returns the other module's folder that holds this header, if one
    does, as "<module>/<folder>"."""
    for other in sorted(ALLOWED_DEPENDENCIES):
        if other == module:
            continue
        for directory in MODULE_PRIVATE_DIRS:
            if (root / other / directory / include).is_file():
                return f"{other}/{directory}"
    # A `..` include that resolved next to the file but climbed out of
    # the module names its owner by where it landed, not by name.
    neighbour = source.parent / include
    if neighbour.is_file():
        landed = neighbour.resolve()
        owner = module_of(root.resolve(), landed)
        if owner is not None and owner != module:
            return "/".join(landed.relative_to(root.resolve()).parts[:2])
    return None


def check_include_edges(
    root: pathlib.Path, used: set[tuple[str, str]], allowlisted: bool
) -> list[Finding]:
    """Validates every first-party include against the declared graph."""
    findings: list[Finding] = []
    for source in audited_sources(root):
        module = module_of(root, source)
        if module is None:
            continue
        relative = source.relative_to(root).as_posix()
        allowed = ALLOWED_DEPENDENCIES[module]
        for include in included_paths(source):
            key = (relative, include)
            engine_match = ENGINE_INCLUDE_RE.match(include)
            if engine_match is not None:
                target = engine_match.group(1)
                if target == module or target not in ALLOWED_DEPENDENCIES:
                    continue
                if target in allowed:
                    continue
                if allowlisted and key in KNOWN_VIOLATIONS:
                    used.add(key)
                    continue
                findings.append(
                    Finding(
                        relative,
                        f'includes "{include}": {module} may not depend on '
                        f"{target}",
                    )
                )
                continue
            if resolves_locally(root, source, module, include):
                continue
            owner = foreign_private_owner(root, source, module, include)
            if owner is None:
                continue
            if allowlisted and key in KNOWN_VIOLATIONS:
                used.add(key)
                continue
            findings.append(
                Finding(
                    relative,
                    f'includes "{include}" from {owner}: a module\'s '
                    "private headers are not a public surface",
                )
            )
    return findings


def granted_modules(
    root: pathlib.Path, lists_file: pathlib.Path, line: str
) -> Iterator[tuple[str, str]]:
    """Yields each module and subdirectory a line's tokens name.

    Every token, not the first that resolves: CMake is whitespace-
    insensitive, so two directories on one line are two grants, and a
    line's verdict must not depend on their order. Own-module tokens are
    yielded too and filtered by the caller, which knows the module.
    """
    for match in CMAKE_DIR_TOKEN_RE.finditer(line):
        variable = match.group("variable")
        path = match.group("path")
        subdirectory = match.group("subdirectory")
        if variable is None:
            # No spelling test here: resolution is what decides, and a
            # bare word cannot reach this point anyway — the pattern
            # requires a `/` before the subdirectory. A relative path
            # that stays inside its own module resolves to that module
            # and the caller skips it.
            base = lists_file.parent
        elif variable in CMAKE_ROOT_VARIABLES:
            base = root
        elif variable in CMAKE_CURRENT_VARIABLES:
            base = lists_file.parent
        else:
            # A third-party or unknown variable names no module here.
            continue
        # Resolved rather than pattern-matched, so `../../core/include`,
        # `./../core/include` and `${CMAKE_SOURCE_DIR}/core/include` are
        # judged identically — by where they land, not how they are
        # spelled.
        resolved = (base / path.lstrip("/") / subdirectory).resolve()
        target = module_of(root, resolved)
        if target is not None:
            yield target, subdirectory


def check_cmake_grants(
    root: pathlib.Path, used: set[tuple[str, str, str]], allowlisted: bool
) -> list[Finding]:
    """Flags hand-wired include directories into other modules."""
    findings: list[Finding] = []
    for module in sorted(ALLOWED_DEPENDENCIES):
        module_dir = root / module
        if not module_dir.is_dir():
            continue
        # rglob, not one fixed path: a grant in a nested CMakeLists is the
        # same grant. tools/asset_packer/CMakeLists.txt carried three that
        # a top-level-only scan could not see.
        for lists_file in sorted(module_dir.rglob("CMakeLists.txt")):
            relative = lists_file.relative_to(root).as_posix()
            for number, line in enumerate(
                lists_file.read_text(encoding="utf-8").splitlines(), start=1
            ):
                reported: set[tuple[str, str]] = set()
                for target, subdirectory in granted_modules(
                    root, lists_file, line
                ):
                    # Per token, not per line: an own-module directory
                    # listed first must not excuse a foreign one after it.
                    if target == module:
                        continue
                    if (target, subdirectory) in reported:
                        continue
                    reported.add((target, subdirectory))
                    key = (relative, target, subdirectory)
                    if allowlisted and key in KNOWN_CMAKE_GRANTS:
                        used.add(key)
                        continue
                    findings.append(
                        Finding(
                            f"{relative}:{number}",
                            f"hand-wires {target}/{subdirectory}: declare a "
                            f"dep on engine_{target} instead so usage "
                            "requirements carry it",
                        )
                    )
    return findings


# `engine_<module>` as a whole CMake word: engine_editor, not
# engine_editor_app or engine_add_executable_target.
LINK_TARGET_RE = re.compile(r"(?<![\w$])engine_([a-z]+)(?![\w])")


def check_cmake_links(root: pathlib.Path) -> list[Finding]:
    """Flags an engine_<module> target a module's CMakeLists may not use."""
    findings: list[Finding] = []
    for module in sorted(ALLOWED_DEPENDENCIES):
        module_dir = root / module
        if not module_dir.is_dir():
            continue
        for lists_file in sorted(module_dir.rglob("CMakeLists.txt")):
            relative = lists_file.relative_to(root).as_posix()
            for number, line in enumerate(
                lists_file.read_text(encoding="utf-8").splitlines(), start=1
            ):
                code = line.split("#", 1)[0]
                for match in LINK_TARGET_RE.finditer(code):
                    target = match.group(1)
                    if (
                        target not in ALLOWED_DEPENDENCIES
                        or target == module
                        or target in ALLOWED_DEPENDENCIES[module]
                    ):
                        continue
                    findings.append(
                        Finding(
                            f"{relative}:{number}",
                            f"names engine_{target}, which {module} may not "
                            "depend on",
                        )
                    )
    return findings


def public_dependency_targets(root: pathlib.Path, module: str) -> set[str]:
    """Returns the targets a module declares as PUBLIC deps of its library.

    Both spellings that reach the same property: the helper call's
    PUBLIC_DEPS section and a raw target_link_libraries(... PUBLIC ...).
    INTERFACE counts alongside PUBLIC there: it propagates the dep's
    usage requirements to consumers just the same, and on a header-only
    target it is the only spelling CMake accepts — demanding PUBLIC of
    one would name a remedy CMake rejects outright.
    Only the module's own library target counts — a nested CMakeLists
    declaring a tool target says nothing about the module's surface.
    """
    library = f"engine_{module}"
    declared: set[str] = set()
    module_dir = root / module
    if not module_dir.is_dir():
        return declared
    for lists_file in sorted(module_dir.rglob("CMakeLists.txt")):
        text = strip_cmake_comments(lists_file.read_text(encoding="utf-8"))
        for call, arguments in cmake_calls(text):
            tokens = arguments.split()
            if not tokens or tokens[0] != library:
                continue
            if call == "target_link_libraries":
                declared |= tokens_in_section(
                    tokens[1:], {"PUBLIC", "INTERFACE"}, CMAKE_LINK_VISIBILITIES
                )
            elif call in ENGINE_LIBRARY_HELPERS:
                declared |= tokens_in_section(
                    tokens[1:], {"PUBLIC_DEPS"}, ENGINE_HELPER_KEYWORDS
                )
    return declared


def strip_cmake_comments(text: str) -> str:
    """Returns CMake text with `#` comments removed.

    A commented-out `PUBLIC_DEPS engine_core` declares nothing, and a
    prose comment naming a target must not be read as one either.
    """
    return "\n".join(line.split("#", 1)[0] for line in text.splitlines())


def cmake_calls(text: str) -> Iterator[tuple[str, str]]:
    """Yields each CMake call in the text as (command, argument text)."""
    for match in CMAKE_CALL_RE.finditer(text):
        depth = 1
        index = match.end()
        while index < len(text) and depth > 0:
            if text[index] == "(":
                depth += 1
            elif text[index] == ")":
                depth -= 1
            index += 1
        if depth == 0:
            yield match.group("command"), text[match.end() : index - 1]


def tokens_in_section(
    tokens: list[str], wanted: set[str], keywords: frozenset[str]
) -> set[str]:
    """Returns the tokens that follow a wanted keyword, up to the next one."""
    collected: set[str] = set()
    active = False
    for token in tokens:
        if token in keywords:
            active = token in wanted
            continue
        if active:
            collected.add(token)
    return collected


def check_public_dependency_visibility(root: pathlib.Path) -> list[Finding]:
    """Flags public headers whose module does not declare their dep PUBLIC."""
    findings: list[Finding] = []
    for module in sorted(ALLOWED_DEPENDENCIES):
        include_dir = root / module / "include"
        if not include_dir.is_dir():
            continue
        # First header per target, so one under-declared dep is one
        # finding with one place to look, not one per include site.
        needed: dict[str, tuple[pathlib.Path, str]] = {}
        for header in sorted(include_dir.rglob("*")):
            if not header.is_file() or header.suffix.lower() not in CPP_SUFFIXES:
                continue
            for include in included_paths(header):
                match = ENGINE_INCLUDE_RE.match(include)
                if match is None:
                    continue
                target = match.group(1)
                if target == module or target not in ALLOWED_DEPENDENCIES:
                    continue
                # An edge the graph forbids outright belongs to check 1;
                # reporting it here too would say the fix is to declare it.
                if target not in ALLOWED_DEPENDENCIES[module]:
                    continue
                needed.setdefault(target, (header, include))
        declared = public_dependency_targets(root, module)
        for target, (header, include) in sorted(needed.items()):
            if f"engine_{target}" in declared:
                continue
            findings.append(
                Finding(
                    header.relative_to(root).as_posix(),
                    f'includes "{include}" from a public header, but '
                    f"{module} does not declare engine_{target} as a PUBLIC "
                    "dep: consumers compile only through another dep's "
                    "transitive usage requirements",
                )
            )
    return findings


# Check 8: a scripting file that sees a service domain it has no reason to.
# Each domain's table has a header under engine/scripting/services/
# (issue #1316): a change to one domain then recompiles and re-reviews only
# the files that call it, and what a binding reaches is visible from its
# includes. World access is every binding's base and open to all of them;
# the aggregate RuntimeServices is the binder's alone, since it hands each
# table out.
SCRIPTING_SERVICE_RE = re.compile(r"^engine/scripting/services/(\w+)_services\.h$")
SCRIPTING_AGGREGATE = "engine/scripting/runtime_services.h"
SCRIPTING_AGGREGATE_USERS = frozenset({"scripting/src/runtime_binding.cpp"})
SCRIPTING_OPEN_DOMAINS = frozenset({"world"})

# The domains besides World each scripting file calls, with why. Part of
# the rule, like SANCTIONED_SDL_USERS: a new domain in a file is an edit
# here, which review sees; an entry its file stopped using is stale.
SCRIPTING_SERVICE_DOMAINS: dict[str, dict[str, str]] = {
    "scripting/src/asset_bindings.cpp": {"asset": "the asset bindings"},
    "scripting/src/audio_bindings.cpp": {"audio": "the audio bindings"},
    "scripting/src/body_bindings.cpp": {
        "physics": "a body's gravity and sleep state"},
    "scripting/src/camera_bindings.cpp": {"camera": "the camera bindings"},
    "scripting/src/console_commands.cpp": {
        "asset": "the spawn command instantiates a prefab"},
    "scripting/src/deferred_mutations.cpp": {
        "physics": "a body the queue moves is woken"},
    "scripting/src/effects_bindings.cpp": {"effects": "the effects bindings"},
    "scripting/src/entity_pool_bindings.cpp": {"pool": "the pool bindings"},
    "scripting/src/lua_timers.cpp": {"timer": "Lua's timer table"},
    "scripting/src/mesh_material_bindings.cpp": {
        "physics": "a spawned primitive gets its collider",
        "asset": "a mesh resolves its asset's identity"},
    "scripting/src/navigation_bindings.cpp": {
        "navigation": "the navigation bindings"},
    "scripting/src/persist_bindings.cpp": {"save": "the save bindings"},
    "scripting/src/physics_bindings.cpp": {"physics": "the physics bindings"},
    "scripting/src/physics_query_bindings.cpp": {
        "physics": "the scene-query bindings"},
    "scripting/src/script_property_bindings.cpp": {
        "asset": "an asset script property reads as its asset's id"},
    "scripting/src/random_bindings.cpp": {"random": "the random bindings"},
    "scripting/src/reload_transaction.cpp": {
        "physics": "a failed reload removes the joints it made",
        "pool": "and returns the pooled entities it took",
        "audio": "and stops or replays the sounds it changed",
        "effects": "and replays the particle commands it held"},
    "scripting/src/scene_bindings.cpp": {"asset": "a scene is saved"},
    "scripting/src/script_reload.cpp": {
        "asset": "a reload is recorded on the catalog"},
    "scripting/src/scripting.cpp": {
        "audio": "shutdown silences what scripts played"},
    "scripting/src/timer_bindings.cpp": {"timer": "the timer bindings"},
}


def scripting_service_scope(relative: str) -> bool:
    """True for a scripting file the domain rule governs: everything in
    scripting/ but the service headers that define the domains."""
    return relative.startswith("scripting/") and not (
        relative.startswith("scripting/include/engine/scripting/services/")
        or relative == "scripting/include/" + SCRIPTING_AGGREGATE
    )


def check_scripting_service_domains(
    root: pathlib.Path, used: set[tuple[str, str]]
) -> list[Finding]:
    """Flags a scripting file that includes the aggregate services table,
    or a domain's table not listed for it."""
    findings: list[Finding] = []
    for path in audited_sources(root):
        relative = path.relative_to(root).as_posix()
        if not scripting_service_scope(relative):
            continue
        allowed = SCRIPTING_SERVICE_DOMAINS.get(relative, {})
        for include in included_paths(path):
            if include == SCRIPTING_AGGREGATE:
                if relative not in SCRIPTING_AGGREGATE_USERS:
                    findings.append(Finding(
                        relative,
                        f'includes "{include}", every domain at once: include '
                        "only the engine/scripting/services/ tables this file "
                        "calls (issue #1316)"))
                continue
            match = SCRIPTING_SERVICE_RE.match(include)
            if match is None:
                continue
            domain = match.group(1)
            if domain in SCRIPTING_OPEN_DOMAINS:
                continue
            if domain in allowed:
                used.add((relative, domain))
                continue
            findings.append(Finding(
                relative,
                f'includes "{include}", a domain this file is not listed '
                "for: call it from that domain's binding file, or add the "
                "file and the reason to SCRIPTING_SERVICE_DOMAINS in "
                "tools/check_module_deps.py (issue #1316)"))
    return findings


def check_stale_scripting_domains(used: set[tuple[str, str]]) -> list[Finding]:
    """Flags a SCRIPTING_SERVICE_DOMAINS entry whose file stopped including
    that domain."""
    findings: list[Finding] = []
    for source, domains in sorted(SCRIPTING_SERVICE_DOMAINS.items()):
        for domain, reason in sorted(domains.items()):
            if (source, domain) not in used:
                findings.append(Finding(
                    "tools/check_module_deps.py",
                    f"stale scripting domain entry: {source} no longer "
                    f"includes the {domain} services ({reason}) — delete "
                    "the entry"))
    return findings


# Check 9: scripting reaching a core system from a file with no reason to.
# Core sits below scripting, so any include of it is a legal edge; what
# this holds is where scripts touch engine state outside the World tables
# (issue #1317). Leaf utilities are open to every scripting file; each core
# system is open only to the files listed for it, so the input, touch,
# console and file reach of scripts is in named places. A core header in
# neither list is a finding until someone decides which it is.
SCRIPTING_OPEN_CORE = frozenset({
    "asset_identity", "diagnostic", "entity", "hash", "json", "key_names",
    "logging", "mem_tracker", "profiler", "simulation_clock", "string_util",
    "test_counter", "text_parse", "thread_affinity",
})
SCRIPTING_CORE_SYSTEMS: dict[str, dict[str, str]] = {
    "atomic_file": {
        "scripting/src/lua_definitions.cpp":
            "the Lua definitions are written with a staged replace"},
    "console": {
        "scripting/src/console_commands.cpp":
            "scripting's commands register in core's registry, as decision "
            "0027 has every system do"},
    "file_read": {
        "scripting/src/lua_definitions.cpp":
            "the Lua definitions read the scripts whose properties they type"},
    "game_cursor": {"scripting/src/input_bindings.cpp": "the cursor bindings"},
    "input": {
        "scripting/src/input_bindings.cpp": "the input bindings",
        "scripting/src/scripting.cpp": "the generated action and axis reads"},
    "input_map": {"scripting/src/input_bindings.cpp": "the input map bindings"},
    "loopback_socket": {
        "scripting/src/dap_server.cpp": "the debugger's loopback transport",
        "scripting/test_hooks/dap_server_test_hooks.h":
            "the write to a client a suite replaces"},
    "project_data": {
        "scripting/src/input_bindings.cpp":
            "a named input config resolves under the project data folder"},
    "reflect": {
        "scripting/src/deferred_mutations.cpp":
            "a queued write is sized and its type named by its descriptor",
        "scripting/include/engine/scripting/services/world_services.h":
            "the component view services hand out reflected descriptors",
        "scripting/src/component_view_bindings.cpp":
            "a component view reads its fields through the descriptor",
        "scripting/src/lua_definitions.cpp":
            "the Lua definitions type a component's fields by their kinds"},
    "service_locator": {
        "scripting/src/runtime_binding.cpp":
            "the binder registers the World and the service tables"},
    "touch_input": {"scripting/src/touch_bindings.cpp": "the touch bindings"},
    "vfs": {
        "scripting/src/binding_util.cpp":
            "the jail every script-supplied path goes through",
        "scripting/src/script_chunk.cpp":
            "a script's file is found through the VFS",
        "scripting/src/scripting.cpp":
            "a watched script's file is polled for its time"},
}
CORE_INCLUDE_RE = re.compile(r"^engine/core/(\w+)\.h$")


def check_scripting_core_reach(
    root: pathlib.Path, used: set[tuple[str, str]]
) -> list[Finding]:
    """Flags a scripting file including a core system not listed for it,
    or a core header neither list names."""
    findings: list[Finding] = []
    for path in audited_sources(root):
        relative = path.relative_to(root).as_posix()
        if not relative.startswith("scripting/"):
            continue
        for include in included_paths(path):
            match = CORE_INCLUDE_RE.match(include)
            if match is None or match.group(1) in SCRIPTING_OPEN_CORE:
                continue
            header = match.group(1)
            users = SCRIPTING_CORE_SYSTEMS.get(header)
            if users is None:
                findings.append(Finding(
                    relative,
                    f'includes "{include}", a core header scripting has not '
                    "classified: add it to SCRIPTING_OPEN_CORE if it holds no "
                    "engine state, or to SCRIPTING_CORE_SYSTEMS with the "
                    "files that may reach it (issue #1317)"))
            elif relative in users:
                used.add((header, relative))
            else:
                findings.append(Finding(
                    relative,
                    f'includes "{include}", a core system this file is not '
                    "listed for: reach it from the binding file that owns it, "
                    "or list this file and the reason in "
                    "SCRIPTING_CORE_SYSTEMS (issue #1317)"))
    return findings


def check_stale_scripting_core_reach(
    used: set[tuple[str, str]]
) -> list[Finding]:
    """Flags a SCRIPTING_CORE_SYSTEMS entry its file stopped using."""
    findings: list[Finding] = []
    for header, users in sorted(SCRIPTING_CORE_SYSTEMS.items()):
        for source, reason in sorted(users.items()):
            if (header, source) not in used:
                findings.append(Finding(
                    "tools/check_module_deps.py",
                    f"stale scripting core entry: {source} no longer "
                    f"includes engine/core/{header}.h ({reason}) — delete "
                    "the entry"))
    return findings


def check_sdl_containment(
    root: pathlib.Path, used: set[str], allowlisted: bool
) -> list[Finding]:
    """Flags an SDL include anywhere but the platform layer."""
    findings: list[Finding] = []
    for path in audited_sources(root):
        relative = path.relative_to(root).as_posix()
        for include in included_paths(path):
            if SDL_INCLUDE_RE.match(include) is None:
                continue
            if relative in SANCTIONED_SDL_USERS:
                continue
            if allowlisted and relative in KNOWN_SDL_USERS:
                used.add(relative)
                continue
            findings.append(
                Finding(
                    relative,
                    f"includes <{include}>: SDL stays behind the platform "
                    "layer (issue #312); use the core platform/input API, "
                    "or add the surface it is missing",
                )
            )
    return findings


def check_web_platform_branches(root: pathlib.Path) -> list[Finding]:
    """Flags a branch on ENGINE_PLATFORM_WEB outside the platform layer."""
    findings: list[Finding] = []
    for path in audited_sources(root):
        relative = path.relative_to(root).as_posix()
        if sanctioned_web_platform_branch(relative):
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        if WEB_PLATFORM_BRANCH_RE.search(text) is not None:
            findings.append(
                Finding(
                    relative,
                    "branches on ENGINE_PLATFORM_WEB: read a PlatformCaps "
                    "field, or move the platform's code into a per-OS "
                    "translation unit chosen in CMake (issue #312)",
                )
            )
    return findings


def check_stale_sdl_allowlist(used: set[str]) -> list[Finding]:
    """Flags KNOWN_SDL_USERS entries whose file no longer includes SDL."""
    findings: list[Finding] = []
    for source, reason in sorted(KNOWN_SDL_USERS.items()):
        if source not in used:
            findings.append(
                Finding(
                    "tools/check_module_deps.py",
                    f"stale SDL allowlist entry: {source} no longer includes "
                    f"SDL ({reason}) — delete the entry",
                )
            )
    return findings


def check_stale_allowlist(
    used_includes: set[tuple[str, str]], used_grants: set[tuple[str, str, str]]
) -> list[Finding]:
    """Flags allowlist entries that no longer match anything."""
    findings: list[Finding] = []
    for (source, include), reason in sorted(KNOWN_VIOLATIONS.items()):
        if (source, include) not in used_includes:
            findings.append(
                Finding(
                    "tools/check_module_deps.py",
                    f'stale allowlist entry: {source} no longer includes '
                    f'"{include}" ({reason}) — delete the entry',
                )
            )
    for (lists_file, target, subdirectory), reason in sorted(
        KNOWN_CMAKE_GRANTS.items()
    ):
        if (lists_file, target, subdirectory) not in used_grants:
            findings.append(
                Finding(
                    "tools/check_module_deps.py",
                    f"stale allowlist entry: {lists_file} no longer "
                    f"hand-wires {target}/{subdirectory} ({reason}) — delete "
                    "the entry",
                )
            )
    return findings


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--root",
        default=str(pathlib.Path(__file__).resolve().parents[1]),
        help="repository root to audit (defaults to this checkout)",
    )
    args = parser.parse_args()
    root = pathlib.Path(args.root).resolve()

    # The allowlist enumerates paths in THIS repository, so it applies
    # only when auditing this checkout. An alternate root — the gate's
    # own self-tests, or a repository that vendors these modules — is
    # audited against the declared graph alone, with nothing excused.
    allowlisted = root == pathlib.Path(__file__).resolve().parents[1]

    used_includes: set[tuple[str, str]] = set()
    used_grants: set[tuple[str, str, str]] = set()
    used_sdl: set[str] = set()
    used_domains: set[tuple[str, str]] = set()
    used_core: set[tuple[str, str]] = set()

    findings = check_include_edges(root, used_includes, allowlisted)
    findings += check_cmake_grants(root, used_grants, allowlisted)
    findings += check_cmake_links(root)
    findings += check_public_dependency_visibility(root)
    findings += check_sdl_containment(root, used_sdl, allowlisted)
    findings += check_web_platform_branches(root)
    findings += check_scripting_service_domains(root, used_domains)
    findings += check_scripting_core_reach(root, used_core)
    if allowlisted:
        findings += check_stale_allowlist(used_includes, used_grants)
        findings += check_stale_sdl_allowlist(used_sdl)
        findings += check_stale_scripting_domains(used_domains)
        findings += check_stale_scripting_core_reach(used_core)

    if findings:
        print("module dependency audit failed:")
        for finding in findings:
            print(str(finding))
        return 1

    excused = len(used_includes) + len(used_grants) + len(used_sdl)
    print(
        "module dependency audit passed: "
        f"{len(ALLOWED_DEPENDENCIES)} modules checked, "
        f"{excused} tracked violations still allowlisted"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
