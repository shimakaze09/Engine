// Verifies what the Assets panel offers for what it lists, through the
// panel itself on headless ImGui frames over files on disk: the + button
// lists every kind of asset and makes the chosen one in the folder shown;
// an item's menu offers Open for what opens, Place in Scene for what can
// stand in a scene and neither for the rest, selects what it opened on, and
// offers a match's folder only in a search's matches from every folder;
// Rename starts with the name selected and not its extension; the list view
// opens a model at its expander, as the tiles do; an empty folder, one whose
// files are listed under a source elsewhere, a search and a type filter that
// list nothing each say so; a name too long for its tile
// shows whole on hover; and no two items answer to one id.

#include "editor_project_fixture.h"
#include "editor_ui_fixture.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#include "../test_harness.h"
#include "editor_asset_create.h"
#include "editor_asset_index.h"
#include "editor_panels_assets.h"
#include "editor_session.h"
#include "engine/content/asset_type_table.h"

namespace {

using namespace engine::editor;
using engine::content::AssetTypeTag;
using engine::tests::EditorUi;
using engine::tests::find_menu_row;
using engine::tests::holds;
using engine::tests::top_popup;
using engine::tests::write_file;

engine::tests::TestContext g_tests;

/// Too long for the two lines of a tile.
constexpr const char *kLongName =
    "a_name_that_is_far_too_long_for_the_two_lines_of_a_tile.lua";

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

void draw_assets() noexcept {
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(760.0F, 600.0F));
  draw_asset_browser_panel();
}

ContentBrowserState &browser() noexcept {
  return editor_session().contentBrowser;
}

ImGuiWindow *panel() noexcept { return ImGui::FindWindowByName(kAssetsWindow); }

/// The region the panel's folders and assets are listed in.
ImGuiWindow *listed() noexcept {
  return engine::tests::child_window(kAssetsWindow, "##AssetsScroll");
}

/// The path the panel lists the file `name` by; "" for one not indexed.
std::string path_of(const char *name) {
  for (std::size_t i = 0U; i < asset_index_count(); ++i) {
    const AssetIndexEntry *entry = asset_index_entry(i);
    if (std::strcmp(entry->name, name) == 0) {
      return entry->osPath;
    }
  }
  return std::string();
}

/// The path the panel lists the folder `name` of the asset root by.
std::string folder_path(const char *name) {
  AssetChildFolderCache cache{};
  static_cast<void>(refresh_child_folder_cache("", &cache));
  for (const std::string &child : cache.children) {
    if (std::filesystem::path(child).filename() == name) {
      return child;
    }
  }
  return std::string();
}

/// Lists the folder at `path`, "" for the root, with nothing searched for,
/// every type shown and no menu open.
void show_folder(EditorUi &ui, const std::string &path) {
  ImGui::ClosePopupsExceptModals();
  browser().filter.typeMask = kAssetKindMaskAll;
  content_browser_navigate(path.c_str());
  static_cast<void>(ui.point(ImVec2(-100.0F, -100.0F), &draw_assets));
  static_cast<void>(ui.frame(&draw_assets));
}

/// Where the part `item` of the tile or row at `path` answers.
ImVec2 item_at(EditorUi &ui, const std::string &path, const char *item,
               ImVec2 step) {
  ImGuiWindow *const region = listed();
  const ImGuiID row = ImGui::GetIDWithSeed(path.c_str(), nullptr, region->ID);
  return ui.find(region->Rect(), ImGui::GetIDWithSeed(item, nullptr, row),
                 &draw_assets, step);
}

ImVec2 tile_at(EditorUi &ui, const std::string &path) {
  return item_at(ui, path, "##tile", ImVec2(30.0F, 40.0F));
}

/// Opens the menu of the tile at `path`, whose text it returns.
std::string open_item_menu(EditorUi &ui, const std::string &path) {
  static_cast<void>(
      ui.click(tile_at(ui, path), &draw_assets, ImGuiMouseButton_Right));
  return ui.frame(&draw_assets);
}

bool menu_has(EditorUi &ui, const char *row) {
  return find_menu_row(ui, row, &draw_assets).x >= 0.0F;
}

/// Clicks the row `label` of the open menu and lets what it opens settle.
std::string pick(EditorUi &ui, const char *label) {
  static_cast<void>(
      ui.click(find_menu_row(ui, label, &draw_assets), &draw_assets));
  static_cast<void>(ui.frame(&draw_assets));
  return ui.frame(&draw_assets);
}

