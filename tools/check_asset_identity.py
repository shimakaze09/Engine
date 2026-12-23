#!/usr/bin/env python3
"""Audit asset identity: a committed sidecar, unique, and portable.

Five ways a project loses track of which asset is which, all of them
silent until somebody else clones the repository.

**A missing sidecar.** An asset's persistent GUID lives in its
"<asset>.meta". If that file is not committed, a teammate's clone has the
asset but not its identity, and the next import on their machine mints a
different GUID — so one asset ends up with two identities and every
reference resolves on one machine and not the other. A sidecar that
exists locally but is untracked or ignored looks fine to whoever created
it, which is exactly why this is a gate and not a review item.

**A duplicate GUID.** Copying an asset in a file manager copies its
sidecar, so two assets claim one identity and a reference to it resolves
to whichever the index happened to see last. Every colliding path is
reported and the audit fails; it never picks a winner and never
regenerates one of them, because either choice silently rebinds
references somebody already wrote.

**A cooked output no stamp claims.** A cooked output owns no identity of
its own; it belongs to the source that produced it, and the cook stamp
beside it is what says which source that is. Commit the output without
the stamp and the clone has a mesh whose identity nothing can name, so
every reference to it fails to resolve while the file sits right there.
This is how "assets/character.mesh" lost its mesh, skeleton and three
animation clips: an ignore rule anchored to "assets/" dropped the stamp
while the identical files under "assets/props/" were committed. The names
are taken as the stamp lists them, so a cooked set renamed by hand, whose
stamp still lists the old ones, claims none of its files: cook its source
again, which lists the new ones, before committing it.

**A committed stamp keyed to one platform.** A committed cook must be up
to date on every machine that clones it. A stamp whose PLATFORM line
names a host or target rather than the asset cook's neutral "Any" is
stale everywhere else, so the next cook on another OS rewrites it and
every output it certifies, and the one after that flips them back. A
target-specific cook belongs in a per-platform cache, not beside its
source.

**A case-only path collision.** "Foo.png" and "foo.png" are two assets on
Linux and one on Windows and macOS, so a project holding both builds for
one teammate and not another. Reported as the portability conflict it is
rather than folded away, since folding would make identity depend on
which machine indexed the project.

Identity-bearing is read from the asset type table's own rows rather than
restated here, so adding a type to the table extends this audit with it.

Usage:
  python tools/check_asset_identity.py            # report, exit 1 on findings
  python tools/check_asset_identity.py --root DIR # audit an alternate tree
"""

from __future__ import annotations

import argparse
import pathlib
import re
import subprocess
import sys

REPO_ROOT = pathlib.Path(__file__).resolve().parents[1]
TABLE_HEADER = "content/include/engine/content/asset_type_table.h"
# The game's content and the engine's own, catalogued side by side at
# runtime, so an identity must be unique across both.
ASSET_ROOTS = ("samples/island/assets", "engine_assets")
SIDECAR_SUFFIX = ".meta"
STAMP_SUFFIX = ".cookstamp"
# The asset cook's host-neutral platform tag (kAssetCookPlatformTag in
# tools/asset_packer/packer_shared.h).
NEUTRAL_PLATFORM = "Any"
STAMP_PLATFORM_RE = re.compile(r"^PLATFORM\s+(\S+)\s*$", re.MULTILINE)
# "ASSET <16 hex> <path>" and "OUTPUT <16 hex> <path>", the stamp lines
# naming what a cook produced, with paths relative to the stamp.
STAMP_CLAIM_RE = re.compile(r"^(?:ASSET|OUTPUT)\s+[0-9a-fA-F]+\s+(.+)$",
                            re.MULTILINE)

ROW_RE = re.compile(
    r"X\(\s*(\w+)\s*,\s*\"[^\"]*\"\s*,\s*(\w+)\s*,\s*\w+\s*,\s*\(([^)]*)\)\s*,"
    r"\s*\(([^)]*)\)\s*\)")


