#!/usr/bin/env python3
"""Keep code that only tests run out of the engine a game ships with.

A function that a header declares and no product source calls is one of
three things. It is dead, and goes with its tests. It is a test's helper,
and belongs in tests/. Or it lets a suite reach a module's private state,
read a counter or make a call fail: then it is declared in
<module>/test_hooks/ and compiled only with ENGINE_TEST_HOOKS, which a
build without the tests does not define. Which of the three it is takes a
person; that it is one of them does not, and this gate finds it.

Three rules, over the C++ of the engine's modules and of tools/:

  1. Every function declared in a header outside test_hooks/, public or
     private, is named by a product source besides its declaration and its
     definition. What stands under ENGINE_TEST_HOOKS is no product source.
     A function whose declaration carries a LUA_BIND annotation is called
     by the bindings generated from it.
  2. No product source names a function ..._for_test, ..._for_tests or
     ..._for_testing: such a function belongs in test_hooks/.
  3. Every function a test_hooks/ header declares is named by a test, so a
     hook goes with the last suite that needed it.

The functions that only tests called when the gate arrived stand in
tools/product_reach_baseline.json, which only shrinks: one that a product
source calls by now, or that is gone, is a finding until --update-baseline
records it, and that option records no new one. One that moved to another
header keeps its place in the count.

The rules read names, not types: a function shares its name's callers with
every other function of that name, so an overload nobody calls passes. That
a product source needs no hook takes a compiler: CI also builds the player
and the editor without the tests.

Usage:
  python tools/check_product_reach.py                    # exit 1 on findings
  python tools/check_product_reach.py --update-baseline  # record shrinkage
    (with no baseline file yet it records the tree as found)
  python tools/check_product_reach.py --root DIR --baseline FILE
"""

from __future__ import annotations

import argparse
import json
import pathlib
import re
import sys
from collections import Counter

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from source_roots import ENGINE_SOURCE_ROOTS  # noqa: E402

ROOT = pathlib.Path(__file__).resolve().parent.parent
DEFAULT_BASELINE = ROOT / "tools" / "product_reach_baseline.json"

PRODUCT_ROOTS = ENGINE_SOURCE_ROOTS + ("tools",)
HOOK_FOLDER = "test_hooks"
HEADER_SUFFIXES = frozenset({".h", ".hh", ".hpp", ".hxx", ".inl"})
CPP_SUFFIXES = HEADER_SUFFIXES | {".cpp", ".cc", ".cxx", ".mm"}

# Comments and literals, in the order they have to be tried. The quote of a
# digit separator (1'000) follows a digit and opens no literal.
LITERAL_RE = re.compile(
    r"//[^\n]*"
    r"|/\*.*?\*/"
    r'|R"(?P<tag>[^()\\\s]*)\(.*?\)(?P=tag)"'
    r'|"(?:[^"\\\n]|\\.)*"'
    r"|(?<!\w)'(?:[^'\\\n]|\\.)*'",
    re.DOTALL)
# A preprocessor line with its continuations.
DIRECTIVE_RE = re.compile(
    r"^[ \t]*#[ \t]*(?P<name>\w+)(?P<rest>(?:\\\n|[^\n])*)", re.MULTILINE)
HOOKS_RE = re.compile(r"\bENGINE_TEST_HOOKS\b")
NO_HOOKS_RE = re.compile(r"!\s*(?:defined\s*\(?\s*)?ENGINE_TEST_HOOKS\b")
NAME_RE = re.compile(r"[A-Za-z_]\w*")
TOKEN_RE = re.compile(r'[A-Za-z_]\w*|::|->|[^\s\w]')
FOR_TEST_RE = re.compile(r"\b\w+_for_test(?:s|ing)?\b")
BOUND_RE = re.compile(r"//\s*LUA_BIND:")

