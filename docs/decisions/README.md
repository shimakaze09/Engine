# Decision records

One file per decision, with the date it was made and why. Append-only: a
decision that no longer holds is superseded by a new record that links back
to it. A record's decision text is never rewritten; the one edit allowed in
place is a **Status** line or an inline supersession note saying where the
code or a later record has moved past it.

This is the only place in the repository where dates belong. The rules live
in `CLAUDE.md`, the invariants in `docs/architecture.md`, the direction in
`docs/vision.md`, and open work on the GitHub tracker — none of them carry
history.

| # | Decision | Date |
| --- | --- | --- |
| [0001](0001-bgfx-as-the-rhi.md) | bgfx is the rendering backend | 2026-07-19 |
| [0002](0002-macos-is-a-test-lane.md) | macOS is a build and headless-test lane (editor and shipping clauses superseded by 0015) | 2026-08-09 |
| [0003](0003-script-trust-model.md) | v0.x scripts are author-local and trusted, but VFS-jailed | 2026-08-09 |
| [0004](0004-engine-first.md) | The engine is the product; templates are fixtures | 2026-08-25 |
| [0005](0005-comments-by-complexity.md) | Declarations are documented by complexity | 2026-09-09 |
| [0006](0006-foundation-work-runs-serially.md) | Foundation work runs serially, and overlap never selects work | 2026-09-18 |
| [0007](0007-defect-budget.md) | A defect budget replaces open-ended auditing | 2026-09-18 |
| [0008](0008-evidence-before-status.md) | No status claim without named evidence | 2026-09-18 |
| [0009](0009-net-negative-documentation.md) | Documentation is net-negative | 2026-09-18 |
| [0010](0010-handles-bump-on-release.md) | A generational handle always bumps on release | 2026-09-18 |
| [0011](0011-budgets-check-the-handle.md) | An input budget is enforced on the handle that is read | 2026-09-18 |
| [0012](0012-defect-budget-is-a-flow-rule.md) | The defect budget is a flow rule, not a ceiling | 2026-09-18 |
| [0013](0013-malformed-authored-fields-refuse-the-load.md) | A malformed authored field refuses the load | 2026-09-18 |
| [0014](0014-severity-is-impact.md) | Severity is impact; counts are signals; consolidation needs identity | 2026-09-20 |
| [0015](0015-commercial-anime-engine-on-six-platforms.md) | The product is a commercial anime-game engine: three editor platforms, six shipping targets (anime parts superseded by 0024) | 2026-09-21 |
| [0016](0016-a-project-is-the-unit-of-authoring.md) | A project is the unit of authoring and shipping | 2026-09-21 |
| [0017](0017-materials-carry-a-shading-model.md) | A material carries its shading model; passes are chosen per draw | 2026-09-21 |
| [0018](0018-authors-compose-shading.md) | Authors compose shading; the engine ships the pieces and the presets | 2026-09-22 |
| [0019](0019-the-simulation-owns-time-and-randomness.md) | The simulation owns its time and its randomness | 2026-09-22 |
| [0020](0020-issues-are-classified-before-they-are-worked.md) | Every issue is classified blocker, deferred or feature, and worked in that order (labels superseded by 0023) | 2026-09-25 |
| [0021](0021-the-music-file-cap-is-advisory.md) | The streamed-music file cap is advisory | 2026-09-26 |
| [0022](0022-the-engine-patches-bgfx-locally.md) | The engine patches bgfx locally, at configure time | 2026-10-04 |
| [0023](0023-labels-say-what-milestones-say-when.md) | Labels say what an issue is; milestones say when it is worked | 2026-12-07 |
| [0024](0024-the-renderer-aims-at-unreal.md) | The renderer aims at Unreal's; a style is something authors build | 2026-12-07 |
| [0025](0025-small-units-and-loose-coupling.md) | Small units and loose coupling are gated, not reviewed | 2026-12-07 |
| [0026](0026-components-form-a-dag.md) | Components form a DAG, not only modules | 2026-12-08 |
| [0027](0027-agents-drive-the-engine.md) | AI agents can drive the engine | 2026-12-08 |
| [0028](0028-scripts-get-a-typed-object-model.md) | Scripts get a typed object model on Lua; heavy gameplay runs as native C++ modules | 2026-12-09 |
| [0029](0029-every-script-has-its-own-namespace.md) | Every script has its own namespace; the engine's API is read-only | 2026-12-12 |
| [0030](0030-the-editor-imports-through-the-packer.md) | The editor imports through the asset packer, as a child process | 2026-12-20 |
| [0031](0031-a-move-keeps-the-asset-and-its-cook.md) | A move carries an asset's cook; a rename recooks it | 2026-12-20 |
| [0032](0032-small-triangles-are-rasterized-in-two-runs.md) | Small triangles are rasterized by dispatches in two runs, with 32-bit atomics | 2026-12-25 |
