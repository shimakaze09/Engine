// Verifies the editor's top bar (editor/src/editor_chrome.h) on headless
// ImGui frames: it names the scene and shows neither "Edited" nor a Save
// button while the scene is saved, and both once it has changes, Save
// running the save action (a new scene's Save As dialog); the Play button
// plays and, now reading Stop, stops; and the Preferences button toggles
// the Preferences window.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <cstdio>
#include <memory>
#include <new>
#include <string>

#include "../test_harness.h"
#include "editor_chrome.h"
#include "editor_preferences.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/editor/editor.h"
#include "engine/runtime/world.h"

namespace {

using namespace engine::editor;
using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::NameComponent;
using engine::runtime::World;

engine::tests::TestContext g_tests;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

/// Draws one frame of the top bar and returns the text it rendered.
std::string frame() noexcept {
  ImGui::NewFrame();
  ImGui::LogToBuffer();
  draw_top_bar();
  const std::string text = GImGui->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::Render();
  return text;
}

bool has(const std::string &text, const char *item) noexcept {
  return text.find(item) != std::string::npos;
}

/// Where the bar's item `id` is, found by hovering along the bar's middle
/// line; (-1, -1) when no point hovers it.
ImVec2 find_in_bar(const char *id) noexcept {
  ImGuiWindow *bar = ImGui::FindWindowByName("##MainMenuBar");
  if (bar == nullptr) {
    return ImVec2(-1.0F, -1.0F);
  }
  // BeginMenuBar pushes "##MenuBar" onto the bar window's id stack.
  const ImGuiID target =
      ImGui::GetIDWithSeed(id, nullptr, bar->GetID("##MenuBar"));
  const float y = bar->Pos.y + (bar->Size.y * 0.5F);
  // Half the smallest button: no button can fall between two samples.
  for (float x = bar->Pos.x; x < bar->Pos.x + bar->Size.x; x += 6.0F) {
    ImGui::GetIO().AddMousePosEvent(x, y);
    static_cast<void>(frame());
    if (GImGui->HoveredId == target) {
      return ImVec2(x, y);
    }
  }
  return ImVec2(-1.0F, -1.0F);
}

void click(ImVec2 at) noexcept {
  ImGuiIO &io = ImGui::GetIO();
  io.AddMousePosEvent(at.x, at.y);
  static_cast<void>(frame());
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  static_cast<void>(frame());
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  static_cast<void>(frame());
  io.AddMousePosEvent(-100.0F, -100.0F);
  static_cast<void>(frame());
}

Entity add_named(World &world, const char *name) noexcept {
  const Entity entity = world.create_scene_object();
  if (entity == kInvalidEntity) {
    return kInvalidEntity;
  }
  NameComponent component{};
  std::snprintf(component.name, sizeof(component.name), "%s", name);
  return world.add_name_component(entity, component) ? entity
                                                     : kInvalidEntity;
}

void cancel_pending_dialog() noexcept {
  const engine::core::FileDialogTicket ticket =
      editor_session().document.activeDialog;
  if (ticket != engine::core::kNoFileDialog) {
    static_cast<void>(
        engine::core::platform_answer_scripted_file_dialog(ticket, nullptr));
    scene_document_poll_dialog_result();
  }
}

void check_document_chip(World &world) noexcept {
  check(perform_scene_new(), "a new scene");
  const std::string clean = frame();
  check(!scene_document_is_dirty() &&
            has(clean, scene_document_display_name()) &&
            !has(clean, "Edited"),
        "a saved scene shows its name and no Edited");
  check(find_in_bar("##save_scene").x < 0.0F,
        "a saved scene shows no Save button");

  // An edit outside the command history, as an agent's is, which the
  // document counts as unsaved.
  check(add_named(world, "Lantern") != kInvalidEntity, "an edit");
  editor_session().document.unrecordedEdit = true;
  const std::string dirty = frame();
  check(scene_document_is_dirty() && has(dirty, "Edited"),
        "a scene with changes reads Edited");
  const ImVec2 save = find_in_bar("##save_scene");
  check(save.x >= 0.0F, "a scene with changes shows its Save button");
  click(save);
  check(editor_session().document.activeDialog != engine::core::kNoFileDialog,
        "Save on an untitled scene opens Save As");
  cancel_pending_dialog();
}

void check_play_button(World &world) noexcept {
  check(perform_scene_new() && (add_named(world, "Actor") != kInvalidEntity),
        "a scene to play");
  const ImVec2 play = find_in_bar("##play_stop");
  check(play.x >= 0.0F, "the Play button is in the bar");
  click(play);
  check(editor_session().playState == PlayState::Playing, "Play plays");
  click(play);
  check(editor_session().playState == PlayState::Stopped,
        "the same button, now Stop, stops");
}

void check_preferences_button() noexcept {
  const ImVec2 gear = find_in_bar("##preferences");
  check(gear.x >= 0.0F, "the Preferences button is in the bar");
  const bool before =
      engine::core::cvar_get_bool("editor.show_preferences", false);
  click(gear);
  check(engine::core::cvar_get_bool("editor.show_preferences", false) !=
            before,
        "the Preferences button toggles the window");
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  if (!engine::core::initialize_cvars()) {
    return 96;
  }
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  io.DisplaySize = ImVec2(1280.0F, 720.0F);
  io.DeltaTime = 1.0F / 60.0F;
  io.IniFilename = nullptr;
  io.ConfigInputTrickleEventQueue = false;
  unsigned char *pixels = nullptr;
  int width = 0;
  int height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  register_editor_preferences();
  register_editor_theme();
  paint_editor_theme();
  engine::core::platform_set_scripted_file_dialogs(true);

  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 97;
  }
  editor_set_world(world.get());

  check_document_chip(*world);
  check_play_button(*world);
  check_preferences_button();

  editor_set_world(nullptr);
  ImGui::DestroyContext();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_chrome");
}
