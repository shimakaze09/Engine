// Declares the packer's side of a model source's recorded contents
// (engine/content/source_contents.h): one entry per primitive the file
// holds, marked with the file the cook made of it or why it made none,
// and written into the primary output's .cookmeta.

#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include <cgltf.h>

#include "engine/core/json.h"

namespace engine::tools {

/// What the cook made of every primitive of one source.
struct SourceContentsRecord final {
  struct Entry final {
    std::size_t mesh = 0U;
    std::size_t primitive = 0U;
    std::string meshName{};
    std::string material{};
    /// File name of the cooked .mesh beside the primary; empty when the
    /// cook made none.
    std::string output{};
    std::string notImported{};
  };
  /// In the file's order, up to content::kMaxSourceContentsEntries.
  std::vector<Entry> entries{};
  /// Primitives past the cap, counted rather than listed.
  std::size_t omitted = 0U;
  /// File name of the model prefab; empty when none was written.
  std::string modelPrefab{};
};

/// The record for `data`, every primitive marked as not imported because
/// it was not selected, until a cook marks it otherwise.
SourceContentsRecord begin_source_contents(const cgltf_data &data);

/// Marks the primitive as cooked to `outputPath` (only its file name is
/// recorded: every cooked primitive sits beside the primary's .cookmeta).
void mark_cooked(SourceContentsRecord *record, std::size_t mesh,
                 std::size_t primitive, const std::string &outputPath);

/// Marks the primitive as not imported, for `reason`.
void mark_not_imported(SourceContentsRecord *record, std::size_t mesh,
                       std::size_t primitive, const char *reason);

/// Writes the record's members into the .cookmeta object `writer` is in.
void write_source_contents(core::JsonWriter &writer,
                           const SourceContentsRecord &record);

} // namespace engine::tools
