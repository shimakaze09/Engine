// Verifies what the Inspector shows for a selected asset, through the panel
// itself on headless ImGui frames over files on disk: its header names it,
// its type and its project path, whole on hover; a row under it offers what
// the asset is for, greyed while a run plays, and Reimport, which speaks of
// settings only where there are some; a folder sets each kind of
// import setting with a switch, whose rows are there while it is on; an
// asset takes its folder's settings until an edit gives it its own, which
// Revert to Inherited drops; labels wrap inside the panel and a click
// removes one; a model whose import failed says why, also once the queue has
// forgotten the run, and whether it was imported before (#150); nothing reaches
// past the panel's edge at any width; and no two rows answer to one id.

#include "editor_project_fixture.h"
#include "editor_ui_fixture.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <iterator>
#include <string>
#include <system_error>

#include "../cook_fixture.h"
#include "../environment.h"
#include "../test_harness.h"
#include "editor_asset_index.h"
#include "editor_panels_inspector.h"
#include "editor_session.h"
#include "engine/content/asset_sidecar.h"

namespace {

using namespace engine::editor;
using engine::tests::EditorUi;
using engine::tests::holds;
using engine::tests::inspector_item;
using engine::tests::write_asset;

engine::tests::TestContext g_tests;

constexpr const char *kFolder = "assets/props";
constexpr const char *kStone = "assets/props/stone.png";
constexpr const char *kModel = "assets/props/hero.gltf";
constexpr const char *kSound = "assets/alarm.wav";

float g_width = 360.0F;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

void draw_inspector() noexcept {
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(g_width, ImGui::GetIO().DisplaySize.y));
  draw_inspector_panel();
}

ImGuiWindow *panel() noexcept { return ImGui::FindWindowByName("Inspector"); }

/// Selects the asset or folder at `path`, a path in the project, and
/// returns what the Inspector says of it.
std::string inspect(EditorUi &ui, const char *path) {
  char listed[kMaxAssetIndexPath] = {};
  check(asset_listed_path(path, listed, sizeof(listed)), path);
  select_asset(listed);
  static_cast<void>(ui.point(ImVec2(-100.0F, -100.0F), &draw_inspector));
  return ui.frame(&draw_inspector);
}

/// Clicks the item reached through `path` and returns what the panel says
/// then; a failure when the panel has none.
std::string press(EditorUi &ui, std::initializer_list<const char *> path) {
  const ImVec2 at =
      ui.find(panel()->Rect(), inspector_item(path), &draw_inspector);
  if (at.x < 0.0F) {
    g_tests.fail(*(path.end() - 1));
    return std::string();
  }
  static_cast<void>(ui.click(at, &draw_inspector));
  static_cast<void>(ui.point(ImVec2(-100.0F, -100.0F), &draw_inspector));
  return ui.frame(&draw_inspector);
}

void check_header(EditorUi &ui) {
  const std::string text = inspect(ui, kStone);
  check(holds(text, "stone.png") && holds(text, "Texture") &&
            holds(text, kStone),
        "the header names the asset, its type and its project path");
  g_width = 220.0F;
  static_cast<void>(ui.frame(&draw_inspector));
  const std::string cut = ui.rest(ImVec2(60.0F, 40.0F), &draw_inspector);
  const std::size_t first = cut.find(kStone);
  check((first != std::string::npos) &&
            (cut.find(kStone, first + 1U) != std::string::npos),
        "its hover shows the path whole");
  g_width = 360.0F;
}

