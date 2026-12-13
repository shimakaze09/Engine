// Implements the scene_view console command declared in
// editor_scene_view_commands.h over the editor camera's own mode setters,
// so the command, the overlays and the shortcuts change the view alike.

#include "editor_scene_view_commands.h"

#include "editor_session.h"

#include "engine/core/console.h"
#include "engine/editor/editor_camera.h"

#include <cstdio>
#include <cstring>

namespace engine::editor {

namespace {

using core::ConsoleArg;
using core::ConsoleCommandSpec;
using core::ConsoleValueType;

constexpr ConsoleArg kSceneViewArgs[] = {
    {"mode", ConsoleValueType::String, false,
     "perspective, orthographic, 2d or 3d; none reports the mode", false,
     0.0, 0.0},
};

constexpr ConsoleCommandSpec kSceneViewSpec{
    "scene_view",
    "Report the Scene view's mode, or set it: perspective, orthographic, "
    "2d or 3d",
    kSceneViewArgs,
    1U,
    ConsoleValueType::String,
    "The mode after the command: perspective, orthographic or 2d",
    false};

/// The camera's mode as the command reports it.
const char *mode_name(const EditorCamera &camera) noexcept {
  if (camera.view2D) {
    return "2d";
  }
  return camera.orthographic ? "orthographic" : "perspective";
}

/// Puts `camera` in the mode `name` names; false for an unknown name.
bool set_mode(EditorCamera &camera, const char *name) noexcept {
  const bool perspective = std::strcmp(name, "perspective") == 0;
  const bool orthographic = std::strcmp(name, "orthographic") == 0;
  if (perspective || orthographic) {
    set_editor_camera_2d(camera, false);
    return set_editor_camera_orthographic(camera, orthographic);
  }
  const bool to2D = std::strcmp(name, "2d") == 0;
  if (to2D || (std::strcmp(name, "3d") == 0)) {
    set_editor_camera_2d(camera, to2D);
    return true;
  }
  return false;
}

void cmd_scene_view(const char *const *args, int argc, void *) noexcept {
  EditorCamera &camera = editor_session().editorCamera;
  if ((argc > 1) && !set_mode(camera, args[1])) {
    char reason[160] = {};
    std::snprintf(reason, sizeof(reason),
                  "scene_view: '%.32s' is not perspective, orthographic, "
                  "2d or 3d",
                  args[1]);
    core::console_fail(reason);
    return;
  }
  const char *mode = mode_name(camera);
  core::console_print(mode);
  core::console_return_string(mode);
}

} // namespace

bool register_scene_view_command() noexcept {
  return core::console_register(kSceneViewSpec, &cmd_scene_view, nullptr);
}

} // namespace engine::editor
