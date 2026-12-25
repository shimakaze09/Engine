// Verifies the window the asset editors share, headless, through the panels
// themselves over files on disk: its bar names the asset and marks unsaved
// edits; Save is lit only while there is something to save, writes the file,
// and takes, with one click or with Ctrl+S (#1682), what is still being
// typed; Reload from Disk takes the file as it is now, for an asset that
// would not open as well, and Undo brings the edits back (#1634); a file
// changed outside stops Save until the author chooses; Save, Ctrl+S and the
// console's file.save go to the asset being edited while it has unsaved
// edits, and else to the scene, whose entities a Delete pressed here leaves
// alone; a long asset scrolls under the bar and another one opens at its
// top; and no two rows of the three editors answer to one id.

#include "editor_project_fixture.h"
#include "editor_ui_fixture.h"

#include <cstdio>
#include <cstring>
#include <string>

#include "../test_harness.h"
#include "editor_action_commands.h"
#include "editor_asset_documents.h"
#include "editor_material_edit.h"
#include "editor_panels_material.h"
#include "editor_panels_particle.h"
#include "editor_panels_post_profile.h"
#include "editor_particle_edit.h"
#include "editor_post_profile_edit.h"
#include "editor_session.h"
#include "editor_shortcuts.h"
#include "engine/core/console.h"
#include "engine/runtime/particle_system.h"
#include "engine/runtime/post_profile.h"
#include "engine/runtime/world.h"