/// What the row under the header offers. ImGui's log puts a button's label
/// in brackets.
void check_actions(EditorUi &ui) {
  struct Offer final {
    const char *path;
    const char *button;
    bool reimports;
  };
  constexpr Offer kOffers[] = {
      {"assets/level.scene", "[ Open ]", false},
      {"assets/rock.mat", "[ Open ]", false},
      {"assets/crate.prefab", "[ Place in Scene ]", false},
      {kModel, "[ Place in Scene ]", true},
      {kSound, "[ Preview ]", false},
  };
  for (const Offer &offer : kOffers) {
    const std::string text = inspect(ui, offer.path);
    int uses = 0;
    for (const char *button :
         {"[ Open ]", "[ Place in Scene ]", "[ Preview ]"}) {
      uses += holds(text, button) ? 1 : 0;
    }
    char what[128] = {};
    std::snprintf(what, sizeof(what), "%s offers what it is for", offer.path);
    check(holds(text, offer.button) && (uses == 1) &&
              (holds(text, "[ Reimport ]") == offer.reimports),
          what);
  }
  const std::string script = inspect(ui, "assets/enemy.lua");
  check(!holds(script, "[ Open ]") && !holds(script, "[ Place in Scene ]") &&
            !holds(script, "[ Reimport ]"),
        "a script, which a component uses, offers none");

  editor_session().playState = PlayState::Playing;
  static_cast<void>(inspect(ui, "assets/crate.prefab"));
  const ImVec2 place = ui.find(
      panel()->Rect(), inspector_item({"Place in Scene"}), &draw_inspector);
  check(GImGui->HoveredIdIsDisabled && holds(ui.rest(place, &draw_inspector),
                                             "Stop Play to edit the scene"),
        "while a run plays, placing is greyed and says why");
  editor_session().playState = PlayState::Stopped;
}

void check_folder_settings(EditorUi &ui) {
  check(holds(inspect(ui, kFolder), "sets nothing for the assets below it"),
        "a folder without settings says so");
  std::string text = press(ui, {"Add Folder Import Settings"});
  check(holds(text, "Mesh Settings") && holds(text, "Texture Settings") &&
            holds(text, "Audio Settings") && !holds(text, "Filter"),
        "one with them has a switch for each kind, all off");
  text = press(ui, {"Texture Settings", "Texture Settings", "##value"});
  check(holds(text, "Generate Mip Maps") && holds(text, "Filter") &&
            !holds(text, "Scale Factor"),
        "a kind's rows are there while its switch is on");
  text = press(ui, {"Texture Settings", "Texture Settings", "##value"});
  check(!holds(text, "Filter"), "and gone once it is off");
  static_cast<void>(
      press(ui, {"Texture Settings", "Texture Settings", "##value"}));
}

/// What Reimport says it cooks `path` with.
std::string reimport_help(EditorUi &ui, const char *path) {
  static_cast<void>(inspect(ui, path));
  const ImVec2 at =
      ui.find(panel()->Rect(), inspector_item({"Reimport"}), &draw_inspector);
  return ui.rest(at, &draw_inspector);
}

void check_reimport_help(EditorUi &ui) {
  check(holds(reimport_help(ui, kModel), "again with the settings below"),
        "Reimport says a model is cooked with the settings below it");
  const std::string surface = reimport_help(ui, "assets/water.surface");
  check(holds(surface, "Cooks the file again") &&
            !holds(surface, "settings below"),
        "and speaks of none for a surface, which has none");
}

/// The folder sets textures, from check_folder_settings.
void check_inherited_settings(EditorUi &ui) {
  std::string text = inspect(ui, kStone);
  check(holds(text, "From the folder assets/props.") &&
            !holds(text, "[ Revert to Inherited ]"),
        "a texture takes its folder's settings, and says so");
  text = press(ui, {"Generate Mip Maps", "##value"});
  check(holds(text, "This asset's own settings.") &&
            holds(text, "[ Revert to Inherited ]"),
        "an edit gives it its own");
  text = press(ui, {"Revert to Inherited"});
  check(holds(text, "From the folder assets/props."),
        "which Revert to Inherited drops");
}

/// The labels the sidecar of `path` holds.
std::size_t label_count(const char *path) noexcept {
  engine::content::AssetSidecar sidecar{};
  return (engine::content::read_asset_sidecar(path, &sidecar) ==
          engine::content::SidecarReadResult::Ok)
             ? sidecar.labels.count
             : 0U;
}

