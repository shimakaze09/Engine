// Declares the packer's move verb: moving a source or a folder within a
// project together with its identity sidecar and everything cooked from
// it, so every reference made by GUID still resolves and nothing recooks.

#pragma once

namespace engine::tools {

/// Exit codes of `asset_packer --move`, for a caller that branches on
/// them (the editor, an agent).
inline constexpr int kMoveUsage = 2;
/// Refused before anything was written; the diagnostic says why.
inline constexpr int kMoveRefused = 30;
/// A copy failed; everything written was removed and the origin is as
/// it was.
inline constexpr int kMoveCopyFailed = 31;
/// Everything is at the destination, but some origin files could not be
/// removed; each is named, and deleting them finishes the move.
inline constexpr int kMoveCleanupIncomplete = 32;

/// Runs `asset_packer --move <from> <to> [--root <dir>]`.
///
/// `from` is a source file or a folder; `to` is the path it takes, which
/// must not exist, in a folder that does. A file keeps its name: a cooked
/// output is named after its source, so a rename changes what the cook
/// writes and is a recook, as it is in Unity, whose import key holds the
/// asset's name but not its folder. A file moves with its `.meta`
/// sidecar, its thumbnails, every output and cook stamp beside it that
/// its GUID produced, and the files those cooks read under its folder that
/// have no sidecar, so are no asset of their own (a glTF's `.bin`, which
/// the editor shows as part of its source); a folder moves whole, with its
/// own sidecar.
/// The stamps and `.cookmeta` records name every file relative to
/// themselves, so they move byte for byte and still certify the set: the
/// next cook of the moved source is skipped as up to date.
///
/// Refused, with nothing written, when a cook stamp under `--root` (by
/// default the folder `from` is in) names a dependency by a relative path
/// and only one of the two is moving: a glTF and a texture it reads that
/// has a sidecar of its own, or a `.bin` moved without its glTF. That path
/// would no longer name the file, for the stamp or for the source.
/// A sidecar, a cook stamp or a cooked output is refused too: they move
/// with their source.
///
/// Every file is copied first, each through an atomic write, and the
/// origin is removed only once the whole destination is written, its
/// cook stamps before what they certify and its sidecars last. A failure
/// or an interruption therefore never loses a file: at worst both copies
/// exist, and the catalog reports the duplicate identity by path.
int run_asset_move(int argc, char **argv);

} // namespace engine::tools