# Words that a "(" may follow without a function being named by them.
KEYWORDS = frozenset(
    "alignas alignof auto bool case char co_await co_return co_yield const "
    "constexpr consteval constinit decltype default delete do double else "
    "enum explicit extern false final float for friend goto if inline int "
    "long mutable new noexcept not nullptr operator or override private "
    "protected public register requires return short signed sizeof static "
    "static_assert static_cast switch template this throw true typedef "
    "typeid typename union unsigned using virtual void volatile while "
    "class struct namespace and const_cast reinterpret_cast __declspec "
    "__attribute__ char8_t char16_t char32_t wchar_t".split())
TYPE_WORDS = frozenset({"class", "struct", "union"})
# A name right after one of these is called or initialized, not declared.
NOT_A_DECLARATOR = frozenset({".", "->", ",", ":", "<", "~", "operator", "!"})


def without_literals(text: str) -> str:
    """`text` with its comments blanked and its literals emptied, every
    line kept where it was."""
    def blank(match: re.Match) -> str:
        found = match.group()
        lines = "\n" * found.count("\n")
        if found.startswith(("//", "/*")):
            return " " + lines
        return ("0" if found.startswith("'") else '""') + lines
    return LITERAL_RE.sub(blank, text)


def split_hooks(code: str) -> tuple[str, str]:
    """(product, macros) of `code`: the lines a build without the tests
    compiles, both branches of every other condition among them, with the
    preprocessor's own lines blanked; and the bodies of its macros."""
    kept: list[str] = []
    macros: list[str] = []
    frames: list[str] = []  # "hooks", "without" or "other", outermost first
    position = 0
    for match in DIRECTIVE_RE.finditer(code):
        segment = code[position:match.start()]
        inside = "hooks" in frames
        kept.append("\n" * segment.count("\n") if inside else segment)
        name, rest = match.group("name"), match.group("rest")
        kept.append("\n" * match.group().count("\n"))
        position = match.end()
        if name in ("if", "ifdef", "ifndef"):
            frame = "other"
            if HOOKS_RE.search(rest):
                absent = name == "ifndef" or NO_HOOKS_RE.search(rest)
                frame = "without" if absent else "hooks"
            frames.append(frame)
        elif name in ("else", "elif") and frames:
            frames[-1] = {"hooks": "without", "without": "hooks"}.get(
                frames[-1], frames[-1])
        elif name == "endif" and frames:
            frames.pop()
        elif name == "define" and not inside:
            macros.append(rest)
    kept.append(code[position:])
    return "".join(kept), "\n".join(macros)


def closing_marks(code: str) -> dict[int, int]:
    """Where each opening brace and parenthesis of `code` is closed."""
    closes: dict[int, int] = {}
    braces: list[int] = []
    parens: list[int] = []
    for match in re.finditer(r"[{}()]", code):
        mark, at = match.group(), match.start()
        if mark == "{":
            braces.append(at)
            parens.append(-1)  # a parenthesis closes inside its own braces
        elif mark == "(":
            parens.append(at)
        elif mark == ")":
            if parens and parens[-1] >= 0:
                closes[parens.pop()] = at
        elif braces:
            closes[braces.pop()] = at
            while parens and parens.pop() >= 0:
                pass
    return closes


def opens_declarations(statement: list[str]) -> bool:
    """Whether a "{" after `statement` holds declarations: a namespace, a
    type or a linkage block, and not a body or an initializer."""
    if "=" in statement or "enum" in statement:
        return False
    if "namespace" in statement:
        return True
    if statement and all(word in ("extern", '"') for word in statement):
        return True
    if not TYPE_WORDS.intersection(statement):
        return False
    # "struct Pose pose_of() {" names a function, "struct alignas(16) Pose {"
    # does not: the parentheses follow a word of the language.
    return not any(word == "()" and i > 0 and statement[i - 1] not in KEYWORDS
                   for i, word in enumerate(statement))