def identity_bearing_suffixes(root: pathlib.Path) -> list[str]:
    """Suffixes whose files own an identity, from the asset type table.

    A source type's authored suffix and a cooked type's source suffix: the
    authored file is what a human made and what a reference must survive a
    rename of. A cooked or derived output belongs to the source that
    produced it and owns no identity of its own.
    """
    text = (root / TABLE_HEADER).read_text(encoding="utf-8")
    body = text[text.index("#define ENGINE_ASSET_TYPE_TABLE"):]
    body = body[:body.index("\n\n")]
    suffixes: list[str] = []
    for tag, policy, sources, _cooked in ROW_RE.findall(body):
        if policy not in ("Source", "Cooked"):
            continue
        for quoted in re.findall(r"\"([^\"]+)\"", sources):
            suffixes.append(quoted.lower())
    if not suffixes:
        raise SystemExit("check_asset_identity: parsed no suffixes from the "
                         "asset type table; the gate would pass vacuously")
    return suffixes


def cooked_output_suffixes(root: pathlib.Path) -> list[str]:
    """Suffixes the cook produces, from the asset type table's own rows.

    These own no identity of their own, which is exactly why each needs a
    stamp saying whose output it is.
    """
    text = (root / TABLE_HEADER).read_text(encoding="utf-8")
    body = text[text.index("#define ENGINE_ASSET_TYPE_TABLE"):]
    body = body[:body.index("\n\n")]
    suffixes: list[str] = []
    for _tag, _policy, _sources, cooked in ROW_RE.findall(body):
        for quoted in re.findall(r"\"([^\"]+)\"", cooked):
            suffixes.append(quoted.lower())
    if not suffixes:
        raise SystemExit("check_asset_identity: parsed no cooked suffixes "
                         "from the asset type table; the cooked-output "
                         "audit would pass vacuously")
    return suffixes


def stamp_claims(root: pathlib.Path,
                 stamps: list[str]) -> dict[str, list[str]]:
    """Which stamps claim which outputs, output path to claiming stamps.

    Mirrors what the catalog does at load: a stamp's claims are relative
    to the directory the stamp sits in.
    """
    claims: dict[str, list[str]] = {}
    for name in stamps:
        try:
            text = (root / name).read_text(encoding="utf-8", errors="replace")
        except OSError:
            continue
        directory = pathlib.PurePosixPath(name).parent
        for relative in STAMP_CLAIM_RE.findall(text):
            output = (directory / relative.strip()).as_posix()
            # A stamp names its primary output on both an ASSET and an
            # OUTPUT line, so claim once per stamp.
            claiming = claims.setdefault(output, [])
            if name not in claiming:
                claiming.append(name)
    return claims


def on_disk_stamps(root: pathlib.Path) -> list[str]:
    """Every cook stamp present under the asset roots, tracked or not."""
    return sorted(
        path.relative_to(root).as_posix()
        for asset_root in ASSET_ROOTS
        for path in (root / asset_root).rglob("*" + STAMP_SUFFIX)
        if path.is_file())


def unclaimed_cooked_findings(root: pathlib.Path, tracked: set[str],
                              cooked_suffixes: list[str]) -> list[str]:
    """One finding per tracked cooked output no tracked stamp claims.

    An untracked stamp that does claim the output is named, because that
    is the whole defect: the identity exists on the machine that cooked it
    and nowhere else.
    """
    tracked_stamps = sorted(name for name in tracked
                            if name.lower().endswith(STAMP_SUFFIX))
    claimed_by_tracked = stamp_claims(root, tracked_stamps)
    claimed_by_any = stamp_claims(root, on_disk_stamps(root))
    findings: list[str] = []
    for name in sorted(tracked):
        lower = name.lower()
        if not any(lower.endswith(suffix) for suffix in cooked_suffixes):
            continue
        if name in claimed_by_tracked:
            continue
        untracked = [stamp for stamp in claimed_by_any.get(name, [])
                     if stamp not in tracked]
        why = (f"exists but is not tracked: {', '.join(untracked)} "
               "(check .gitignore)" if untracked
               else "does not exist; recook the asset that produced it")
        findings.append(f"  {name}: no tracked cook stamp claims it; {why}")
    return findings


