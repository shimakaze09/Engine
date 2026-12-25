// Verifies what a command does while a field is being typed in (#1682: a
// height typed and "saved" with Ctrl+S reached neither the scene nor its
// file, and the editor said nothing). The Entities panel and the Inspector
// are drawn headless behind the production dispatcher, as the editor draws
// them. A command the field has no use for ends the edit first and acts once
// the field has handed over what was typed: Save writes a number, a name and
// a renamed row, New Scene and closing the window ask about it, and Play
// starts with it. The field keeps the characters and every key it edits
// with, so undo, copy and a bare letter stay in it, and nothing typed there
// deletes or duplicates an entity; a popup's field keeps them all. Closing
// waits for no more than that: a field that takes the keyboard back, a
// popup's search and the hub's fields hold no window open.

#include "editor_project_fixture.h"
#include "editor_scene_document_fixture.h"
#include "editor_ui_fixture.h"

#include <cstdio>
#include <initializer_list>
#include <memory>
#include <new>
#include <string>

#include "../test_harness.h"
#include "editor_entity_rename.h"
#include "editor_menu_keys.h"
#include "editor_panels_entities.h"
#include "editor_panels_inspector.h"
#include "editor_play_mode.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "editor_shortcuts.h"
#include "engine/core/platform.h"
#include "engine/core/platform_event.h"
#include "engine/core/platform_window_frame.h"
#include "engine/engine_config.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"
#include "engine_config_storage.h"

