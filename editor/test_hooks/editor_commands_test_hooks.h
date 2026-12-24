// Makes command allocations fail, and says whether a gizmo drag is open,
// for the suites that check what the editor records, and refuses to record.

#pragma once

#include <cstddef>

namespace engine::editor {

/// The next `count` command allocations fail as if out of memory.
void editor_commands_inject_allocation_failures(std::size_t count) noexcept;

/// True while a gizmo gesture is open (gizmo_track_gesture).
bool gizmo_has_gesture() noexcept;

} // namespace engine::editor
