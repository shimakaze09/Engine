# 0031 — A move carries an asset's cook; a rename recooks it

**Date:** 2026-12-20. Decided by the agent under the owner's standing
instruction to settle technical design from how established engines do
it (recorded on #1094).

**Status:** In force (#150). The contract is
`engine_integration_asset_packer_move`,
`engine_integration_asset_packer_surface` for a surface,
`engine_integration_asset_packer_renamed_source` for a source renamed
outside, `engine_integration_asset_packer_renamed_set` for one renamed
with what it was cooked to and, from the editor,
`engine_integration_editor_asset_move`,
`engine_integration_editor_asset_rename`,
`engine_integration_editor_open_asset_move` for what the editor has open
and, for a surface, `engine_integration_editor_surface_cook` and
`engine_integration_editor_surface_gpu`.

## Context

Documents name meshes, materials, sounds and prefabs by GUID, so a moved
asset keeps every such reference as long as its `.meta` sidecar moves with
it. What it cooked to is the harder part. Cooked outputs sit beside their
source, named after it (`barrel.gltf` cooks to `barrel.mesh`, its
`.cookmeta`, `.hull`, thumbnail and `.cookstamp`), and the stamp is what
certifies them and identifies them to the catalog. #150 asked for a rename
or a move to cost no recook.

Unity's asset database keys an import by the asset's GUID and contents
and by its file name, not its folder: moving an asset reuses its import,
and renaming one reimports it, because the name is an input to what the
importer makes ("Refreshing the Asset Database", Unity 2022.3 manual,
static dependencies). The same holds here, since an output's name comes
from its source's.

## Decision

- **A move keeps the file's name, and costs no recook.** The source, its
  sidecar, its thumbnails, every output and stamp its GUID produced, and
  the files its cook read beside it that have no sidecar (a glTF's
  `.bin`, which the editor shows as part of its source) move together,
  and a folder moves whole with its own sidecar. The cooked set is
  found where the source's importer cooks it, beside the source or, for
  a surface, in `bgfx/cooked/` beside it, where the shader system loads
  it from. Every path a stamp or `.cookmeta` records is relative to that
  record (the `.cookmeta`'s from layout version 3), so what moves with
  it still holds; a dependency that stays where it is, the engine shaders
  a surface is compiled into, is recorded again from the stamp's new
  folder, as Unity's artifact database keys a dependency by the project's
  path to it rather than by the importing asset's place (#1604). The
  hashes are kept, so the moved stamp certifies the same cook and the next
  cook of the moved source is skipped as up to date.
- **A rename is a recook**, of the renamed source only, as in Unity,
  and keeps the folder, so moving and renaming are two steps. The
  packer's `--move` given a new name in the same folder copies the
  source, its sidecar and its thumbnails to the new name, cooks the
  source there once per cooked set it had, through the cook its command
  line runs, and only then removes the old outputs and stamps. A stamp
  that does not list the output it is named after, a copy some other
  program made of one, is no cooked set, and stays. An output
  is named after its source's stem and its local id comes from the rest
  of its name, so each keeps its identity, and every reference by GUID
  still resolves; the session moves each record to its renamed output
  under the id it had. A material or prefab its author changed is carried
  to the new name as it is, with what the old stamp records of it, so the
  cook there keeps it (decision 0030). An asset of its own that has the
  place of one keeps its name, so the model goes back to the source's,
  which the packer warns of; a move leaves it where it is too, and the
  next cook warns. A cook that fails leaves the source and its cooked set
  as they were, as a failed reimport keeps the previous artifact, and what
  it wrote is removed, but for an output other than a document that the
  old set did not have. A rename keeps
  the extension, which says what the file is; a folder rename is a move,
  since every file in it keeps its name.
- **A source renamed in another program keeps its cooked set** (#1637),
  whose names nothing changed. A cook of it to that set gives each output
  the local id it had, by the set's own name rather than the source's: the
  set is the source's while the stamp names the source's identity and
  records the output under it. That identity is the one the source had when
  the cook began, since a rename during the cook takes the `.meta` along.
  Any other name a source is cooked to has no identity, or one asset would
  have two files. The next rename here gives the source and its set one name
  again; back to the name the set has, it leaves the set as it is. It
  refuses when two sets would take that name, and names both, so the one
  nobody uses can be deleted.
- **A cooked set renamed there with its source stays the source's.** Its
  stamp still lists the names the cook gave, and what has those by now may
  be another source's, so the packer reads the names from the stamp's own,
  which was renamed with them. A cook of the source runs then, whatever the
  hashes say, to list the names as they are. First it gives a file the rename
  left out the new name too, so a material its author changed stays the
  source's; and it deletes a file it no longer makes only while that holds
  what the stamp recorded. A move or a rename here takes such a set along
  like any other, but for a file with one of its names that holds something
  else, which is another source's. When the source has the same assets under
  the names a cook gave them too, the other set is a copy, and stays. So does
  the set of another source beside it that has the same identity, as a source
  copied with its `.meta` has.
- **The packer moves**, as `asset_packer --move <from> <to>`, because it
  owns the records a move must keep true. The editor runs it as it runs a
  cook (decision 0030), to completion as Unity's `AssetDatabase.MoveAsset`
  does, then moves the session's records of what moved to their new
  paths under the ids they had (#1606), and with a surface's record the
  shader programs loaded from it, which follow its cook at the new path
  (#1614).
- **A move that would break a path is refused** with nothing written: a
  dependency the source itself names relatively must stay where the
  source finds it, so moving a glTF without a texture it reads that is
  an asset of its own, or a `.bin` without its glTF, is refused, and a
  folder holding both is what moves. Each importer says whether its
  source names its dependencies (a glTF does) or the importer finds them
  (a surface's engine shaders, found from the toolchain), and only the
  first refuses. A surface's rename cooks it again with the shader
  toolchain flags given to `--move`, and without them fails, changing
  nothing; the editor gives them to every run of the packer (decision
  0030). A cooked file or a sidecar moves only with its source.
- **The documents that name a moved asset by its path follow it**
  (#1608), as Godot's FileSystem dock rewrites a moved file's dependents
  and its project settings' main scene and autoloads. Scripts, animation
  controllers and clips are named by path in scenes and prefabs, and the
  project file names its scenes and main script by path. Before the
  files move, the editor reads every document the reference index says
  names a moved asset, the open scene and the project file, and rewrites
  in memory exactly the string values that name one, keeping every other
  byte, with the scanner the index and Find Usages use, so the three
  agree on what a reference is. After the packer moves the files, the
  rewrites are written as one transaction; if one fails, the ones written
  are put back and the files moved back. An open scene the move rewrites
  is saved first when it has unsaved changes and reopened after, as
  Godot saves and reloads it; one that names a moved asset while playing,
  or before it has a path, refuses the move.
- **What the editor has open, selected or listed follows it too** (#1619),
  as Godot's FileSystem dock gives each loaded resource its new path,
  re-points its open scenes and moves its own current path. An open
  material, Particle System or Post Profile keeps its unsaved changes and
  its undo history and saves to the moved file. The asset or scene waiting
  behind an unsaved-changes prompt, Recent Scenes, the Inspector's
  selection and the Assets panel's folders take their new paths. An open
  asset whose file the move rewrote matches the rewritten file, unless the
  file had already changed outside the editor.
- **Copy, then remove.** Every file is written at the destination through
  an atomic write before any origin is removed, stamps first and sidecars
  last, so a failure or an interruption leaves at worst two copies, and
  never loses one. The editor gives the one at the new place an identity of
  its own when it next takes the folder in, and where it knows neither, the
  catalog reports that they share one (decision 0030). An origin saved
  after it was copied stays too, since only it holds what was saved, and
  the move names it.

## Consequences

- Lua code that names a path, a `require` or a scene to load, is the
  script author's and is not rewritten, as Godot leaves the paths in its
  scripts' code; such a path no longer names the file once it moves.
  The packer moves files alone, as it reads no documents.
- Reopening a rewritten open scene drops its undo history, as reloading
  a scene from disk does.
- The editor waits for a move, so renaming a surface holds it while the
  packer compiles every variant and profile of the surface again.
- A moved folder costs a copy of every file in it, not a rename of the
  directory: a rename would be one atomic step only on one volume, and
  the copy is what lets a failure leave the origin whole.
