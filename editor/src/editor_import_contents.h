// Declares the import inspector's Contents section for a model source:
// every mesh and primitive the file holds and what its cook made of each,
// the cooked file or why it made none, and the model prefab, as the cook
// recorded them (engine/content/source_contents.h); the editor cannot
// parse a model format itself. import_contents gives an agent the same
// list (decision 0027).

#pragma once

#include "engine/content/source_contents.h"

namespace engine::editor {

/// The recorded contents of the source at OS path `sourcePath`, read when
/// the path differs from the previous call's or the cache was invalidated;
/// nullptr for a null or empty path, or when the record cannot be
/// allocated. Valid until the next call.
const content::SourceContents *
source_contents_for_asset(const char *sourcePath) noexcept;

/// Drops the cached record, so a recook's is read (Reimport, a settings
/// edit).
void invalidate_source_contents_cache() noexcept;

/// Draws the Contents section for the model source at `sourcePath`.
void draw_source_contents(const char *sourcePath) noexcept;

/// Registers import_contents, which prints the recorded contents of the
/// source at a project-relative path, a line a primitive, and returns how
/// many it listed. False when the console refuses it, as it does a
/// repeated registration.
bool register_import_contents_command() noexcept;

} // namespace engine::editor