namespace {

using namespace engine::editor;
namespace rt = engine::runtime;
using engine::tests::EditorUi;
using engine::tests::holds;
using engine::tests::write_file;

engine::tests::TestContext g_tests;

constexpr const char *kWindow = "Post Profile Editor";
constexpr const char *kNight = "assets/looks/night.postprofile";
constexpr const char *kDusk = "assets/looks/dusk.postprofile";
constexpr const char *kBroken = "assets/looks/broken.postprofile";
constexpr const char *kSparks = "assets/looks/sparks.particles";
constexpr const char *kRock = "assets/looks/rock.mat";
constexpr const char *kBrokenRock = "assets/looks/broken.mat";

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

/// The exposure `path` holds on disk, or -1 when it will not load.
float exposure_in(const char *path) noexcept {
  rt::PostProfile profile{};
  return rt::load_post_profile(path, &profile) ? profile.exposure : -1.0F;
}

PostProfileEditorState &state() noexcept {
  return editor_session().postProfileEditor;
}

/// One finished edit of the exposure, as dragging its row makes.
void edit_exposure(float exposure) noexcept {
  const rt::PostProfile before = state().buffer;
  state().buffer.exposure = exposure;
  value_document_apply_frame(state(), before, true, false);
}

void draw_editor() noexcept { draw_post_profile_editor_panel(); }

const ImGuiWindow *editor_window() noexcept {
  return ImGui::FindWindowByName(kWindow);
}

/// The middle of the bar's Save, and of the Reload beside it, in the window
/// named `title`.
ImVec2 save_button(const char *title = kWindow) noexcept {
  const ImGuiWindow *const window = ImGui::FindWindowByName(title);
  const float bar = (ImGui::GetFontSize() * 2.0F) + editor_px(3.0F);
  return ImVec2(window->WorkRect.Max.x - editor_px(32.0F),
                window->ContentRegionRect.Min.y + (bar * 0.5F));
}
ImVec2 reload_button(const char *title = kWindow) noexcept {
  const ImVec2 save = save_button(title);
  return ImVec2(save.x - editor_px(32.0F) - ImGui::GetStyle().ItemSpacing.x -
                    (ImGui::GetFrameHeight() * 0.5F),
                save.y);
}

/// Opens `path` in the Post Profile Editor and draws it `height` tall.
void open_profile(EditorUi &ui, const char *path, float height = 620.0F) {
  open_value_document(state(), path);
  static_cast<void>(ui.frame(&draw_editor));
  ImGui::SetWindowPos(kWindow, ImVec2(20.0F, 20.0F));
  ImGui::SetWindowSize(kWindow, ImVec2(400.0F, height));
  static_cast<void>(ui.frame(&draw_editor));
  static_cast<void>(ui.frame(&draw_editor));
}

void check_bar_and_save(EditorUi &ui) {
  open_profile(ui, kNight);
  std::string text = ui.frame(&draw_editor);
  check(holds(text, "night.postprofile") && holds(text, "assets/looks") &&
            !holds(text, "(edited)"),
        "the bar names the asset and its folder");
  check(holds(ui.rest(save_button(), &draw_editor), "Nothing to save"),
        "Save says there is nothing to save");
  static_cast<void>(ui.click(save_button(), &draw_editor));
  check(!holds(ui.frame(&draw_editor), "night.postprofile could not"),
        "and a click on it does nothing");

  edit_exposure(3.0F);
  text = ui.frame(&draw_editor);
  check(holds(text, "(edited)") &&
            holds(ui.rest(save_button(), &draw_editor), "Cameras use"),
        "an unsaved edit is marked and lights Save, which says what it does");
  static_cast<void>(ui.click(save_button(), &draw_editor));
  check((exposure_in(kNight) == 3.0F) &&
            !holds(ui.frame(&draw_editor), "(edited)"),
        "Save writes the file and the mark goes");
}

/// Types `text` over the exposure of the profile that is open, `draw`
/// drawing it, and leaves the keyboard in the field.
template <typename Draw>
void type_exposure(EditorUi &ui, const char *text, Draw &&draw) {
  const ImGuiWindow *const body =
      engine::tests::child_window(kWindow, "##body");
  const ImGuiID exposure = ImGui::GetIDWithSeed(
      "##value", nullptr, ImGui::GetIDWithSeed("Exposure", nullptr, body->ID));
  const ImVec2 field = ui.find(body->Rect(), exposure, draw);
  static_cast<void>(ui.click(field, draw));
  static_cast<void>(ui.frame(draw));
  static_cast<void>(ui.type(text, draw));
  check((ImGui::GetActiveID() == exposure) && !value_document_is_dirty(state()),
        "a number is being typed, which is no edit yet");
}

/// A field hands over what is typed into it when it loses the keyboard,
/// which the click on Save takes from it.
void check_save_takes_what_is_typed(EditorUi &ui) {
  open_profile(ui, kDusk);
  type_exposure(ui, "6", &draw_editor);
  static_cast<void>(ui.click(save_button(), &draw_editor));
  check((exposure_in(kDusk) == 6.0F) && !value_document_is_dirty(state()),
        "one click on Save ends the typing and writes it");
}

/// The file changes outside while the asset has an unsaved edit.
void check_reload(EditorUi &ui) {
  open_profile(ui, kNight);
  edit_exposure(5.0F);
  check(write_file(kNight, "{\"version\": 1, \"exposure\": 8}"),
        "the file changes outside the editor");
  static_cast<void>(ui.click(save_button(), &draw_editor));
  const std::string stopped = ui.frame(&draw_editor);
  check((exposure_in(kNight) == 8.0F) &&
            holds(stopped, "changed on disk since it was opened") &&
            holds(stopped, "Overwrite"),
        "Save stops at a file changed outside and offers the two ways on");

  static_cast<void>(ui.click(reload_button(), &draw_editor));
  check((state().buffer.exposure == 8.0F) && !value_document_is_dirty(state()),
        "Reload takes what the file holds now");
  check(!holds(ui.frame(&draw_editor), "changed on disk"),
        "and the warning goes");
  state().history.undo();
  check((state().buffer.exposure == 5.0F) && value_document_is_dirty(state()),
        "Undo brings the edits it replaced back, unsaved");
  state().history.redo();
  check((state().buffer.exposure == 8.0F) && !value_document_is_dirty(state()),
        "and Redo the file's values, saved");

  edit_exposure(6.0F);
  check(write_file(kNight, "{\"version\": 1, \"exposure\": "),
        "the file is cut short");
  static_cast<void>(ui.click(reload_button(), &draw_editor));
  check((state().buffer.exposure == 6.0F) && value_document_is_dirty(state()) &&
            holds(ui.frame(&draw_editor), "could not be read again"),
        "a file that will not load leaves the edits, and says so");
  static_cast<void>(write_file(kNight, "{\"version\": 1, \"exposure\": 2}"));
  static_cast<void>(reload_value_document(state()));
}

void check_not_opened(EditorUi &ui) {
  check(write_file(kBroken, "{\"version\": "), "a file that will not load");
  open_profile(ui, kBroken);
  const std::string text = ui.frame(&draw_editor);
  check(holds(text, "This Post Profile could not be opened") &&
            !holds(text, "Exposure"),
        "an asset that would not open says so, with no fields");
  check(write_file(kBroken, "{\"version\": 1, \"exposure\": 4}"),
        "the file is put right");
  static_cast<void>(ui.click(reload_button(), &draw_editor));
  check(holds(ui.frame(&draw_editor), "Exposure") &&
            (state().buffer.exposure == 4.0F) &&
            !value_document_is_dirty(state()) && !state().history.can_undo(),
        "Reload opens it once its file is right");
}

/// A Material's record lives with the renderer, so it opens by other steps.
void check_material_not_opened(EditorUi &ui) {
  constexpr const char *kTitle = "Material Editor";
  const auto draw = []() noexcept { draw_material_editor_panel(); };
  check(write_file(kBrokenRock, "{\"version\":"),
        "a Material that will not load");
  open_material_editor(kBrokenRock);
  static_cast<void>(ui.frame(draw));
  ImGui::SetWindowPos(kTitle, ImVec2(20.0F, 20.0F));
  ImGui::SetWindowSize(kTitle, ImVec2(400.0F, 620.0F));
  static_cast<void>(ui.frame(draw));
  check(holds(ui.frame(draw), "This Material could not be opened"),
        "says so as well");
  check(write_file(kBrokenRock, "{\"version\":4,\"roughness\":0.25}"),
        "its file is put right");
  static_cast<void>(ui.click(reload_button(kTitle), draw));
  check(holds(ui.frame(draw), "Roughness") &&
            (material_editor_state().buffer.roughness == 0.25F) &&
            !material_editor_is_dirty() &&
            !material_editor_history().can_undo(),
        "and Reload opens it too");
  close_material_editor();
}

/// Draws the editor beside the Scene view, whose keys are taken as in the
/// real window.
void draw_beside_the_scene() noexcept {
  dispatch_editor_shortcuts();
  draw_editor();
  ImGui::SetNextWindowPos(ImVec2(500.0F, 20.0F));
  ImGui::Begin("Scene");
  ImGui::End();
}

void check_delete_is_not_for_the_scene(EditorUi &ui, rt::World &world) {
  open_profile(ui, kNight);
  const rt::Entity crate = world.create_scene_object();
  select_entity(crate, false);
  static_cast<void>(ui.frame(&draw_beside_the_scene));
  ImGui::SetWindowFocus("Scene");
  static_cast<void>(ui.frame(&draw_beside_the_scene));
  ImGui::SetWindowFocus(kWindow);
  static_cast<void>(ui.frame(&draw_beside_the_scene));
  static_cast<void>(ui.press(ImGuiKey_Delete, &draw_beside_the_scene));
  check(world.is_alive(crate),
        "Delete pressed in an asset's editor leaves the selected entity");
  ImGui::SetWindowFocus("Scene");
  static_cast<void>(ui.frame(&draw_beside_the_scene));
  static_cast<void>(ui.press(ImGuiKey_Delete, &draw_beside_the_scene));
  check(!world.is_alive(crate), "and in the Scene view deletes it");
  editor_session().commandHistory.clear();
}

/// What Ctrl+S and File > Save write.
void check_save_goes_to_the_asset(EditorUi &ui) {
  open_profile(ui, kDusk);
  ImGui::SetWindowFocus(kWindow);
  static_cast<void>(ui.frame(&draw_editor));
  check(asset_document_undo_target().document == &state(),
        "the editor with the focus is what Undo reaches");
  check(asset_document_save_target().document == nullptr,
        "with nothing to save in it, Save goes to the scene");
  edit_exposure(7.0F);
  check((asset_document_save_target().document == &state()) &&
            run_editor_action(EditorAction::SaveScene) &&
            (exposure_in(kDusk) == 7.0F) && !value_document_is_dirty(state()),
        "with an unsaved edit in it, Save writes the asset");

  edit_exposure(1.0F);
  const auto other = []() noexcept {
    draw_editor();
    ImGui::SetNextWindowPos(ImVec2(500.0F, 20.0F));
    ImGui::Begin("Scene");
    ImGui::End();
  };
  static_cast<void>(ui.frame(other));
  ImGui::SetWindowFocus("Scene");
  static_cast<void>(ui.frame(other));
  check(asset_document_save_target().document == nullptr,
        "once another window has the focus, Save goes to the scene again");
  static_cast<void>(reload_value_document(state()));
}

/// The asset has nothing to save until the field hands over what was typed,
/// so a Save run as the keys go down would write the scene, and none would
/// run while a game plays, when the scene cannot be saved.
void check_ctrl_s_takes_what_is_typed(EditorUi &ui) {
  const auto type_and_save = [&ui](const char *text) {
    open_profile(ui, kDusk);
    type_exposure(ui, text, &draw_beside_the_scene);
    static_cast<void>(
        ui.press(ImGuiKey_S, &draw_beside_the_scene, ImGuiMod_Ctrl));
  };
  type_and_save("5");
  check((exposure_in(kDusk) == 5.0F) && !value_document_is_dirty(state()),
        "Ctrl+S ends the typing and writes the asset typed in");
  editor_session().playState = PlayState::Playing;
  type_and_save("3");
  check((exposure_in(kDusk) == 3.0F) && !value_document_is_dirty(state()),
        "and while a game plays");
  editor_session().playState = PlayState::Stopped;
}

engine::core::ConsoleResult run(const char *line) noexcept {
  engine::core::ConsoleResult result{};
  static_cast<void>(engine::core::console_execute(line, &result));
  return result;
}

/// The same Save from the console, as an agent runs it.
void check_agent_save(EditorUi &ui) {
  open_profile(ui, kDusk);
  ImGui::SetWindowFocus(kWindow);
  static_cast<void>(ui.frame(&draw_editor));
  edit_exposure(9.0F);
  check(run("action file.save").ok && (exposure_in(kDusk) == 9.0F),
        "action file.save writes the asset being edited");
  edit_exposure(4.0F);
  check(write_file(kDusk, "{\"version\": 1, \"exposure\": 8}"),
        "its file changes outside the editor");
  const engine::core::ConsoleResult refused = run("action file.save");
  check(!refused.ok &&
            (std::strstr(refused.error, "changed on disk") != nullptr) &&
            (exposure_in(kDusk) == 8.0F),
        "and where that writes nothing, it fails and says why");
  static_cast<void>(reload_value_document(state()));
}

void check_body_scrolls_under_the_bar(EditorUi &ui) {
  open_profile(ui, kNight, 260.0F);
  const auto body = []() noexcept {
    return engine::tests::child_window(kWindow, "##body");
  };
  check((body() != nullptr) && (body()->ScrollMax.y > 0.0F) &&
            (editor_window()->ScrollMax.y == 0.0F),
        "once made smaller, the window scrolls its body and not its bar");
  if (body() == nullptr) {
    return;
  }
  ImGui::SetScrollY(body(), body()->ScrollMax.y);
  static_cast<void>(ui.frame(&draw_editor));
  static_cast<void>(ui.frame(&draw_editor));
  const bool scrolled = body()->Scroll.y > 0.0F;
  open_value_document(state(), kDusk);
  static_cast<void>(ui.frame(&draw_editor));
  static_cast<void>(ui.frame(&draw_editor));
  check(scrolled && (body()->Scroll.y == 0.0F),
        "another asset opens at its top");
}

/// Sweeps the window named `title`, `draw` drawing it, for two rows under
/// one id.
template <typename Draw>
void check_ids(EditorUi &ui, const char *title, Draw &&draw, const char *name) {
  static_cast<void>(ui.frame(draw));
  ImGui::SetWindowPos(title, ImVec2(0.0F, 0.0F));
  ImGui::SetWindowSize(title, ImVec2(420.0F, ImGui::GetIO().DisplaySize.y));
  static_cast<void>(ui.frame(draw));
  static_cast<void>(ui.frame(draw));
  const ImGuiWindow *const window = ImGui::FindWindowByName(title);
  const ImGuiWindow *const body = engine::tests::child_window(title, "##body");
  check((window != nullptr) && (body != nullptr) && (body->ScrollMax.y == 0.0F),
        "the window is tall enough to show every row");
  const std::string shared = engine::tests::find_shared_ids(
      window->Rect(), [&]() { static_cast<void>(ui.frame(draw)); });
  if (!shared.empty()) {
    std::fprintf(stderr, "%s: rows under one id at%s\n", title, shared.c_str());
  }
  check(shared.empty(), name);
}

void check_ids_of_every_editor() {
  EditorUi ui(800.0F, 2200.0F);
  open_value_document(state(), kNight);
  check_ids(ui, kWindow, &draw_editor,
            "every row of a Post Profile has an id of its own");
  close_value_document(state());

  rt::ParticleSystemDesc system{};
  system.shape = rt::ParticleShape::Cone;
  system.burstCount = 2U;
  system.bursts[1].time = 0.5F;
  system.colorKeyCount = 2U;
  system.colorKeys[1].t = 1.0F;
  system.sizeKeyCount = 2U;
  system.sizeKeys[1].t = 1.0F;
  check(rt::save_particle_system(kSparks, system), "a Particle System to edit");
  ParticleEditorState &particles = editor_session().particleEditor;
  open_particle_editor(particles, kSparks);
  particles.preview.playing = false;
  check_ids(ui, "Particle System Editor", &draw_particle_editor_panel,
            "every row of a Particle System, its keys' included, has its own");
  reset_particle_editor(particles);

  check(write_file(kRock, "{\"version\":4,\"roughness\":0.3}"),
        "a Material to edit");
  open_material_editor(kRock);
  check_ids(ui, "Material Editor", &draw_material_editor_panel,
            "every row of a Material has its own");
  close_material_editor();
}

} // namespace

int main() {
  engine::tests::ScratchProject project("engine_asset_editors_test_wd");
  if (!project.ready() ||
      !write_file(kNight, "{\"version\": 1, \"exposure\": 2}") ||
      !write_file(kDusk, "{\"version\": 1, \"exposure\": 1}")) {
    return 2;
  }
  {
    EditorUi ui(1000.0F, 720.0F);
    // As the editor sets it: a click on a number types into it.
    ImGui::GetIO().ConfigDragClickToInputText = true;
    check_bar_and_save(ui);
    check_save_takes_what_is_typed(ui);
    check_reload(ui);
    check_not_opened(ui);
    check_material_not_opened(ui);
    check_save_goes_to_the_asset(ui);
    check_ctrl_s_takes_what_is_typed(ui);
    check_delete_is_not_for_the_scene(ui, project.world());
    if (!engine::core::initialize_console() || !register_action_commands()) {
      return 3;
    }
    check_agent_save(ui);
    engine::core::shutdown_console();
    check_body_scrolls_under_the_bar(ui);
    close_value_document(state());
  }
  check_ids_of_every_editor();
  return g_tests.finish("editor_asset_editors");
}