namespace {

using namespace engine::editor;
using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::NameComponent;
using engine::runtime::Transform;
using engine::runtime::World;
using engine::tests::EditorUi;
using engine::tests::inspector_item;
using engine::tests::inspector_number;

engine::tests::TestContext g_tests;

constexpr float kTreeWidth = 260.0F;
constexpr float kInspectorWidth = 420.0F;
constexpr float kHeight = 700.0F;
constexpr const char *kScene = "assets/typed.scene";

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

/// The two panels, which is all of the editor's frame but its dispatcher.
void draw_panels() noexcept {
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(kTreeWidth, kHeight));
  draw_entities_panel();
  ImGui::SetNextWindowPos(ImVec2(kTreeWidth, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(kInspectorWidth, kHeight));
  draw_inspector_panel();
  update_menu_keys();
}

/// What the editor does in a frame that a key press reaches: the
/// dispatcher, then the panels.
void draw_editor() noexcept {
  dispatch_editor_shortcuts();
  draw_panels();
}

/// The editor beside a field that takes the keyboard back every frame.
void draw_editor_and_clinging_field() noexcept {
  draw_editor();
  static char text[16] = {};
  ImGui::Begin("Clinging");
  ImGui::SetKeyboardFocusHere();
  ImGui::InputText("##text", text, sizeof(text));
  ImGui::End();
}

/// Draws `count` frames with nothing pressed.
void draw_frames(EditorUi &ui, int count) {
  for (int i = 0; i < count; ++i) {
    static_cast<void>(ui.frame(&draw_editor));
  }
}

/// Presses and releases `chord`, a frame each.
void press(EditorUi &ui, ImGuiKeyChord chord) {
  static_cast<void>(ui.press(static_cast<ImGuiKey>(chord & ~ImGuiMod_Mask_),
                             &draw_editor, chord & ImGuiMod_Mask_));
}

ImGuiID height_field() noexcept {
  return inspector_number("Transform", "position", 1);
}

/// Clicks the Inspector's item `id`; false when it has none.
bool click_item(EditorUi &ui, ImGuiID id) {
  const ImRect panel(kTreeWidth, 0.0F, kTreeWidth + kInspectorWidth, kHeight);
  const ImVec2 at = ui.find(panel, id, &draw_editor);
  if (at.x < 0.0F) {
    return false;
  }
  static_cast<void>(ui.click(at, &draw_editor));
  draw_frames(ui, 2);
  return true;
}

/// Types `text` over the value of the Inspector's field `id` and leaves it
/// at that, the keyboard still in the field; false when the field did not
/// take it.
bool type_over(EditorUi &ui, ImGuiID id, const char *text) {
  if (!click_item(ui, id)) {
    return false;
  }
  press(ui, ImGuiMod_Ctrl | ImGuiKey_A);
  static_cast<void>(ui.type(text, &draw_editor));
  return ImGui::GetActiveID() == id;
}

float height_of(const World &world, Entity entity) noexcept {
  Transform transform{};
  return world.get_transform(entity, &transform) ? transform.position.y : -1.0F;
}

/// The height the scene's file has for the entity named `name`; -1 when it
/// has none of that name.
float saved_height(const char *name) noexcept {
  const std::unique_ptr<World> file(new (std::nothrow) World());
  if ((file == nullptr) || !engine::runtime::load_scene(*file, kScene)) {
    return -1.0F;
  }
  const Entity entity = file->find_entity_by_name(name);
  return (entity != kInvalidEntity) ? height_of(*file, entity) : -1.0F;
}

/// Opens a new scene holding "Crate" at height 1, selected and saved, with
/// nothing to undo.
Entity open_saved_scene(EditorUi &ui, World &world) {
  check(perform_scene_new(), "a new scene");
  const Entity crate = world.create_scene_object();
  Transform transform{};
  transform.position.y = 1.0F;
  NameComponent name{};
  std::snprintf(name.name, sizeof(name.name), "Crate");
  check(world.add_transform(crate, transform) &&
            world.add_name_component(crate, name) &&
            perform_scene_save_as(kScene) && !scene_document_is_dirty(),
        "a saved scene of one entity");
  select_entity(crate, false);
  static_cast<void>(ui.point(ImVec2(-100.0F, -100.0F), &draw_editor));
  draw_frames(ui, 2);
  return crate;
}

void check_save(EditorUi &ui, World &world) {
  const Entity crate = open_saved_scene(ui, world);
  check(type_over(ui, height_field(), "77") && !scene_document_is_dirty(),
        "a height is being typed, which is no edit yet");
  press(ui, ImGuiMod_Ctrl | ImGuiKey_S);
  check(saved_height("Crate") == 77.0F, "Ctrl+S writes the height being typed");
  check((height_of(world, crate) == 77.0F) && !scene_document_is_dirty(),
        "the scene has it too, with nothing left to save");
  CommandHistory &history = editor_session().commandHistory;
  check(history.can_undo() && history.undo() && !history.can_undo() &&
            (height_of(world, crate) == 1.0F),
        "as one undo step");

  static_cast<void>(open_saved_scene(ui, world));
  check(type_over(ui, inspector_item({"##Name"}), "Barrel"),
        "a name is being typed");
  press(ui, ImGuiMod_Ctrl | ImGuiKey_S);
  check(saved_height("Barrel") == 1.0F, "Ctrl+S writes the name being typed");

  static_cast<void>(open_saved_scene(ui, world));
  check(run_editor_action(EditorAction::Rename), "a row's rename starts");
  draw_frames(ui, 3);
  static_cast<void>(ui.type("Chest", &draw_editor));
  press(ui, ImGuiMod_Ctrl | ImGuiKey_S);
  check(saved_height("Chest") == 1.0F, "Ctrl+S writes the row being renamed");
}

bool start_platform() noexcept {
  engine::core::PlatformConfig window{};
  window.headless = true;
  return engine::core::initialize_platform(window);
}

/// Closes the window as its close button does, and runs what follows for a
/// few frames as the runtime's input stage and `draw`, the editor's frame,
/// do. True when that ended the platform's run, which it starts again.
bool close_window(EditorUi &ui, void (*draw)() noexcept = &draw_editor) {
  editor_session().initialized = true;
  check(
      engine::core::platform_window_command(engine::core::WindowCommand::Close),
      "the window is asked to close");
  for (int i = 0; i < 4; ++i) {
    engine::core::PlatformEvent event{};
    while (engine::core::platform_poll_event(&event)) {
      if ((event.kind == engine::core::PlatformEventKind::Quit) &&
          editor_handle_quit_request()) {
        engine::core::request_platform_quit();
      }
    }
    static_cast<void>(ui.frame(draw));
  }
  editor_session().initialized = false;
  if (engine::core::is_platform_running()) {
    return false;
  }
  engine::core::shutdown_platform();
  check(start_platform(), "the next run starts");
  return true;
}

/// The unsaved-changes prompt asks about what was being typed when the
/// scene is left.
void check_leaving_the_scene(EditorUi &ui, World &world) {
  Entity crate = open_saved_scene(ui, world);
  check(type_over(ui, height_field(), "5"), "a height is being typed");
  press(ui, ImGuiMod_Ctrl | ImGuiKey_N);
  check(scene_document_prompt_open() && world.is_alive(crate) &&
            (height_of(world, crate) == 5.0F),
        "Ctrl+N asks about the height being typed before it leaves the scene");
  scene_document_prompt_choose_cancel();

  crate = open_saved_scene(ui, world);
  check(type_over(ui, height_field(), "6"), "a height is being typed");
  check(!close_window(ui) && scene_document_prompt_open() &&
            (height_of(world, crate) == 6.0F),
        "closing the window asks about it too");
  scene_document_prompt_choose_cancel();
}

/// No field holds the window open.
void check_closing(EditorUi &ui, World &world) {
  static_cast<void>(open_saved_scene(ui, world));
  check(click_item(ui, height_field()) && ImGui::GetIO().WantTextInput,
        "a field has the keyboard");
  check(close_window(ui) && !scene_document_prompt_open(),
        "with nothing typed the window closes without a question");

  for (int i = 0; i < 3; ++i) {
    static_cast<void>(ui.frame(&draw_editor_and_clinging_field));
  }
  check(ImGui::GetIO().WantTextInput, "a field takes the keyboard");
  check(close_window(ui, &draw_editor_and_clinging_field),
        "the window closes though the field takes it back each frame");
  draw_frames(ui, 2);

  check(click_item(ui, inspector_item({"Add Component"})) &&
            ImGui::GetIO().WantTextInput,
        "Add Component opens with the keyboard in its search");
  check(close_window(ui), "the window closes over it");
  press(ui, ImGuiKey_Escape);

  // The hub draws fields too, and no dispatcher.
  check(type_over(ui, height_field(), "4"), "a height is being typed");
  engine::active_config_storage().assetRoot = "";
  check(close_window(ui, &draw_panels),
        "without a project the window closes at once");
  engine::active_config_storage().assetRoot = "assets";
}

void check_play(EditorUi &ui, World &world) {
  static_cast<void>(open_saved_scene(ui, world));
  // Play and Stop each load the World again, so the entity is a new one.
  const auto height = [&world]() {
    const Entity crate = world.find_entity_by_name("Crate");
    return (crate != kInvalidEntity) ? height_of(world, crate) : -1.0F;
  };
  check(type_over(ui, height_field(), "8"), "a height is being typed");
  press(ui, ImGuiMod_Ctrl | ImGuiKey_P);
  check((editor_session().playState == PlayState::Playing) &&
            (height() == 8.0F),
        "Ctrl+P plays with the height being typed");
  stop_play_mode();
  finish_play_stop();
  check((editor_session().playState == PlayState::Stopped) &&
            (height() == 8.0F),
        "and Stop goes back to it");
}

/// Pause has nothing to do while no game runs. Its chord still ends the
/// edit, as a click on its greyed menu row does.
void check_command_that_cannot_run(EditorUi &ui, World &world) {
  const Entity crate = open_saved_scene(ui, world);
  check(type_over(ui, height_field(), "7"), "a height is being typed");
  press(ui, ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_P);
  check(!ImGui::GetIO().WantTextInput && (height_of(world, crate) == 7.0F) &&
            (editor_session().playState == PlayState::Stopped),
        "a command that cannot run ends the edit and does nothing else");
}

/// One chord that is the field's, or no command's while a field is typed in.
struct FieldKey final {
  const char *name;
  ImGuiKeyChord chord;
};

constexpr FieldKey kFieldKeys[] = {
    // Characters: a bare letter, a capital, and AltGr, which is Ctrl+Alt on
    // some keyboards.
    {"R", ImGuiKey_R},
    {"Shift+S", ImGuiMod_Shift | ImGuiKey_S},
    {"Ctrl+Alt+P", ImGuiMod_Ctrl | ImGuiMod_Alt | ImGuiKey_P},
    // What the field edits its text with.
    {"Ctrl+Z", ImGuiMod_Ctrl | ImGuiKey_Z},
    {"Ctrl+Y", ImGuiMod_Ctrl | ImGuiKey_Y},
    {"Ctrl+Shift+Z", ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z},
    {"Ctrl+A", ImGuiMod_Ctrl | ImGuiKey_A},
    {"Ctrl+C", ImGuiMod_Ctrl | ImGuiKey_C},
    {"Ctrl+V", ImGuiMod_Ctrl | ImGuiKey_V},
    {"Delete", ImGuiKey_Delete},
    {"Ctrl+Backspace", ImGuiMod_Ctrl | ImGuiKey_Backspace},
    // The entity edits, which do nothing until the author leaves the field.
    {"Ctrl+D", ImGuiMod_Ctrl | ImGuiKey_D},
    {"Ctrl+Shift+V", ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_V},
    {"Ctrl+Shift+N", ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_N},
    {"F2", ImGuiKey_F2},
};

/// The scene has one edit to undo, and the Entities panel is where the
/// entity edits act.
void check_keys_the_field_keeps(EditorUi &ui, World &world) {
  const Entity crate = open_saved_scene(ui, world);
  check(run_editor_action(EditorAction::Duplicate) &&
            (world.alive_entity_count() == 2U),
        "an edit to undo");
  select_entity(crate, false);
  editor_session().gizmoOp = ImGuizmo::TRANSLATE;
  check(type_over(ui, height_field(), "77"), "a height is being typed");
  for (const FieldKey &key : kFieldKeys) {
    editor_session().lastFocusedPanel = EditorPanel::Entities;
    press(ui, key.chord);
    char what[96] = {};
    std::snprintf(what, sizeof(what), "%s stays in the field", key.name);
    check(ImGui::GetActiveID() == height_field(), what);
    std::snprintf(what, sizeof(what), "%s leaves the scene alone", key.name);
    check((world.alive_entity_count() == 2U) &&
              (height_of(world, crate) == 1.0F) &&
              (editor_session().gizmoOp == ImGuizmo::TRANSLATE) &&
              (editor_session().playState == PlayState::Stopped) &&
              !entity_rename_active_for(crate),
          what);
  }
  press(ui, ImGuiMod_Ctrl | ImGuiKey_A);
  static_cast<void>(ui.type("9", &draw_editor));
  press(ui, ImGuiKey_Enter);
  check(height_of(world, crate) == 9.0F, "and the field still takes a value");
}

/// Save on another chord: on one of the field's own, or on a letter, it does
/// not act while typing, and on a function key, which types nothing, it does.
/// Ctrl+Alt is AltGr on some keyboards, which types; on a Mac, whose Cmd ImGui
/// takes for Ctrl, it types nothing.
void check_rebound_save(EditorUi &ui, World &world) {
  static_cast<void>(open_saved_scene(ui, world));
  check(type_over(ui, height_field(), "77"), "a height is being typed");
  for (const ImGuiKeyChord chord :
       {static_cast<ImGuiKeyChord>(ImGuiMod_Ctrl | ImGuiKey_A),
        static_cast<ImGuiKeyChord>(ImGuiMod_Ctrl | ImGuiKey_LeftArrow),
        static_cast<ImGuiKeyChord>(ImGuiKey_K)}) {
    check(rebind_editor_action(EditorAction::SaveScene, chord, nullptr),
          "Save has another chord");
    press(ui, chord);
    check((ImGui::GetActiveID() == height_field()) &&
              (saved_height("Crate") == 1.0F),
          "a chord the field uses stays the field's");
  }
  check(rebind_editor_action(EditorAction::SaveScene, ImGuiKey_F7, nullptr),
        "Save is on F7");
  press(ui, ImGuiKey_F7);
  check(saved_height("Crate") == 77.0F, "F7 saves the height being typed");

  check(rebind_editor_action(EditorAction::SaveScene,
                             ImGuiMod_Ctrl | ImGuiMod_Alt | ImGuiKey_K,
                             nullptr) &&
            type_over(ui, height_field(), "78"),
        "Save is on Ctrl+Alt+K, and a height is being typed");
  press(ui, ImGuiMod_Ctrl | ImGuiMod_Alt | ImGuiKey_K);
  check((ImGui::GetActiveID() == height_field()) &&
            (saved_height("Crate") == 77.0F),
        "Ctrl+Alt+K stays the field's");
  ImGui::GetIO().ConfigMacOSXBehaviors = true;
  press(ui, ImGuiMod_Super | ImGuiMod_Alt | ImGuiKey_K);
  ImGui::GetIO().ConfigMacOSXBehaviors = false;
  check(saved_height("Crate") == 78.0F, "Cmd+Option+K saves on a Mac");
  reset_editor_shortcuts();
}

/// A popup takes every key while it is open, the ones its field has no use
/// for as well.
void check_popup(EditorUi &ui, World &world) {
  const Entity crate = open_saved_scene(ui, world);
  check(type_over(ui, height_field(), "3"), "a height is typed");
  press(ui, ImGuiKey_Enter);
  check(click_item(ui, inspector_item({"Add Component"})) &&
            !GImGui->OpenPopupStack.empty() && ImGui::GetIO().WantTextInput,
        "Add Component opens with the keyboard in its search");
  press(ui, ImGuiMod_Ctrl | ImGuiKey_S);
  check((saved_height("Crate") == 1.0F) && !GImGui->OpenPopupStack.empty() &&
            ImGui::GetIO().WantTextInput,
        "Ctrl+S does not act behind an open popup, which keeps the keyboard");
  press(ui, ImGuiKey_Escape);
  press(ui, ImGuiMod_Ctrl | ImGuiKey_S);
  check((saved_height("Crate") == 3.0F) && (height_of(world, crate) == 3.0F),
        "and acts again once it is closed");
}

/// Keeps what the suite copies out of the system's clipboard.
void keep_clipboard_apart() noexcept {
  ImGuiPlatformIO &platform = ImGui::GetPlatformIO();
  platform.Platform_SetClipboardTextFn = [](ImGuiContext *, const char *) {};
  platform.Platform_GetClipboardTextFn = [](ImGuiContext *) -> const char * {
    return "";
  };
}

} // namespace

int main() {
  engine::tests::ScratchProject project("engine_typed_commands_test_wd");
  engine::tests::RecentScenesGuard recentGuard;
  if (!project.ready() || !recentGuard.arm("editor_typed_commands_user") ||
      !start_platform()) {
    return 2;
  }
  engine::active_config_storage().assetRoot = "assets";
  {
    EditorUi ui(kTreeWidth + kInspectorWidth, kHeight);
    // As the editor has it: a click on a number types into it.
    ImGui::GetIO().ConfigDragClickToInputText = true;
    keep_clipboard_apart();
    check_save(ui, project.world());
    check_leaving_the_scene(ui, project.world());
    check_play(ui, project.world());
    check_command_that_cannot_run(ui, project.world());
    check_keys_the_field_keeps(ui, project.world());
    check_rebound_save(ui, project.world());
    check_popup(ui, project.world());
    check_closing(ui, project.world());
  }
  engine::active_config_storage() = engine::EngineConfig{};
  engine::core::shutdown_platform();
  check(recentGuard.disarm(), "the real recent-scenes lists are untouched");
  return g_tests.finish("editor_typed_commands");
}
