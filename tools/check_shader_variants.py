#!/usr/bin/env python3
"""Audit that the shader cook writes what the engine asks for, and no more.

The engine asks for a program by a set of defines. Each define is named once
in `renderer/src/shader_defines.h` with the stages it changes, and a stage's
cooked binary is looked up by the defines that change it alone. What is
cooked is listed elsewhere: the engine's shaders in `shaders.manifest`, an
authored surface's fragment (#644) in `surface_variants()` of
`tools/asset_packer/surface_importer.cpp`. This gate holds the lists to one
another, both ways:

- **What the engine can ask for is cooked.** A program with a stage that is
  not cooked does not load, and only a run on a device that draws says so:
  a shading model without its program draws as physically based, and a
  surface without one too. `ShadingModel` enumerates the models, and the
  variant table in `forward_programs.cpp` gives each non-default model the
  define that selects its program; a model missing from that table gets no
  program at all. `PBR_FULL` is asked for or not with the device's sampler
  budget, so every model's set, and every set a surface's program is asked
  for by the `load_authored_variant` calls, must be cooked in both forms.
- **What is cooked can be asked for.** A variant with a define its stage
  does not change is a second copy of another variant, under a name nothing
  looks up. Every such copy of the forward fragment costs a compile per
  profile, for each authored surface again.

Usage:
  python tools/check_shader_variants.py            # report, exit 1 on findings
  python tools/check_shader_variants.py --root DIR # audit an alternate tree
"""

from __future__ import annotations

import argparse
import json
import pathlib
import re
import sys
from typing import NamedTuple

REPO_ROOT = pathlib.Path(__file__).resolve().parents[1]
MATERIAL_HEADER = "renderer/include/engine/renderer/material.h"
DEFINES_HEADER = "renderer/src/shader_defines.h"
VARIANT_SOURCE = "renderer/src/forward_programs.cpp"
MANIFEST = "engine_assets/shaders/bgfx/shaders.manifest"
FORWARD_SOURCE = "pbr.fs.sc"
SURFACE_COOK = "tools/asset_packer/surface_importer.cpp"
# The model whose program is the forward default: it needs no define,
# because it is what every other model falls back to.
DEFAULT_MODEL = "Pbr"
# Requested alongside a model's define when the device has the sampler
# budget for the full forward path, and omitted when it does not.
OPTIONAL_DEFINE = "PBR_FULL"

# inline constexpr ShaderDefine kToonDefine{"ENGINE_SHADING_TOON", "1",
#                                           ShaderStages::Fragment};
DEFINE_RE = re.compile(
    r"\bShaderDefine\s+(k\w+)\s*\{\s*\"(\w+)\"\s*,\s*\"1\"\s*,\s*"
    r"ShaderStages::(\w+)\s*\}")
STAGES = {
    "Vertex": frozenset({"vertex"}),
    "Fragment": frozenset({"fragment"}),
    "Both": frozenset({"vertex", "fragment"}),
}
ENUM_RE = re.compile(r"enum\s+class\s+ShadingModel\s*:[^{]*\{([^}]*)\}")
ENUMERATOR_RE = re.compile(r"(\w+)\s*=")
# {ShadingModel::Toon, &kToonDefine, "toon"}
VARIANT_ROW_RE = re.compile(
    r"\{\s*ShadingModel::(\w+)\s*,\s*&(k\w+)\s*,\s*\"[^\"]*\"\s*\}")
# load_authored_variant(programs, surfacePath, &kSkinnedDefine) or nullptr
AUTHORED_REQUEST_RE = re.compile(
    r"load_authored_variant\(\s*\w+\s*,\s*\w+\s*,\s*"
    r"(?:nullptr|&(k\w+))\s*\)")
# surface_variants() { return {{}, {"PBR_FULL"}}; }
SURFACE_VARIANTS_RE = re.compile(
    r"surface_variants\(\)\s*\{\s*return\s*\{(.*?)\};", re.DOTALL)
SET_RE = re.compile(r"\{([^{}]*)\}")
NAME_RE = re.compile(r"\"(\w+)\"")


