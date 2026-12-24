// Verifies the editor's top bar (editor/src/editor_chrome.h) on headless
// ImGui frames: it names the open project, and not the scene, whether the
// scene is saved or has changes, with no Save button and no Preferences
// button (both on the menus); the Play button plays and, now reading
// Stop, stops. The status bar (#747) shows nothing on the left while the
// Log holds no warning, then the latest warning or error, cut to fit,
// which opens and focuses the Log when clicked; it reads the play state;
// and it names what the editor imports by itself and how many follow, or
// how many wait while the scene plays (#1637), and what it imports again, once
// that is worth telling (#150). As the window's title bar,
// the top bar moves the window from its empty stretches and the project's
// name and from none of its menus or buttons. A scene that could not be
// saved and a long project name keep to the room at its right end.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <cstdint>
#include <cstdio>
#include <ctime>
#include <initializer_list>
#include <memory>
#include <new>
#include <string>
#include <utility>

#include "../cook_fixture.h"
#include "../environment.h"
#include "../test_harness.h"
#include "editor_asset_index.h"
#include "editor_chrome.h"
#include "editor_console_capture.h"
#include "editor_preferences.h"
#include "editor_project_fixture.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "editor_window_frame.h"
#include "engine/content/asset_sidecar.h"
#include "engine/core/cvar.h"
#include "engine/core/local_time.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/editor/editor.h"
#include "engine/runtime/world.h"
#include "platform_file_dialogs_test_hooks.h"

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
  check((play.x >= 0.0F) &&
            (caption_hit(play) == engine::core::WindowHit::Client),
        "the play button takes the mouse");
  // The project's name sits just left of the window's controls.
  const float right = bar->Pos.x + bar->Size.x - window_controls_width() -
                      editor_px(10.0F) - editor_px(12.0F);
  check(caption_hit(ImVec2(right, y)) == engine::core::WindowHit::Caption,
        "the project's name moves the window");
}