class Scan:
    """What one source names: the functions it declares or defines, each
    with where, and every other appearance of a name."""

    def __init__(self, code: str, macros: str) -> None:
        self.declared: dict[str, int] = {}  # name -> line, the first one
        self.used: Counter[str] = Counter(NAME_RE.findall(macros))
        self._code = code
        self._closes = closing_marks(code)
        self._statement: list[str] = []
        self._named = False  # the statement has its declarator already
        position = 0
        while True:
            match = TOKEN_RE.search(code, position)
            if match is None:
                break
            position = self._token(match)

    def _use_inside(self, opening: int) -> int:
        """Counts the names up to the mark that closes `opening`; returns
        the position after it."""
        close = self._closes.get(opening, len(self._code))
        self.used.update(NAME_RE.findall(self._code, opening + 1, close))
        return close + 1

    def _token(self, match: re.Match) -> int:
        """Takes one token at declaration level; returns where to go on."""
        word, statement = match.group(), self._statement
        if word == "(":
            statement.append("()")
            return self._use_inside(match.start())
        if word == "{":
            scope = opens_declarations(statement)
            self._begin_statement()
            return match.end() if scope else self._use_inside(match.start())
        if word in ("}", ";"):
            self._begin_statement()
        elif word == ":" and statement and statement[-1] in (
                "public", "private", "protected"):
            self._begin_statement()
        elif word == "template":
            return self._skip_parameters(match.end())
        elif word[0].isalpha() or word[0] == "_":
            self._name(word, match)
            statement.append(word)
        else:
            statement.append(word)
        return match.end()

    def _begin_statement(self) -> None:
        self._statement.clear()
        self._named = False

    def _name(self, word: str, match: re.Match) -> None:
        """Tells a declarator, "Type name(", from any other name: a macro
        after the declarator, "Type name(...) FORMAT(1)", among them."""
        if word in KEYWORDS:
            return
        statement = self._statement
        called = self._code[match.end():match.end() + 80].lstrip()[:1] == "("
        if (called and statement and not self._named and "=" not in statement
                and statement[-1] not in NOT_A_DECLARATOR):
            self._named = True
            line = self._code.count("\n", 0, match.start()) + 1
            self.declared.setdefault(word, line)
        else:
            self.used[word] += 1

    def _skip_parameters(self, position: int) -> int:
        """Passes a template's parameter list, whose names are uses."""
        depth = 0
        for match in TOKEN_RE.finditer(self._code, position):
            word = match.group()
            depth += {"<": 1, ">": -1}.get(word, 0)
            if depth == 0:
                # "template class Foo<int>;" has no list.
                return match.end() if word == ">" else match.start()
            if NAME_RE.fullmatch(word):
                self.used[word] += 1
        return len(self._code)


def sources(root: pathlib.Path, folders: tuple[str, ...]) -> list[pathlib.Path]:
    found: list[pathlib.Path] = []
    for folder in folders:
        found += [path for path in (root / folder).rglob("*")
                  if path.suffix in CPP_SUFFIXES and path.is_file()]
    return sorted(found)


class Tree:
    """The names of a checkout's product, hooks and tests."""

    def __init__(self, root: pathlib.Path) -> None:
        self.headers: dict[str, dict[str, int]] = {}
        self.hooks: dict[str, dict[str, int]] = {}
        self.used: Counter[str] = Counter()
        self.named_for_tests: list[tuple[str, int, str]] = []
        for path in sources(root, PRODUCT_ROOTS):
            relative = path.relative_to(root).as_posix()
            self._read(relative, path.read_text(encoding="utf-8-sig"),
                       HOOK_FOLDER in path.relative_to(root).parts)
        self.tested: set[str] = set()
        for path in sources(root, ("tests",)):
            text = path.read_text(encoding="utf-8-sig", errors="replace")
            self.tested.update(NAME_RE.findall(without_literals(text)))

    def _read(self, relative: str, text: str, hook: bool) -> None:
        code = without_literals(text)
        if hook:
            if pathlib.PurePosixPath(relative).suffix in HEADER_SUFFIXES:
                self.hooks[relative] = Scan(
                    DIRECTIVE_RE.sub("", code), "").declared
            return
        product, macros = split_hooks(code)
        scan = Scan(product, macros)
        self.used.update(scan.used)
        for match in FOR_TEST_RE.finditer(product):
            line = product.count("\n", 0, match.start()) + 1
            self.named_for_tests.append((relative, line, match.group()))
        if pathlib.PurePosixPath(relative).suffix not in HEADER_SUFFIXES:
            return
        bound = {number + 1 for number, line in
                 enumerate(text.splitlines(), start=1) if BOUND_RE.search(line)}
        self.headers[relative] = {name: line
                                  for name, line in scan.declared.items()
                                  if line not in bound}

    def unreached(self) -> dict[str, dict[str, int]]:
        """The functions no product source names, by header, with lines."""
        found = {}
        for header, names in self.headers.items():
            rows = {name: line for name, line in names.items()
                    if self.used[name] == 0}
            if rows:
                found[header] = rows
        return found

    def unused_hooks(self) -> list[tuple[str, int, str]]:
        return [(header, line, name) for header, names in self.hooks.items()
                for name, line in names.items() if name not in self.tested]


