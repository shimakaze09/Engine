// The editor's stored preferences: one key=value line each, in the
// [EnginePreferences][Editor] section of the layout file. One table reads
// and writes them, so a line is always read the way it was written, and they
// are staged and replaced atomically with the layout rather than kept in a
// file of their own.

#pragma once

#include <cstddef>

namespace engine::editor {

/// Registers the section with the current ImGui context, once. Called
/// before the layout is read, with the console variables its lines set
/// registered: a line whose variable is not is ignored.
void register_preference_store() noexcept;

/// Reopens the main window at the geometry the layout file stored, once,
/// after the layout has loaded; a first launch, with nothing stored, keeps
/// the display-scaled default the platform opened.
void apply_stored_window_geometry() noexcept;

} // namespace engine::editor
