// Declares the packer's move verb: moving a source or a folder within a
// project together with its identity sidecar and everything cooked from
// it, so every reference made by GUID still resolves and nothing recooks,
// or renaming a source in its folder, which cooks it again under its new
// name.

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
/// A renamed source did not cook under its new name; everything written
/// was removed and the origin, with its cooked set, is as it was.
inline constexpr int kMoveCookFailed = 33;

/// Runs `asset_packer --move <from> <to> [--root <dir>]`, with a
/// surface's toolchain flags (`--shaderc`, `--shader-include`,
/// `--engine-shaders`, `--profiles`) passed to a rename's cook.
///
/// `from` is a source file or a folder; `to` is the path it takes, which
/// must not exist, in a folder that does. A folder may take a new name; a
/// file either keeps its name and moves, or keeps its folder and its
/// extension and is renamed. A cooked output is named after its source, so
/// a rename changes what the cook writes and is a recook, as it is in
/// Unity, whose import key holds the asset's name but not its folder:
/// the source, its `.meta` sidecar and its thumbnails take the new name,
/// the source is cooked once per cooked set it had, through the cook the
/// command line runs, to that set's primary output named after the new
/// name, and only then are the old outputs and stamps removed. Each
/// output keeps the local id its sub-name gives it, so every reference by
/// GUID still resolves. A cook that fails removes what it and the copy
/// wrote, leaving the origin and its cooked set as they were
/// (kMoveCookFailed). A stamp listing an output not named after the
/// source refuses the rename.
///
/// A file moves with its `.meta`
/// sidecar, its thumbnails, every output and cook stamp its GUID produced
/// in the folder its importer cooks to (beside it, or a surface's
/// `bgfx/cooked/`), and the files those cooks read under its folder that
/// have no sidecar, so are no asset of their own (a glTF's `.bin`, which
/// the editor shows as part of its source); a folder moves whole, with its
/// own sidecar.
/// The stamps and `.cookmeta` records name every file relative to
/// themselves, so what moves with them still holds; a moved stamp records
/// a dependency that stays (the engine shaders a surface is compiled
/// into) again from its new folder, keeping every hash. The next cook of
/// the moved source is skipped as up to date.
///
/// Refused, with nothing written, when a cook stamp under `--root` (by
/// default the folder `from` is in) names a dependency by a relative path,
/// only one of the two is moving, and the source names that dependency
/// itself (Importer::sourceNamesDependencies): a glTF and a texture it
/// reads that has a sidecar of its own, or a `.bin` moved without its
/// glTF. The source would no longer find the file. A stamp left behind by
/// a dependency that moves is refused too, since nothing rewrites it.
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