void check_labels(EditorUi &ui) {
  constexpr const char *kLabels[] = {
      "hero",     "stage_one",  "a_label_of_thirty_one_letters_1",
      "outdoors", "night_only", "b_label_of_thirty_one_letters_2",
      "small",    "big"};
  static_cast<void>(inspect(ui, kStone));
  const ImVec2 field =
      ui.find(panel()->Rect(), inspector_item({"AssetLabels", "##AddLabel"}),
              &draw_inspector);
  static_cast<void>(ui.click(field, &draw_inspector));
  for (const char *label : kLabels) {
    static_cast<void>(ui.type(label, &draw_inspector));
    static_cast<void>(ui.press(ImGuiKey_Enter, &draw_inspector));
    static_cast<void>(ui.frame(&draw_inspector));
  }
  check(label_count(kStone) == std::size(kLabels),
        "each label typed is added, the field keeping the keyboard");
  static_cast<void>(ui.press(ImGuiKey_Escape, &draw_inspector));
  for (const float width : {200.0F, 280.0F, 360.0F, 520.0F}) {
    g_width = width;
    static_cast<void>(ui.frame(&draw_inspector));
    static_cast<void>(ui.frame(&draw_inspector));
    char what[64] = {};
    std::snprintf(what, sizeof(what), "labels wrap inside a panel of %.0f",
                  static_cast<double>(width));
    check(panel()->ScrollMax.x == 0.0F, what);
  }
  g_width = 360.0F;
  static_cast<void>(ui.frame(&draw_inspector));
  static_cast<void>(press(ui, {"AssetLabels", "outdoors", "##chip"}));
  check((label_count(kStone) == std::size(kLabels) - 1U) &&
            !holds(ui.frame(&draw_inspector), "outdoors"),
        "a click on a label removes it");
}

/// The same model once it was cooked, by what lies beside it.
void check_failed_update(EditorUi &ui) {
  engine::content::AssetSidecar sidecar{};
  check((engine::content::read_asset_sidecar(kModel, &sidecar) ==
         engine::content::SidecarReadResult::Ok) &&
            engine::tests::write_file("assets/props/hero.mesh", "mesh") &&
            engine::tests::write_file(
                "assets/props/hero.mesh.cookstamp",
                engine::tests::asset_stamp_text(sidecar.guid, {"hero.mesh"})
                    .c_str()) &&
            rebuild_asset_index(),
        "a model could be cooked");
  EditorSession &session = editor_session();
  session.imports.update(session.reimport, true);
  // What was never imported comes first.
  for (int others = 0;
       (others < 8) && (session.reimport.latest_for(kModel) == nullptr);
       ++others) {
    static_cast<void>(session.reimport.update(1U));
    static_cast<void>(session.imports.finish(session.reimport));
    session.imports.update(session.reimport, true);
  }
  check((session.reimport.latest_for(kModel) != nullptr) &&
            holds(inspect(ui, kModel), "Reimport") &&
            !holds(inspect(ui, kModel), "Reimporting"),
        "a look at whether it changed does not take Reimport away");
  static_cast<void>(session.reimport.update(1U));
  static_cast<void>(session.imports.finish(session.reimport));
  const char *why = session.imports.failure(kModel);
  const std::string told = std::string("The last reimport failed: ") +
                           ((why != nullptr) ? why : "(nothing)");
  check((why != nullptr) && holds(inspect(ui, kModel), told.c_str()),
        "one that was imported before says that the last import failed");
  session.reimport.finish(0U);
  check(holds(inspect(ui, kModel), told.c_str()),
        "and still does when the queue holds other runs");
  session.imports.reset();
  std::error_code ec{};
  std::filesystem::remove("assets/props/hero.mesh", ec);
  std::filesystem::remove("assets/props/hero.mesh.cookstamp", ec);
  check(!ec && rebuild_asset_index(), "the cook is taken away again");
}

