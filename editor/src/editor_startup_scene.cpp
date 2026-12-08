// Opens the project's startup scene when an editor session begins: after
// a world is bound and only when autosave holds no recovery, so an
// author's unsaved work is offered back before anything replaces it.

#include "editor_startup_scene.h"

#include <cstdio>

#include "editor_autosave.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"

namespace engine::editor {

namespace {

constexpr const char *kLogChannel = "editor.scene_document";

} // namespace

void scene_document_open_startup_scene() noexcept {
  EditorSession &session = editor_session();
  if (!session.document.startupScenePending || (session.world == nullptr) ||
      autosave_recovery_pending()) {
    return;
  }
  session.document.startupScenePending = false;
  // Something already opened, or edited, stays as it is.
  if (session.document.hasPath || scene_document_is_dirty()) {
    return;
  }
  const char *scene = editor_scene_path();
  // Opened by its file, as a scene chosen in a dialog is, so the document
  // and Recent Scenes name the file wherever the editor was started.
  char osPath[kMaxDocumentPathLength] = {};
  if ((scene[0] == '\0') ||
      !core::vfs_resolve_os_path(scene, osPath, sizeof(osPath)) ||
      !perform_scene_open(osPath)) {
    char message[kMaxDocumentPathLength + 128U] = {};
    std::snprintf(message, sizeof(message),
                  "the project's startup scene '%s' did not open; the editor "
                  "shows the built-in scene",
                  scene);
    core::log_message(core::LogLevel::Warning, kLogChannel, message);
  }
}

} // namespace engine::editor
