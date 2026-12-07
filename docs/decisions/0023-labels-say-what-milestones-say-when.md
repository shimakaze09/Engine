# 0023 — Labels say what an issue is; milestones say when it is worked

**Date:** 2026-12-07. Owner decision. Supersedes the class labels and the
found-by labels of [0020](0020-issues-are-classified-before-they-are-worked.md);
its work order and its "audits continue" rule stand.

## Context

The tracker held 852 issues, 409 open. An open issue carried about seven
labels from five families: class, severity, kind, found-by and areas.
`audit` sat on four of every five issues, so it told a reader nothing.
Class and the slice an issue served were both "when", kept in two
places: a label, and a free-text Slice answer that only the feature form
asked for. Titles carried a third copy of the labels as prefixes such as
`[P2][Audit]`, and ran to a median of 107 characters. The vision's four
slices had no place on the tracker at all, so nothing showed how close
any of them was.

## Decision

1. **Labels say what an issue is.** One kind: `bug`, `debt` or
   `feature`. A severity `P0`–`P3` on every bug and debt, by the scale in
   [0014](0014-severity-is-impact.md); features take none. One or two
   areas, the owning one first. `regression` keeps the health signal.
2. **Milestones say when.** `1 Slice plays`, `2 Renders like Unreal`,
   `3 Ships` and `4 Hour test`, in the order the vision sequences them
   (content before replatform, [0015](0015-commercial-anime-engine-on-six-platforms.md)
   point 7), then `Backlog`. The lowest-numbered open milestone is
   current and takes what `blocker` meant. `Backlog` takes what
   `deferred` meant, plus v1 features no slice demo needs yet. A closed
   issue keeps the milestone it was worked under, so each milestone's
   bar shows the work done toward its slice. A slice is still done when
   its demo passes, not when its bar is full.
3. **`observed` and `audit` are dropped.** The rule they served stands:
   anything observed in real use is at least P2.
4. **`verify` marks a merged fix that waits for an observation** its
   closure needs, so the owner can find every such check in one filter.
5. **Titles name the problem or capability in a few words.** No
   prefixes: labels and the milestone carry severity, kind and slice.
6. **Epics are parent issues** with their scope as sub-issues, so GitHub
   shows each epic's progress.