def platform_keyed_stamp_findings(root: pathlib.Path,
                                  tracked: set[str]) -> list[str]:
    """One finding per tracked stamp keyed to a platform other than the
    neutral one, which any cook on another OS would rewrite."""
    findings: list[str] = []
    for name in sorted(tracked):
        if not name.lower().endswith(STAMP_SUFFIX):
            continue
        try:
            text = (root / name).read_text(encoding="utf-8", errors="replace")
        except OSError:
            continue
        match = STAMP_PLATFORM_RE.search(text)
        if (match is not None) and (match.group(1) != NEUTRAL_PLATFORM):
            findings.append(
                f"  {name}: keyed to PLATFORM {match.group(1)}, so a cook on "
                f"any other platform rewrites it; recook with the default "
                f"tag ({NEUTRAL_PLATFORM})")
    return findings


def tracked_files(root: pathlib.Path) -> set[str]:
    """Every tracked path under the asset roots, as posix strings."""
    result = subprocess.run(
        ["git", "ls-files", "-z", "--", *ASSET_ROOTS],
        cwd=root, capture_output=True, text=True, check=True)
    return {name for name in result.stdout.split("\0") if name}


GUID_RE = re.compile(r'"guid"\s*:\s*"([0-9a-fA-F-]{36})"')


def sidecar_guid(path: pathlib.Path) -> str | None:
    """The GUID a sidecar claims, lowercased; None when unreadable."""
    try:
        match = GUID_RE.search(path.read_text(encoding="utf-8"))
    except OSError:
        return None
    return match.group(1).lower() if match else None


def duplicate_guid_findings(root: pathlib.Path,
                            sidecars: list[str]) -> list[str]:
    """One finding per GUID claimed by more than one sidecar."""
    owners: dict[str, list[str]] = {}
    for name in sidecars:
        guid = sidecar_guid(root / name)
        if guid is None:
            continue
        owners.setdefault(guid, []).append(name)
    findings: list[str] = []
    for guid, paths in sorted(owners.items()):
        if len(paths) < 2:
            continue
        findings.append(f"  {guid} is claimed by {len(paths)} sidecars:")
        findings.extend(f"      {path}" for path in sorted(paths))
    return findings


def case_collision_findings(tracked: set[str]) -> list[str]:
    """One finding per set of tracked paths differing only by case."""
    folded: dict[str, list[str]] = {}
    for name in tracked:
        folded.setdefault(name.lower(), []).append(name)
    findings: list[str] = []
    for lowered, paths in sorted(folded.items()):
        if len(paths) < 2:
            continue
        findings.append(f"  {len(paths)} paths differ only by case "
                        f"(one file on Windows and macOS, {len(paths)} on "
                        f"Linux):")
        findings.extend(f"      {path}" for path in sorted(paths))
    return findings


def main() -> int:
    """Runs the audit and reports findings; exit 1 when any exist."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", default=str(REPO_ROOT))
    args = parser.parse_args()
    root = pathlib.Path(args.root).resolve()

    suffixes = identity_bearing_suffixes(root)
    tracked = tracked_files(root)

    findings: list[str] = []
    sidecars = [name for name in tracked
                if name.lower().endswith(SIDECAR_SUFFIX)]
    findings.extend(duplicate_guid_findings(root, sidecars))
    findings.extend(case_collision_findings(tracked))
    cooked_suffixes = cooked_output_suffixes(root)
    findings.extend(unclaimed_cooked_findings(root, tracked, cooked_suffixes))
    findings.extend(platform_keyed_stamp_findings(root, tracked))
    cooked = sum(1 for name in tracked
                 if any(name.lower().endswith(suffix)
                        for suffix in cooked_suffixes))

    audited = 0
    for name in sorted(tracked):
        lower = name.lower()
        if lower.endswith(SIDECAR_SUFFIX):
            continue
        if not any(lower.endswith(suffix) for suffix in suffixes):
            continue
        audited += 1
        sidecar = name + SIDECAR_SUFFIX
        if sidecar in tracked:
            continue
        on_disk = (root / sidecar).is_file()
        why = ("exists but is not tracked (check .gitignore)" if on_disk
               else "does not exist; run asset_packer --init-meta")
        findings.append(f"  {name}: {sidecar} {why}")

    if findings:
        print("asset identity audit failed:")
        for finding in findings:
            print(finding)
        return 1

    print(f"asset identity audit passed: {audited} identity-bearing asset(s) "
          f"with {len(sidecars)} sidecar(s), {cooked} cooked output(s) each "
          f"claimed by a tracked cook stamp keyed to no platform, no "
          f"duplicate GUID and no "
          f"case-only collision among {len(tracked)} tracked path(s)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
