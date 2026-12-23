// Declares where the cook of a source puts its primary output, the file the
// runtime loads the source as. A source cooked before keeps the output it
// has; one never cooked takes its own name beside it. Two sources can ask for
// the same one, and no cook takes what another source cooks to: hero.gltf and
// hero.glb both cook to hero.mesh, and a file copied together with its .meta
// has the identity its original's output is recorded under. Of a file that is
// where a source would cook to, it says whether another source left it there.

#pragma once

#include <cstddef>

#include "engine/core/asset_identity.h"

namespace engine::editor {

/// The suffix the cook of the source at `sourcePath` gives its primary
/// output beside it, or nullptr when the path is not the source form of a
/// type the packer cooks to such a file. A shader has none: it cooks through
/// its manifest, every variant at once. Reads the path only.
const char *cooked_output_suffix(const char *sourcePath) noexcept;

/// Writes where the cook of the source at OS path `sourcePath` puts its
/// primary output: a surface's cooked index; for any other the file the
/// catalog records for it, else the source's name with its type's cooked
/// suffix. False, with why in `why`:
/// - when no such path fits `size`;
/// - when another source in the project has the same identity, unless what
///   this one was cooked to lies beside it as the cook left it, and is not the
///   other's too: one of the two needs an identity of its own;
/// - when what is there is the output of another source in the project: one of
///   the two needs another name.
/// An output whose source is gone, or has another of its own, is there for the
/// taking. Reads the disk and the asset index; main thread.
bool cook_output_path(const char *sourcePath, char *out, std::size_t size,
                      char *why, std::size_t whySize) noexcept;

/// Whether the cooked file at OS path `output` was made from another source
/// than the one whose identity is `source`, as the stamp beside it says: one
/// that had the source's name before and was deleted or renamed. False when
/// either has no identity to tell by. Reads the disk.
bool cooked_from_another(const char *output,
                         const core::AssetGuid &source) noexcept;

} // namespace engine::editor
