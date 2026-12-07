# 0025 — Small units and loose coupling are gated, not reviewed

**Date:** 2026-12-07. Owner decision: engineering best practice,
including minimal coupling and small code blocks, must be adhered to.

## Context

CLAUDE.md held one size rule, a ~1,000-line review trigger for engine
sources, and it was [REVIEW] only. The 2026-12-07 review (#1249) found
`renderer::flush_deferred_path` at 1,017 lines with a cognitive
complexity of 399, 24 functions of 200 lines or more, 49 taking eight or
more parameters, and 23 engine sources past the trigger. Nothing stopped
the next one. Coupling had one gate, `tools/check_module_deps.py`, for
the direction of dependencies between modules.

## Decision

1. **Limits.** An engine function body stays within 60 lines, takes at
   most 6 parameters, nests at most 4 levels and has a cognitive
   complexity of at most 25. An engine source file stays within 1,000
   lines. Forty lines is the aim for a function: Google's C++ style
   guide asks for a split to be considered there; 60 is the hard stop.
   The complexity limit is clang-tidy's default.
2. **Measured by the compiler's syntax tree.** `tools/check_code_size.py`
   runs clang-tidy's `readability-function-size` and
   `readability-function-cognitive-complexity` over every engine
   translation unit in the clang-tidy CI job, and counts file lines in
   the static-checks job. Brace-counting tools misread preprocessor
   branches; the syntax tree does not.
3. **Older code is held, then ratcheted down.** What broke the limits on
   2026-12-07 is recorded in `tools/code_size_baseline.json`. A new
   violation fails; a recorded one that grows fails; one that shrinks
   fails until the same change records it. The baseline can be written
   only when nothing is new or grown, so it cannot absorb a regression.
4. **Coupling.** A module depends only on modules below it, and only
   through their `include/` headers (the module gate). Code receives
   what it uses as parameters or owned members: no new mutable globals,
   service-locator lookups or global setters. The ones that exist are
   tracked (#818, #813, #849) and removed, never copied.

## Consequences

- #1249 is the work of shrinking the baseline: a change that touches a
  recorded function leaves it smaller, and the renderer's pass split
  (#1024) takes the largest one.
- The clang-tidy job runs a second clang-tidy pass over the engine
  translation units.
