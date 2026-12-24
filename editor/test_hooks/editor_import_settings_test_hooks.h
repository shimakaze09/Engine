// Counts the sidecar reads of the import settings the editor shows, for the
// suite that holds it to one read a selection.

#pragma once

#include <cstdint>

namespace engine::editor {

/// Sidecar reads so far.
std::uint64_t import_settings_read_count() noexcept;

} // namespace engine::editor