Recorded = dict[str, list[str]]


def compare(current: dict[str, dict[str, int]],
            recorded: Recorded) -> tuple[list[str], list[str]]:
    """(new, settled): functions no entry holds, with where they are, and
    entries whose function is reached by now, gone or moved."""
    held = [(header, name) for header, names in recorded.items()
            for name in names]
    now = {(header, name) for header, names in current.items()
           for name in names}
    settled = [entry for entry in held if entry not in now]
    # One that moved to another header is held there still.
    moving = Counter(name for _, name in settled)
    new = []
    for header, name in sorted(now - set(held)):
        if moving[name] > 0:
            moving[name] -= 1
            continue
        new.append(f"{header}:{current[header][name]}: {name}")
    return new, [f"{header}: {name}" for header, name in settled]


def load_baseline(path: pathlib.Path) -> Recorded:
    if not path.is_file():
        return {}
    return json.loads(path.read_text(encoding="utf-8"))["unreached"]


def save_baseline(path: pathlib.Path,
                  current: dict[str, dict[str, int]]) -> None:
    rows = {header: sorted(names) for header, names in sorted(current.items())}
    path.write_text(json.dumps({"unreached": rows}, indent=2) + "\n",
                    encoding="utf-8")


def report(tree: Tree, new: list[str], settled: list[str]) -> int:
    for row in new:
        print(f"{row}: no product source calls it. Call it, delete it, move "
              f"it to tests/, or declare it in {HOOK_FOLDER}/")
    for row in settled:
        print(f"{row}: reached by now, gone or moved; run --update-baseline")
    for path, line, name in tree.named_for_tests:
        print(f"{path}:{line}: {name}: what only tests call is declared in "
              f"{HOOK_FOLDER}/ and compiled with ENGINE_TEST_HOOKS")
    unused = tree.unused_hooks()
    for path, line, name in unused:
        print(f"{path}:{line}: {name}: no test uses this hook")
    return len(new) + len(settled) + len(tree.named_for_tests) + len(unused)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=pathlib.Path, default=ROOT)
    parser.add_argument("--baseline", type=pathlib.Path,
                        default=DEFAULT_BASELINE)
    parser.add_argument("--update-baseline", action="store_true")
    args = parser.parse_args(argv)

    tree = Tree(args.root)
    current = tree.unreached()
    count = sum(len(names) for names in current.values())
    adopting = args.update_baseline and not args.baseline.is_file()
    new, settled = compare(current, load_baseline(args.baseline))
    if args.update_baseline:
        if new and not adopting:
            report(tree, new, [])
            print("refusing to record functions the baseline does not hold")
            return 1
        save_baseline(args.baseline, current)
        print(f"baseline holds {count} function(s)")
        return 0
    findings = report(tree, new, settled)
    declared = sum(len(names) for names in tree.headers.values())
    print(f"product reach audit: {declared} functions declared, {count} no "
          f"product source calls, {findings} finding(s)")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