class Define(NamedTuple):
    """One define of the engine's variants and the stages it changes."""
    name: str
    stages: frozenset


class Entry(NamedTuple):
    """One source of the cook manifest: its stage and its define sets."""
    source: str
    stage: str
    variants: list


def fail(message: str) -> SystemExit:
    """The audit could not read a list it audits, so it must not pass."""
    return SystemExit(f"check_shader_variants: {message}; the audit would "
                      f"pass vacuously")


def engine_defines(root: pathlib.Path) -> dict[str, Define]:
    """Each define the engine's variants are made of, by its constant."""
    text = (root / DEFINES_HEADER).read_text(encoding="utf-8")
    defines = {constant: Define(name, STAGES[stages])
               for constant, name, stages in DEFINE_RE.findall(text)}
    if not defines:
        raise fail(f"parsed no defines from {DEFINES_HEADER}")
    return defines


def define_of(defines: dict[str, Define], constant: str) -> Define:
    """The define behind a constant another list names."""
    if constant not in defines:
        raise fail(f"{constant} is not a define of {DEFINES_HEADER}")
    return defines[constant]


def shading_models(root: pathlib.Path) -> list[str]:
    """Every ShadingModel enumerator, in declaration order."""
    text = (root / MATERIAL_HEADER).read_text(encoding="utf-8")
    match = ENUM_RE.search(text)
    if match is None:
        raise fail("could not find the ShadingModel enum")
    models = ENUMERATOR_RE.findall(match.group(1))
    if not models:
        raise fail("parsed no shading models from the enum")
    return models


def model_defines(root: pathlib.Path,
                  defines: dict[str, Define]) -> dict[str, str]:
    """Each non-default model's define, from the engine's variant table."""
    text = (root / VARIANT_SOURCE).read_text(encoding="utf-8")
    rows = VARIANT_ROW_RE.findall(text)
    if not rows:
        raise fail("parsed no rows from the shading-model variant table")
    return {model: define_of(defines, constant).name
            for model, constant in rows}


def manifest_entries(root: pathlib.Path) -> list[Entry]:
    """The manifest's sources with their stage and define sets."""
    document = json.loads((root / MANIFEST).read_text(encoding="utf-8"))
    return [Entry(entry["source"], entry["type"],
                  [frozenset(variant) for variant in entry["variants"]])
            for entry in document.get("shaders", [])]


def cooked_variant_keys(entries: list[Entry], source: str) -> set[frozenset]:
    """The define sets the manifest cooks for `source`."""
    keys = {variant for entry in entries if entry.source == source
            for variant in entry.variants}
    if not keys:
        raise fail(f"the manifest has no entry for {source}")
    return keys


def authored_requests(root: pathlib.Path,
                      defines: dict[str, Define]) -> set[frozenset]:
    """Every define set the renderer can ask a surface's fragment for."""
    text = (root / VARIANT_SOURCE).read_text(encoding="utf-8")
    siblings = AUTHORED_REQUEST_RE.findall(text)
    if not siblings:
        raise fail("parsed no load_authored_variant calls")
    requests: set[frozenset] = set()
    for constant in siblings:
        base: frozenset = frozenset()
        if constant:
            sibling = define_of(defines, constant)
            if "fragment" in sibling.stages:
                base = frozenset({sibling.name})
        requests.update({base, base | {OPTIONAL_DEFINE}})
    return requests


def surface_cook_keys(root: pathlib.Path) -> set[frozenset]:
    """The define sets the surface cook writes."""
    text = (root / SURFACE_COOK).read_text(encoding="utf-8")
    match = SURFACE_VARIANTS_RE.search(text)
    if match is None:
        raise fail("could not find surface_variants()")
    return {frozenset(NAME_RE.findall(body))
            for body in SET_RE.findall(match.group(1))}


def describe(defines: frozenset) -> str:
    """A define set as the cook names it, for a readable finding."""
    return "-".join(sorted(defines)) if defines else "default"


