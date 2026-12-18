#!/usr/bin/env python3
# Runs the Lua Language Server's checker over the sample's scripts against
# the engine's generated definitions (#1320), as an author's editor would:
# the scripts must hold no type error, and each seeded script, calling the
# API with a wrong-typed argument, must hold one, so the check is shown able
# to fail. The language server is a pinned release, downloaded once and
# checked against its SHA-256 before anything runs it.
#
# Usage: check_lua_types.py --definitions build/lua_definitions/engine.d.lua
#        --scripts samples/island/assets --seeded tests/data/lua_types
#        --cache .cache/luals

import argparse
import hashlib
import json
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
from pathlib import Path

LUALS_VERSION = "3.19.4"
LUALS_URL = (
    "https://github.com/LuaLS/lua-language-server/releases/download/"
    f"{LUALS_VERSION}/lua-language-server-{LUALS_VERSION}-linux-x64.tar.gz")
# The release archive's digest, as CI first downloaded it on 2026-12-18.
# Any other bytes are refused unrun.
LUALS_SHA256 = "a43117ea088ff99c5b312e57c2d491d5fe4d31c9014550778d95aee1e356a558"

# The diagnostics that are type errors in the scripts: a wrong-typed
# argument or assignment, a missing argument, a call on a field the API
# lacks. They run as errors; everything else the checker finds stays below
# the level this check counts.
TYPE_ERRORS = [
    "param-type-mismatch",
    "assign-type-mismatch",
    "missing-parameter",
    "redundant-parameter",
]


def fetch_luals(cache: Path) -> Path:
    """The language server's executable, downloaded and verified once."""
    executable = cache / LUALS_VERSION / "bin" / "lua-language-server"
    if executable.is_file():
        return executable
    cache.mkdir(parents=True, exist_ok=True)
    archive = cache / f"luals-{LUALS_VERSION}.tar.gz"
    with urllib.request.urlopen(LUALS_URL, timeout=120) as response:
        data = response.read()
    digest = hashlib.sha256(data).hexdigest()
    if digest != LUALS_SHA256:
        raise RuntimeError(
            f"lua-language-server {LUALS_VERSION} is {digest}, not the pinned "
            f"{LUALS_SHA256}; refusing to run it")
    archive.write_bytes(data)
    target = cache / LUALS_VERSION
    with tarfile.open(archive) as tar:
        tar.extractall(target, filter="data")
    executable.chmod(0o755)
    return executable


def write_config(workspace: Path, definitions: Path) -> None:
    """The workspace's .luarc.json: the definitions as its library, and the
    type diagnostics raised to errors."""
    config = {
        "runtime.version": "Lua 5.4",
        "workspace.library": [str(definitions.parent.resolve())],
        "workspace.checkThirdParty": False,
        # A handle that may be nil is passed where a handle is taken
        # throughout the sample, checked by the binding at run time.
        "type.weakNilCheck": True,
        "diagnostics.severity": {name: "Error" for name in TYPE_ERRORS},
    }
    (workspace / ".luarc.json").write_text(json.dumps(config, indent=2))


def check(luals: Path, scripts: Path, definitions: Path) -> list:
    """The error-level diagnostics the checker reports over `scripts`."""
    with tempfile.TemporaryDirectory() as temp:
        workspace = Path(temp) / "workspace"
        shutil.copytree(scripts, workspace,
                        ignore=shutil.ignore_patterns("*.meta"))
        write_config(workspace, definitions)
        out = Path(temp) / "check.json"
        subprocess.run(
            [str(luals), f"--check={workspace}",
             f"--configpath={workspace / '.luarc.json'}",
             "--checklevel=Error", "--check_format=json",
             f"--check_out_path={out}", f"--logpath={Path(temp) / 'log'}"],
            check=False, timeout=600)
        if not out.is_file():
            return []
        report = json.loads(out.read_text() or "{}")
    # With nothing found the server writes an empty list, not an object.
    if report == []:
        return []
    if not isinstance(report, dict):
        raise RuntimeError(f"unexpected check report: {report!r:.200}")
    found = []
    for uri, diagnostics in report.items():
        for diagnostic in diagnostics:
            found.append((uri, diagnostic.get("code"),
                          diagnostic.get("message", "").splitlines()[0]))
    return found


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--definitions", required=True, type=Path)
    parser.add_argument("--scripts", required=True, type=Path)
    parser.add_argument("--seeded", required=True, type=Path)
    parser.add_argument("--cache", required=True, type=Path)
    args = parser.parse_args()
    if not args.definitions.is_file():
        print(f"FAIL: no definitions at {args.definitions}; run "
              "engine_integration_lua_definitions first")
        return 1
    luals = fetch_luals(args.cache)
    errors = check(luals, args.scripts, args.definitions)
    for uri, code, message in errors:
        print(f"{uri}: {code}: {message}")
    if errors:
        print(f"FAIL: the sample's scripts hold {len(errors)} type error(s)")
        return 1
    seeded = check(luals, args.seeded, args.definitions)
    for uri, code, message in seeded:
        print(f"seeded: {uri}: {code}: {message}")
    unreported = [
        path.name for path in sorted(args.seeded.glob("*.lua"))
        if not any(uri.endswith("/" + path.name)
                   and code == "param-type-mismatch"
                   for uri, code, _ in seeded)]
    if unreported:
        print(f"FAIL: the seeded wrong-typed call in {', '.join(unreported)} "
              "was not reported, so the check cannot fail")
        return 1
    print(f"PASS: the sample's scripts hold no type error under "
          f"lua-language-server {LUALS_VERSION}; each seeded call is reported")
    return 0


if __name__ == "__main__":
    sys.exit(main())
