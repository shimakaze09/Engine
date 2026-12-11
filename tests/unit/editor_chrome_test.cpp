// Verifies the editor's top bar (editor/src/editor_chrome.h) on headless
// ImGui frames: it names the scene and shows neither "Edited" nor a Save
// button while the scene is saved, and both once it has changes, Save
// running the save action (a new scene's Save As dialog); the Play button
// plays and, now reading Stop, stops; and the Preferences button toggles
// the Preferences window. The status bar (#747) shows nothing on the left
// while the Log holds no warning, then the latest warning or error, cut
// to fit, which opens and focuses the Log when clicked; and it reads the
// play state. As the window's title bar, the top bar moves the window
// from its empty stretches and from none of its menus or buttons.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <cstdio>
#include <ctime>
#include <memory>
#include <new>
#include <string>

#include "../test_harness.h"
#include "editor_chrome.h"
#include "editor_console_capture.h"
#include "editor_preferences.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "editor_window_frame.h"
#include "engine/core/cvar.h"
#include "engine/core/local_time.h"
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

/// What a press at the screen point `at` does with the bar as the
/// window's title bar.
engine::core::WindowHit caption_hit(ImVec2 at) noexcept {
  const ImVec2 origin = ImGui::GetMainViewport()->Pos;
  const engine::core::WindowHitArea area{1280.0F, 720.0F, 0.0F, true};
  return engine::core::classify_window_hit(at.x - origin.x, at.y - origin.y,
                                           area, caption_layout());
}

void check_caption() noexcept {
  static_cast<void>(frame());
  ImGuiWindow *bar = ImGui::FindWindowByName("##MainMenuBar");
  if (bar == nullptr) {
    check(false, "the top bar is drawn");
    return;
  }
  const engine::core::WindowFrameLayout &layout = caption_layout();
  check((layout.caption.width == bar->Size.x) &&
            (layout.caption.height == bar->Size.y),
        "the caption is the whole bar");
  const float y = bar->Pos.y + (bar->Size.y * 0.5F);
  bool menusTake = false;
  bool gapMoves = false;
  for (float x = bar->Pos.x + 40.0F; x < bar->Pos.x + 400.0F; x += 4.0F) {
    const engine::core::WindowHit hit = caption_hit(ImVec2(x, y));
    menusTake = menusTake || (hit == engine::core::WindowHit::Client);
    gapMoves = gapMoves || (menusTake && hit == engine::core::WindowHit::Caption);
  }
  check(menusTake && gapMoves,
        "the menus take the mouse and the stretch after them moves the window");
  const ImVec2 play = find_in_bar("##play_stop");
  const ImVec2 preferences = find_in_bar("##preferences");
  check((play.x >= 0.0F) &&
            (caption_hit(play) == engine::core::WindowHit::Client),
        "the play button takes the mouse");
  check((preferences.x >= 0.0F) &&
            (caption_hit(preferences) == engine::core::WindowHit::Client),
        "Preferences takes the mouse");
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

/// Draws one frame of the status bar and returns the text it rendered.
std::string status_frame() noexcept {
  ImGui::NewFrame();
  ImGui::LogToBuffer();
  draw_status_bar();
  const std::string text = GImGui->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::Render();
  return text;
}

/// Where the status bar's item `id` is, found by hovering along its middle
/// line; (-1, -1) when no point hovers it.
ImVec2 find_in_status(const char *id) noexcept {
  ImGuiWindow *bar = ImGui::FindWindowByName("##StatusBar");
  if (bar == nullptr) {
    return ImVec2(-1.0F, -1.0F);
  }
  const ImGuiID target = bar->GetID(id);
  const float y = bar->Pos.y + (bar->Size.y * 0.5F);
  for (float x = bar->Pos.x; x < bar->Pos.x + bar->Size.x; x += 6.0F) {
    ImGui::GetIO().AddMousePosEvent(x, y);
    static_cast<void>(status_frame());
    if (GImGui->HoveredId == target) {
      return ImVec2(x, y);
    }
  }
  return ImVec2(-1.0F, -1.0F);
}

void check_status_bar() noexcept {
  console_capture_clear();
  const std::string empty = status_frame();
  check(has(empty, "Edit") && (find_in_status("##last_problem").x < 0.0F),
        "with no warning the status bar shows only the play state");

  engine::core::log_message(engine::core::LogLevel::Info, "test",
                            "Nothing to see");
  check(find_in_status("##last_problem").x < 0.0F,
        "an Info line is not shown");
  engine::core::log_message(engine::core::LogLevel::Warning, "test",
                            "Disk nearly full");
  check(has(status_frame(), "Disk nearly full"),
        "the latest warning is shown");
  engine::core::log_message(engine::core::LogLevel::Error, "test",
                            "Shader failed to compile");
  engine::core::log_message(engine::core::LogLevel::Info, "test",
                            "A later Info line");
  const std::string error = status_frame();
  check(has(error, "Shader failed to compile") &&
            !has(error, "Disk nearly full"),
        "a newer error replaces it, and Info after it does not");

  static_cast<void>(engine::core::cvar_set_bool("editor.show_log", false));
  editor_session().console.focusRequested = false;
  const ImVec2 problem = find_in_status("##last_problem");
  check(problem.x >= 0.0F, "the message is clickable");
  ImGuiIO &io = ImGui::GetIO();
  io.AddMousePosEvent(problem.x, problem.y);
  static_cast<void>(status_frame());
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  static_cast<void>(status_frame());
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  static_cast<void>(status_frame());
  io.AddMousePosEvent(-100.0F, -100.0F);
  check(engine::core::cvar_get_bool("editor.show_log", false) &&
            editor_session().console.focusRequested,
        "clicking the message opens and focuses the Log");

  editor_session().playState = PlayState::Paused;
  check(has(status_frame(), "Paused"), "the bar reads Paused");
  editor_session().playState = PlayState::Stopped;
  console_capture_clear();
}

/// Once the scene has been saved the bar names the time on the local
/// clock, to the minute.
void check_saved_time() noexcept {
  editor_session().document.savedAt = 0;
  check(!has(status_frame(), "Saved"), "an unsaved scene shows no time");
  constexpr std::time_t kSavedAt = 1765454700;
  const std::tm local = engine::core::local_time(kSavedAt);
  char expected[32] = {};
  std::snprintf(expected, sizeof(expected), "Saved %02d:%02d", local.tm_hour,
                local.tm_min);
  editor_session().document.savedAt = kSavedAt;
  check(has(status_frame(), expected), "a saved scene shows its time");
  editor_session().document.savedAt = 0;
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
  static_cast<void>(engine::core::cvar_register_bool(
      "editor.show_log", true, "Toggle the editor Log panel"));
  console_capture_initialize();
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
  check_caption();
  check_status_bar();
  check_saved_time();

  editor_set_world(nullptr);
  ImGui::DestroyContext();
  console_capture_shutdown();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_chrome");
}