void check_create_button(EditorUi &ui) {
  show_folder(ui, folder_path("props"));
  const ImRect bar(panel()->Rect().Min,
                   ImVec2(panel()->Rect().Max.x, listed()->Pos.y));
  const ImVec2 button = ui.find(bar, panel()->GetID("##create"), &draw_assets);
  check(button.x > (panel()->Size.x * 0.9F),
        "the + button stands at the toolbar's end");
  static_cast<void>(ui.click(button, &draw_assets));
  const std::string menu = ui.frame(&draw_assets);
  bool every = true;
  for (int i = 0; i < static_cast<int>(NewAssetKind::Count); ++i) {
    char row[64] = {};
    std::snprintf(row, sizeof(row), "%s...",
                  new_asset_label(static_cast<NewAssetKind>(i)));
    every = every && holds(menu, row);
  }
  check(every, "it lists every kind of asset that can be made");
  const std::string prompt = pick(ui, "Post Profile...");
  check(holds(prompt, "New Post Profile") &&
            holds(prompt, "Name, in assets/props"),
        "the kind chosen asks for a name, in the folder shown");
  static_cast<void>(ui.type("dusk", &draw_assets));
  static_cast<void>(ui.press(ImGuiKey_Enter, &draw_assets));
  static_cast<void>(ui.frame(&draw_assets));
  check(
      std::filesystem::exists("assets/props/dusk.postprofile") &&
          (path_of("dusk.postprofile") == editor_session().selectedAssetPath) &&
          (top_popup() == nullptr),
      "Enter makes it there and selects it");
}

void check_item_menus(EditorUi &ui) {
  struct Offer final {
    const char *name;
    bool opens;
    bool places;
  };
  constexpr Offer kOffers[] = {
      {"level.scene", true, false},       {"rock.mat", true, false},
      {"night.postprofile", true, false}, {"sparks.particles", true, false},
      {"crate.prefab", false, true},      {"hero.gltf", false, true},
      {"alarm.wav", false, false},        {"enemy.lua", false, false},
  };
  show_folder(ui, "");
  for (const Offer &offer : kOffers) {
    const std::string path = path_of(offer.name);
    const std::string menu = open_item_menu(ui, path);
    char what[128] = {};
    std::snprintf(what, sizeof(what), "%s offers what it is for", offer.name);
    check((menu_has(ui, "Open") == offer.opens) &&
              (menu_has(ui, "Place in Scene") == offer.places),
          what);
    std::snprintf(what, sizeof(what), "and %s is selected, with its commands",
                  offer.name);
    check((path == editor_session().selectedAssetPath) &&
              holds(menu, "Show in File Manager") && holds(menu, "Rename...") &&
              holds(menu, "Move To...") && holds(menu, "Copy Reference") &&
              holds(menu, "Find Usages") && !holds(menu, "Go to Folder"),
          what);
    show_folder(ui, "");
  }
  editor_session().playState = PlayState::Playing;
  static_cast<void>(open_item_menu(ui, path_of("crate.prefab")));
  check(menu_has(ui, "Place in Scene") && GImGui->HoveredIdIsDisabled,
        "nothing can be placed while a run plays");
  editor_session().playState = PlayState::Stopped;
}

void check_matches(EditorUi &ui) {
  show_folder(ui, "");
  std::snprintf(browser().filter.query, sizeof(browser().filter.query), "shed");
  static_cast<void>(ui.frame(&draw_assets));
  const std::string shed = path_of("shed.mat");
  static_cast<void>(open_item_menu(ui, shed));
  check(menu_has(ui, "Go to Folder"), "a match offers the folder it is in");
  static_cast<void>(pick(ui, "Go to Folder"));
  check((folder_path("props") == browser().filter.folder) &&
            (browser().filter.query[0] == '\0') &&
            (shed == editor_session().selectedAssetPath),
        "which shows that folder, the match selected");
  browser().filter.typeMask = asset_kind_bit(AssetTypeTag::Material);
  static_cast<void>(ui.frame(&draw_assets));
  static_cast<void>(open_item_menu(ui, shed));
  check(menu_has(ui, "Open") && !menu_has(ui, "Go to Folder"),
        "a type filter lists the folder shown, so there is none to go to");
  show_folder(ui, "");
}

void check_rename_prompt(EditorUi &ui) {
  show_folder(ui, "");
  static_cast<void>(open_item_menu(ui, path_of("rock.mat")));
  check(holds(pick(ui, "Rename..."), "rock.mat"), "Rename asks for a name");
  const ImGuiInputTextState *const field =
      ImGui::GetInputTextState(GImGui->ActiveId);
  check((field != nullptr) && (field->GetSelectionStart() == 0) &&
            (field->GetSelectionEnd() == 4),
        "which starts with the name selected and not its extension");
  static_cast<void>(ui.press(ImGuiKey_Escape, &draw_assets));
  static_cast<void>(ui.press(ImGuiKey_Escape, &draw_assets));
  check((top_popup() == nullptr) && std::filesystem::exists("assets/rock.mat"),
        "Escape leaves the asset as it is");
}

void check_list_view(EditorUi &ui) {
  show_folder(ui, "");
  browser().gridView = false;
  std::string text = ui.frame(&draw_assets);
  check(holds(text, "hero.gltf") && !holds(text, "hero.walk.anim"),
        "in the list too, a model's parts fold under it");
  const std::string model = path_of("hero.gltf");
  const ImVec2 expander = item_at(ui, model, "##expand", ImVec2(4.0F, 6.0F));
  static_cast<void>(ui.click(expander, &draw_assets));
  text = ui.frame(&draw_assets);
  check(holds(text, "hero.mesh") && holds(text, "hero.walk.anim"),
        "until the expander at its row's left opens it");
  static_cast<void>(ui.click(expander, &draw_assets));
  browser().gridView = true;
}