void check_project_chip(World &world) noexcept {
  std::snprintf(editor_session().projectName,
                sizeof(editor_session().projectName), "%s", "Lighthouse");
  check(perform_scene_new(), "a new scene");
  const std::string clean = frame();
  check(has(clean, "Lighthouse") &&
            !has(clean, scene_document_display_name()) && !has(clean, "Edited"),
        "the bar names the project, not the scene");

  // An edit outside the command history, as an agent's is, which the
  // document counts as unsaved.
  check(add_named(world, "Lantern") != kInvalidEntity, "an edit");
  editor_session().document.unrecordedEdit = true;
  const std::string dirty = frame();
  check(scene_document_is_dirty() && has(dirty, "Lighthouse") &&
            !has(dirty, "Edited"),
        "a scene with changes leaves the bar naming the project");
  check(find_in_bar("##save_scene").x < 0.0F, "the bar holds no Save button");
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

void check_no_preferences_button() noexcept {
  check(find_in_bar("##preferences").x < 0.0F,
        "the bar holds no Preferences button");
}

/// A window too narrow for the longest project name beside "Not saved" with
/// either frame: under the system's, a Mac's default, the bar has the room
/// that the window's own controls take from it otherwise.
constexpr float kNarrowWindow = 1000.0F;

/// A refused save names the scene's whole path in its reason; written out,
/// it ran over the bar's menus and buttons. The bar says it in two words.
void check_status_group_room() noexcept {
  float &windowWidth = ImGui::GetIO().DisplaySize.x;
  const float usualWidth = std::exchange(windowWidth, kNarrowWindow);
  EditorSession &session = editor_session();
  std::snprintf(session.document.lastSaveError,
                sizeof(session.document.lastSaveError), "%s",
                "C:/games/lighthouse/assets/scenes/harbour_at_night.scene "
                "changed on disk since it was opened; Overwrite, Reload or "
                "Save As");
  const std::string name(sizeof(session.projectName) - 1U, 'M');
  std::snprintf(session.projectName, sizeof(session.projectName), "%s",
                name.c_str());
  const std::string text = frame();
  check(has(text, "Not saved") && !has(text, "changed on disk"),
        "a scene that could not be saved is marked, its reason left to the "
        "tooltip");
  check(has(text, "MMM...") && !has(text, name.c_str()),
        "a project name with no room for all of it is cut");
  check(find_in_bar("##play_stop").x >= 0.0F,
        "the Play button is still in the clear");
  session.document.lastSaveError[0] = '\0';
  session.projectName[0] = '\0';
  check(!has(frame(), "Not saved"), "a saved scene has no mark");
  windowWidth = usualWidth;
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

  engine::core::log_message(engine::core::LogLevel::Error, "test",
                            "Script stopped\nstack traceback: main.lua:4");
  const std::string first = status_frame();
  check(has(first, "Script stopped") && !has(first, "traceback"),
        "of a message with several lines the bar shows the first");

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

/// How wide `drawn`, the texts of one frame of the bar, is side by side.
float width_of(const std::string &drawn) noexcept {
  ImGui::NewFrame();
  const float width = ImGui::CalcTextSize(drawn.c_str()).x;
  ImGui::Render();
  return width;
}

/// The same two once they were cooked, by what lies beside them. Whether
/// either changed only the packer can tell.
void check_update_progress(EditorSession &session) noexcept {
  constexpr std::uint64_t kHalfSecondNs = 500000000ULL;
  for (const char *base : {"assets/props/crate", "assets/props/lamp"}) {
    engine::content::AssetSidecar sidecar{};
    const std::string name = std::string(base).substr(13U) + ".mesh";
    const bool cooked =
        (engine::content::read_asset_sidecar(
             (std::string(base) + ".gltf").c_str(), &sidecar) ==
         engine::content::SidecarReadResult::Ok) &&
        engine::tests::write_file(std::string(base) + ".mesh", "mesh") &&
        engine::tests::write_file(
            std::string(base) + ".mesh.cookstamp",
            engine::tests::asset_stamp_text(sidecar.guid, {name.c_str()})
                .c_str());
    check(cooked, "a model could be cooked");
  }
  check(rebuild_asset_index(), "the project is listed again");
  session.playState = PlayState::Playing;
  session.imports.update(session.reimport, false, kHalfSecondNs);
  session.imports.update(session.reimport, false, 2U * kHalfSecondNs - 1U);
  check((session.imports.status().left == 2U) &&
            !has(status_frame(), "after Stop"),
        "two that were imported before are looked at without a word");
  session.imports.update(session.reimport, false, 2U * kHalfSecondNs);
  check(has(status_frame(), "2 to update after Stop"),
        "unless that takes more than a moment");
  session.playState = PlayState::Stopped;
  session.imports.update(session.reimport, true, 3U * kHalfSecondNs);
  check(has(status_frame(), "Updating crate.gltf and 1 more"),
        "and then as what it is");
  session.imports.reset();
  session.reimport.finish(0U);
}

/// Two models new to a project. The imports are asked for and the queue that
/// runs them is not advanced, so no packer is started.
void check_import_progress() noexcept {
  using engine::tests::set_environment;
  using engine::tests::write_asset;
  engine::tests::ScratchProject project("editor_chrome_project");
  if (!project.ready() || !engine::tests::write_file("packer", "") ||
      !write_asset("assets/props/crate.gltf", '1') ||
      !write_asset("assets/props/lamp.gltf", '2') ||
      !set_environment("ENGINE_ASSET_PACKER", "packer") ||
      !rebuild_asset_index()) {
    check(false, "a project with two new models could be written");
    return;
  }
  EditorSession &session = editor_session();
  session.playState = PlayState::Playing;
  session.imports.update(session.reimport, false);
  check(has(status_frame(), "2 to import after Stop"),
        "during play the bar counts the imports that wait for Stop");
  session.playState = PlayState::Stopped;
  session.imports.update(session.reimport, true);
  check(has(status_frame(), "Importing crate.gltf and 1 more"),
        "after it, it names the one running and counts the others");
  engine::core::log_message(engine::core::LogLevel::Warning, "test",
                            std::string(200U, 'W').c_str());
  const std::string crowded = status_frame();
  check(has(crowded, "WWW...") && has(crowded, "Importing crate.gltf") &&
            (width_of(crowded) < ImGui::GetIO().DisplaySize.x),
        "a long warning is cut short of it");
  console_capture_clear();
  session.imports.reset();
  session.reimport.finish(0U);
  check(!has(status_frame(), "mport"),
        "with nothing to import the bar says nothing of it");
  check_update_progress(session);
  asset_index_reset();
  static_cast<void>(set_environment("ENGINE_ASSET_PACKER", ""));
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

  check_project_chip(*world);
  check_play_button(*world);
  check_no_preferences_button();
  check_caption();
  check_status_group_room();
  check_status_bar();
  check_saved_time();

  editor_set_world(nullptr);
  check_import_progress();
  ImGui::DestroyContext();
  console_capture_shutdown();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_chrome");
}
