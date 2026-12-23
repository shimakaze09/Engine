// Public cross-module entry point for the runtime cooked-asset trust
// checks: the CAS tables and the .cookmeta and .cookstamp readers stay
// implemented in the module-private asset_stale_check.cpp; this header is
// the one public declaration so every cooked-asset consumer (the
// renderer's mesh loader, runtime .skel/.anim loaders) routes through the
// same once-per-asset check.

#pragma once

#include <cstdint>

namespace engine::content {

/// Logs a once-per-asset warning when the cooked file's recorded source,
/// or any file its cook stamp records as a dependency (a glTF's external
/// buffers and images), changed after the last cook, naming the changed
/// dependency. A source renamed outside the engine together with what it was
/// cooked to is looked for under the name it has now (source_now in
/// cook_stamp_names.h), whatever has its old one. Silent for a file that
/// cannot be read -- a shipped build carries no sources -- and for an asset
/// with no sidecar or stamp.
void warn_if_cooked_asset_stale(const char *cookedPath) noexcept;

/// Whether the output a cook stamp records as `recordedPath`, relative to
/// the stamp, is a document an author edits too: a type whose authored
/// file is what the runtime reads (AssetSourcePolicy::Source), as a
/// model's materials and prefab are. What an author changed in one stays:
/// the packer writes over or removes only a file that is as a cook wrote
/// it (kCookedDocumentMarkKey in cook_contract.h), and a load accepts
/// whatever the file holds. False in a folder is_in_hidden_content_folder
/// hides, as a thumbnail is, and for null. Pure.
bool cook_output_is_document(const char *recordedPath) noexcept;

/// Validates the cooked asset's generation against its .cookstamp output
/// manifest before a load accepts it: every essential output
/// the stamp certifies must exist with matching content bytes, so a torn
/// or mixed cook (new mesh beside an old sidecar, or the reverse) is
/// rejected instead of silently loaded. Outputs renamed outside the engine
/// together with their stamp are looked for under the names they have now
/// (StampedNames in cook_stamp_names.h). Two kinds of output never reject
/// it: a presentation output under .thumbnails/ only warns, and a document
/// (cook_output_is_document) may hold anything, warning when it is
/// missing. A stamp declaring a newer schema than
/// cook_contract.h's, or a TOOL_VERSION other than its, is rejected: it
/// certifies outputs of a format or import semantics this build was not
/// cooked against. A missing stamp or a pre-manifest schema is accepted
/// after a once-per-asset notice — never-certified content (hand-placed
/// or legacy) stays loadable. Verdicts are cached per path and stamp
/// content, so a recook, which rewrites the stamp, is checked afresh;
/// safe from the streaming worker.
bool cooked_asset_generation_ok(const char *cookedPath) noexcept;

/// When the cooked asset at `cookedPath` last changed generation: the
/// write time of its stamp, which a cook writes last as the commit of
/// everything it certifies, or the asset's own write time when no stamp
/// sits beside it (hand-placed content). 0 when neither exists. Reading
/// the stamp rather than the asset means a poll never sees a cook half
/// written. Same clock as core::file_mtime_ns.
std::int64_t cooked_generation_write_time(const char *cookedPath) noexcept;

/// Clears the once-per-asset warning memory and the per-session
/// generation verdicts; a run's teardown calls it so a later run in the
/// same process re-checks every asset, and tests call it between cases.
void reset_cooked_asset_stale_warnings() noexcept;

} // namespace engine::content
