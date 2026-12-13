// Verifies the scene_view console command
// (editor/src/editor_scene_view_commands.h) through the console, as an
// agent's tool call reaches it: with no mode it reports the Scene view's
// mode; perspective and orthographic set a 3D view's projection, ending a
// 2D view first; 2d starts a 2D view and 3d ends it, restoring the 3D
// view; the view.toggle_projection and view.toggle_2d actions change the
// same state, the first refused in 2D; and an unknown mode is refused,
// naming the four, with the view unchanged.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"

#include <cstring>

#include "../test_harness.h"
#include "editor_action_commands.h"
#include "editor_scene_view_commands.h"
#include "editor_session.h"
#include "engine/core/console.h"
#include "engine/core/logging.h"
#include "engine/editor/editor_camera.h"

namespace {

namespace ed = engine::editor;
using engine::core::ConsoleResult;
using engine::core::ConsoleValueType;

engine::tests::TestContext g_tests;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

ConsoleResult run(const char *line) noexcept {
  ConsoleResult result{};
  static_cast<void>(engine::core::console_execute(line, &result));
  return result;
}

/// Whether `result` succeeded with the string `mode`.
bool reports(const ConsoleResult &result, const char *mode) noexcept {
  return result.ok && (result.type == ConsoleValueType::String) &&
         (std::strcmp(result.text, mode) == 0);
}

void check_modes() noexcept {
  ed::EditorCamera &camera = ed::editor_session().editorCamera;
  camera = ed::EditorCamera{};
  camera.yaw = 0.5F;
  camera.pitch = 0.2F;
  check(reports(run("scene_view"), "perspective"),
        "a fresh view reports perspective");
  check(reports(run("scene_view orthographic"), "orthographic") &&
            camera.orthographic && !camera.view2D,
        "orthographic sets a 3D view's projection");
  check(reports(run("scene_view 2d"), "2d") && camera.view2D &&
            (camera.yaw == 0.0F),
        "2d starts a 2D view");
  check(reports(run("scene_view 3d"), "orthographic") && !camera.view2D &&
            (camera.yaw == 0.5F) && (camera.pitch == 0.2F),
        "3d ends it, restoring the orthographic 3D view");
  check(reports(run("scene_view 2d"), "2d") &&
            reports(run("scene_view perspective"), "perspective") &&
            !camera.view2D && !camera.orthographic && (camera.yaw == 0.5F),
        "perspective from 2D ends the 2D view and sets perspective");
  const ConsoleResult unknown = run("scene_view isometric");
  check(unknown.ran && !unknown.ok &&
            (std::strstr(unknown.error, "perspective, orthographic") !=
             nullptr) &&
            !camera.orthographic && !camera.view2D,
        "an unknown mode is refused, naming the modes, the view unchanged");
}

void check_actions() noexcept {
  ed::EditorCamera &camera = ed::editor_session().editorCamera;
  camera = ed::EditorCamera{};
  check(run("action view.toggle_projection").ok && camera.orthographic,
        "view.toggle_projection turns the view orthographic");
  check(run("action view.toggle_2d").ok && camera.view2D,
        "view.toggle_2d starts a 2D view");
  const ConsoleResult refused = run("action view.toggle_projection");
  check(refused.ran && !refused.ok && camera.orthographic,
        "the projection cannot be toggled in 2D");
  check(run("action view.toggle_2d").ok && !camera.view2D &&
            reports(run("scene_view"), "orthographic"),
        "view.toggle_2d ends it, back to the orthographic 3D view");
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  if (!engine::core::initialize_console()) {
    return 1;
  }
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  check(ed::register_scene_view_command(), "the command registers");
  check(!ed::register_scene_view_command(),
        "a second registration is refused");
  check(ed::register_action_commands(), "the action commands register");
  check_modes();
  check_actions();
  ImGui::DestroyContext();
  engine::core::shutdown_console();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_scene_view_commands");
}