/// A model the packer could not import, while the queue holds the run and once
/// it holds only others.
void check_failed_import(EditorUi &ui) {
  check(!holds(inspect(ui, kModel), "Not imported"),
        "a model whose import was not tried yet has no failure to show");
  // A packer that is no program, so that an import fails at once.
  check(engine::tests::set_environment("ENGINE_ASSET_PACKER", kSound),
        "name a packer that cannot run");
  EditorSession &session = editor_session();
  session.imports.update(session.reimport, true);
  static_cast<void>(session.reimport.update(1U));
  static_cast<void>(session.imports.finish(session.reimport));
  const char *why = session.imports.failure(kModel);
  const std::string told =
      std::string("Not imported: ") + ((why != nullptr) ? why : "(nothing)");
  check((why != nullptr) && holds(inspect(ui, kModel), told.c_str()),
        "a model whose import failed says why");
  session.reimport.finish(0U);
  check((session.reimport.latest_for(kModel) == nullptr) &&
            holds(inspect(ui, kModel), told.c_str()),
        "and still does when the queue holds other runs");
  session.imports.reset();
  check_failed_update(ui);
  check(engine::tests::set_environment("ENGINE_ASSET_PACKER", ""),
        "take the packer's name back");
}

/// Nothing an asset shows is cut by the panel's edge, and nothing shares an
/// id with another row.
void check_every_asset() {
  EditorUi ui(1000.0F, 1600.0F);
  for (const char *path : {kFolder, kStone, kModel, kSound}) {
    static_cast<void>(inspect(ui, path));
    if (std::strcmp(path, kFolder) == 0) {
      static_cast<void>(
          press(ui, {"Mesh Settings", "Mesh Settings", "##value"}));
      static_cast<void>(
          press(ui, {"Audio Settings", "Audio Settings", "##value"}));
    }
    float past = 0.0F;
    for (g_width = 200.0F; g_width <= 560.0F; g_width += 24.0F) {
      static_cast<void>(ui.frame(&draw_inspector));
      static_cast<void>(ui.frame(&draw_inspector));
      past = ImMax(past, panel()->ScrollMax.x);
      if (panel()->ScrollMax.x > 0.0F) {
        std::fprintf(stderr, "%s: %.0f past a panel of %.0f\n", path,
                     static_cast<double>(panel()->ScrollMax.x),
                     static_cast<double>(g_width));
      }
    }
    g_width = 360.0F;
    static_cast<void>(ui.frame(&draw_inspector));
    char what[128] = {};
    std::snprintf(what, sizeof(what),
                  "nothing of %s reaches past the panel's edge", path);
    check(past == 0.0F, what);
    static_cast<void>(ui.frame(&draw_inspector));
    const std::string shared =
        engine::tests::find_shared_ids(panel()->Rect(), [&ui]() {
          static_cast<void>(ui.frame(&draw_inspector));
        });
    if (!shared.empty()) {
      std::fprintf(stderr, "%s: rows under one id at%s\n", path,
                   shared.c_str());
    }
    std::snprintf(what, sizeof(what), "every row of %s has an id of its own",
                  path);
    check(shared.empty() && (panel()->ScrollMax.y == 0.0F), what);
  }
}

} // namespace

int main() {
  engine::tests::ScratchProject project("engine_asset_details_test_wd");
  if (!project.ready() || !write_asset(kStone, '1') ||
      !write_asset(kModel, '2') || !write_asset(kSound, '3') ||
      !write_asset("assets/level.scene", '4') ||
      !write_asset("assets/rock.mat", '5') ||
      !write_asset("assets/crate.prefab", '6') ||
      !write_asset("assets/enemy.lua", '7') ||
      !write_asset("assets/water.surface", '8') || !rebuild_asset_index()) {
    return 2;
  }
  {
    EditorUi ui(1000.0F, 900.0F);
    static_cast<void>(ui.frame(&draw_inspector));
    static_cast<void>(ui.frame(&draw_inspector));
    check_header(ui);
    check_actions(ui);
    check_reimport_help(ui);
    check_folder_settings(ui);
    check_inherited_settings(ui);
    check_labels(ui);
    check_failed_import(ui);
  }
  check_every_asset();
  select_asset("");
  asset_index_reset();
  return g_tests.finish("editor_asset_details");
}
