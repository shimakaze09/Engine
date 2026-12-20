# 0031 — A move carries an asset's cook; a rename recooks it

**Date:** 2026-12-20. Decided by the agent under the owner's standing
instruction to settle technical design from how established engines do
it (recorded on #1094).

**Status:** In force (#150). The contract is
`engine_integration_asset_packer_move` and, from the editor,
`engine_integration_editor_asset_move`.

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
  and a folder moves whole with its own sidecar. Every path
  a stamp or `.cookmeta` records is relative to that record (the
  `.cookmeta`'s from layout version 3), so the records move byte for byte
  and still certify the set; the next cook of the moved source is skipped
  as up to date.
- **A rename is a recook**, of the renamed source only, as in Unity.
- **The packer moves**, as `asset_packer --move <from> <to>`, because it
  owns the records a move must keep true. The editor runs it as it runs a
  cook (decision 0030), to completion as Unity's `AssetDatabase.MoveAsset`
  does, then moves the session's records of what moved to their new
  paths under the ids they had (#1606).
- **A move that would break a path is refused** with nothing written: a
  cook stamp and a dependency it names relatively must stay together, so
  moving a glTF without a texture it reads that is an asset of its own,
  or a `.bin` without its glTF, is refused, and a folder holding both is
  what moves. A cooked file or a sidecar moves only
  with its source.
- **Copy, then remove.** Every file is written at the destination through
  an atomic write before any origin is removed, stamps first and sidecars
  last, so a failure or an interruption leaves at worst two copies, which
  the catalog reports as a duplicate identity, and never loses one.

## Consequences

- Scripts, animation controllers and clips are still named by path in
  scenes and prefabs, so a move does not keep those references. The
  editor refuses a move carrying a script (Lua names its modules by
  path), or a controller or clip a document names, until those fields
  carry identity; the packer cannot tell, as it reads no documents.
- A moved folder costs a copy of every file in it, not a rename of the
  directory: a rename would be one atomic step only on one volume, and
  the copy is what lets a failure leave the origin whole.
