// Declares what an agent's scene_open and scene_save do in the editor
// (decision 0027), which the runtime reaches through the editor bridge's
// open_agent_scene and save_agent_scene. While the editor is not in Play
// the World belongs to its scene document, so the document opens and saves
// it, as File > Open and File > Save As do: what Save writes next, the
// undo history, the selection and Recent Scenes go with the scene. A load
// past the document would leave it naming the scene before, and the next
// Save would write the new scene over that one's file. Neither command
// waits for a person: where a menu item would ask one, it is refused with
// a reason that names what to run instead.

#pragma once

#include <cstddef>

#include "engine/runtime/editor_bridge.h"

namespace engine::editor {

/// The bridge's open_agent_scene: opens the project's scene at `path` as
/// the scene document. Refused, with nothing changed and why in
/// `outReason`, over unsaved changes unless `discardChanges`, when the
/// scene does not load, and while Play is paused, when the load would wait
/// for Play to resume. InPlay, with nothing done, while playing.
runtime::AgentSceneOpen open_agent_scene(const char *path, bool discardChanges,
                                         char *outReason,
                                         std::size_t capacity) noexcept;

/// The bridge's save_agent_scene: writes the scene to the project path
/// `path`, which becomes the scene document's file. False, with the
/// document unchanged and why in `outReason`, in Play, when the World is
/// the game's, and when the file cannot be written.
bool save_agent_scene(const char *path, char *outReason,
                      std::size_t capacity) noexcept;

} // namespace engine::editor