def unasked_defines(defines: dict[str, Define], stage: str,
                    variants) -> list[str]:
    """Each define `variants` lists that does not change `stage`."""
    changing = {define.name for define in defines.values()
                if stage in define.stages}
    return sorted({name for variant in variants for name in variant} -
                  changing)


def model_findings(models: list[str], rows: dict[str, str],
                   cooked: set[frozenset]) -> list[str]:
    """The forward fragments the engine can ask for and nothing cooks."""
    findings: list[str] = []
    required = [frozenset()]
    for model in models:
        if model == DEFAULT_MODEL:
            continue
        if model in rows:
            required.append(frozenset({rows[model]}))
            continue
        findings.append(
            f"  ShadingModel::{model}: no row in the variant table in "
            f"{VARIANT_SOURCE}, so it loads no program of its own and "
            f"draws as {DEFAULT_MODEL}")
    for base in required:
        for wanted in (base, base | {OPTIONAL_DEFINE}):
            if wanted not in cooked:
                findings.append(
                    f"  {FORWARD_SOURCE}: the engine can ask for "
                    f"\"{describe(wanted)}\" but the manifest does not cook "
                    f"it, so that program does not load; add "
                    f"{sorted(wanted)} to its variants")
    return findings


def surface_findings(wanted: set[frozenset],
                     cooked: set[frozenset]) -> list[str]:
    """The authored fragments the renderer can ask for and nothing cooks."""
    return [f"  authored surfaces: the renderer can ask for "
            f"\"{describe(request)}\" but {SURFACE_COOK} does not cook it, "
            f"so no surface's program loads there; add it to "
            f"surface_variants()"
            for request in sorted(wanted - cooked, key=describe)]


def unasked_findings(defines: dict[str, Define], entries: list[Entry],
                     surface: set[frozenset]) -> list[str]:
    """What is cooked under a name no program can ask for."""
    listed = [(entry.source, entry.stage, entry.variants)
              for entry in entries]
    listed.append((f"{SURFACE_COOK}: surface_variants()", "fragment",
                   surface))
    return [f"  {source}: cooks a variant with {name}, which changes no "
            f"{stage} stage ({DEFINES_HEADER}), so no program asks for it"
            for source, stage, variants in listed
            for name in unasked_defines(defines, stage, variants)]


def uncooked_define_findings(defines: dict[str, Define],
                             entries: list[Entry]) -> list[str]:
    """The defines no source is cooked with for a stage they change."""
    cooked = {(entry.stage, name) for entry in entries
              for variant in entry.variants for name in variant}
    return [f"  {define.name}: changes the {stage} stage "
            f"({DEFINES_HEADER}), but the manifest cooks no {stage} source "
            f"with it, so no program that asks for it loads"
            for define in defines.values() for stage in sorted(define.stages)
            if (stage, define.name) not in cooked]


def main() -> int:
    """Runs the audit and reports findings; exit 1 when any exist."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", default=str(REPO_ROOT))
    args = parser.parse_args()
    root = pathlib.Path(args.root).resolve()

    defines = engine_defines(root)
    models = shading_models(root)
    entries = manifest_entries(root)
    forward = cooked_variant_keys(entries, FORWARD_SOURCE)
    surface = surface_cook_keys(root)
    authored = authored_requests(root, defines)

    findings = model_findings(models, model_defines(root, defines), forward)
    findings += surface_findings(authored, surface)
    findings += unasked_findings(defines, entries, surface)
    findings += uncooked_define_findings(defines, entries)
    if findings:
        print("shader variant audit failed:")
        for finding in findings:
            print(finding)
        return 1

    print(f"shader variant audit passed: {len(models)} shading model(s) over "
          f"the manifest's {len(forward)} {FORWARD_SOURCE} variant(s), "
          f"{len(authored)} requestable authored-surface variant(s) among "
          f"the surface cook's {len(surface)}, and {len(defines)} define(s) "
          f"cooked for the stages they change and no other")
    return 0


if __name__ == "__main__":
    sys.exit(main())