void check_nothing_listed(EditorUi &ui) {
  show_folder(ui, folder_path("empty"));
  check(holds(ui.frame(&draw_assets), "This folder is empty"),
        "a folder with nothing in it says so");
  show_folder(ui, folder_path("cooked"));
  const std::string derived = ui.frame(&draw_assets);
  check(!holds(derived, "This folder is empty") &&
            holds(derived, "listed under the source they were made from") &&
            !holds(derived, "hero.idle.anim"),
        "one whose files open under a source elsewhere says where they are");
  show_folder(ui, folder_path("empty"));
  std::snprintf(browser().filter.query, sizeof(browser().filter.query),
                "zebra");
  check(holds(ui.frame(&draw_assets), "No assets match \"zebra\""),
        "a search with no match names what it searched for");
  show_folder(ui, folder_path("props"));
  browser().filter.typeMask = asset_kind_bit(AssetTypeTag::Texture);
  check(holds(ui.frame(&draw_assets), "No assets of the types shown"),
        "and a type filter says that it hides the rest");
  browser().filter.typeMask = kAssetKindMaskAll;
}

/// How many times `text` holds `part`.
int count_of(const std::string &text, const char *part) {
  int count = 0;
  for (std::size_t at = text.find(part); at != std::string::npos;
       at = text.find(part, at + 1U)) {
    ++count;
  }
  return count;
}

void check_tile_names(EditorUi &ui) {
  show_folder(ui, "");
  const std::string cut =
      ui.rest(tile_at(ui, path_of(kLongName)), &draw_assets);
  check(count_of(cut, kLongName) == 2,
        "a name too long for its tile shows whole on hover");
  const std::string fits =
      ui.rest(tile_at(ui, path_of("rock.mat")), &draw_assets);
  check(count_of(fits, "rock.mat") == 1, "and one that fits is not repeated");
}

void check_ids(EditorUi &ui) {
  for (const bool grid : {true, false}) {
    show_folder(ui, "");
    browser().gridView = grid;
    static_cast<void>(ui.frame(&draw_assets));
    const std::string shared =
        engine::tests::find_shared_ids(panel()->Rect(), [&ui]() {
          static_cast<void>(ui.frame(&draw_assets));
        });
    if (!shared.empty()) {
      std::fprintf(stderr, "items under one id at%s\n", shared.c_str());
    }
    check(shared.empty(), grid ? "every tile and tool has an id of its own"
                               : "and so has every row");
  }
}

/// A model with what its cook made, a mesh and a clip beside it and another
/// clip in a folder of its own: each stamp names the source by its sidecar's
/// GUID, and what it stands for as its assets.
bool write_model() {
  return write_file("assets/hero.gltf", "{}") &&
         write_file("assets/hero.gltf.meta",
                    "{\"schemaVersion\":1,\"guid\":"
                    "\"379c998f-6eb1-4d93-b620-eeca50ff1083\"}") &&
         write_file("assets/hero.mesh", "") &&
         write_file("assets/hero.walk.anim", "") &&
         write_file("assets/hero.mesh.cookstamp",
                    "SCHEMA 5\n"
                    "SOURCE_GUID 379c998f-6eb1-4d93-b620-eeca50ff1083\n"
                    "ASSET 432408a2e33116bc hero.mesh\n"
                    "ASSET e8d6ab7fb39fe763 hero.walk.anim\n") &&
         write_file("assets/cooked/hero.idle.anim", "") &&
         write_file("assets/cooked/hero.idle.anim.cookstamp",
                    "SCHEMA 5\n"
                    "SOURCE_GUID 379c998f-6eb1-4d93-b620-eeca50ff1083\n"
                    "ASSET 0000000000000001 hero.idle.anim\n");
}

bool write_project() {
  bool written = write_model();
  for (const char *name : {"level.scene", "rock.mat", "night.postprofile",
                           "sparks.particles", "crate.prefab", "alarm.wav",
                           "enemy.lua", kLongName, "props/shed.mat"}) {
    written = written && write_file(std::string("assets/") + name, "{}");
  }
  std::error_code ec{};
  return written && std::filesystem::create_directory("assets/empty", ec);
}

} // namespace

int main() {
  engine::tests::ScratchProject project("engine_asset_menus_test_wd");
  if (!project.ready() || !write_project() || !rebuild_asset_index()) {
    return 2;
  }
  {
    EditorUi ui(1280.0F, 720.0F);
    static_cast<void>(ui.frame(&draw_assets));
    static_cast<void>(ui.frame(&draw_assets));
    check_create_button(ui);
    check_item_menus(ui);
    check_matches(ui);
    check_rename_prompt(ui);
    check_list_view(ui);
    check_nothing_listed(ui);
    check_tile_names(ui);
    check_ids(ui);
  }
  asset_index_reset();
  return g_tests.finish("editor_asset_menus");
}
