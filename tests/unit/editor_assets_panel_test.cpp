// Verifies the Assets panel's Facet toolbar and rows on a scratch project,
// through the production panel on headless ImGui frames: a folder lists
// its subfolders and assets by name, whatever their letter case and the order
// the file system has them in (#1637), each with its symbol rather than a
// "[Folder]" or "[Mesh]" prefix; the path reads "Assets / props" inside a
// folder and its "Assets" button goes back to the root; Back and Forward
// retrace the history and are disabled where there is none; the type
// filter button opens the type list; a search lists a match from any
// folder with the folder it lives in; and the grid's tiles, its default
// view, select on a click and open a folder on a double-click, while the
// view button switches to the list and back. A selected asset clears the
// entity selection and is shown in the Inspector, with its project path,
// never under the panel's tiles; the Inspector offers a Reimport for a
// source the asset packer cooks, a model or a surface, and for no other
// asset. A model's cooked parts, which its cook stamp names, fold under
// its tile until its expander opens it. The panel never scrolls as a
// whole: rows that fit show no scroll bar, and rows taller than it scroll
// under its toolbar. The prompt that moves an asset names its folder by its
// path in the project and lists the project's folders to pick another from.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

#include "../test_harness.h"
#include "editor_asset_index.h"
#include "editor_asset_move.h"
#include "editor_panels_assets.h"
#include "editor_panels_inspector.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"

namespace {

namespace fs = std::filesystem;
using namespace engine::editor;

engine::tests::TestContext g_tests;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

/// Draws one Inspector frame and returns the text it rendered.
std::string inspector_frame() noexcept {
  ImGui::NewFrame();
  ImGui::LogToBuffer();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(420.0F, 600.0F));
  draw_inspector_panel();
  const std::string text = GImGui->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::Render();
  return text;
}

/// Draws one frame of the panel, `height` pixels tall, and returns the
/// text it rendered.
std::string frame(float height = 400.0F) noexcept {
  ImGui::NewFrame();
  ImGui::LogToBuffer();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(760.0F, height));
  draw_asset_browser_panel();
  const std::string text = GImGui->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::Render();
  return text;
}

/// The region under the panel's toolbar that its rows scroll in, or null.
ImGuiWindow *rows_region() noexcept {
  ImGuiWindow *panel = ImGui::FindWindowByName(kAssetsWindow);
  for (ImGuiWindow *window : GImGui->Windows) {
    if ((panel != nullptr) && (window->ParentWindow == panel) &&
        (std::strstr(window->Name, "##AssetsScroll") != nullptr)) {
      return window;
    }
  }
  return nullptr;
}

bool has(const std::string &text, const char *item) noexcept {
  return text.find(item) != std::string::npos;
}

/// Where the toolbar's item `id` is, found by hovering along the toolbar
/// row's middle; (-1, -1) when no point hovers it.
ImVec2 find_on_toolbar(const char *id) noexcept {
  ImGuiWindow *window = ImGui::FindWindowByName(kAssetsWindow);
  if (window == nullptr) {
    return ImVec2(-1.0F, -1.0F);
  }
  const ImGuiID target = ImGui::GetIDWithSeed(id, nullptr, window->ID);
  const float y =
      window->ContentRegionRect.Min.y + (ImGui::GetFrameHeight() * 0.5F);
  for (float x = window->Pos.x; x < window->Pos.x + window->Size.x;
       x += 4.0F) {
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

bool write_file(const fs::path &path, const char *text = "{}") {
  std::ofstream out(path, std::ios::binary);
  out << text;
  return static_cast<bool>(out);
}

/// A model source with what its cook made beside it: the stamp names the
/// source by its sidecar's GUID, the mesh and the clip as its assets, and
/// the buffer as a file it read; and the journal a later cook left when it
/// stopped.
bool write_hero_model() {
  const fs::path assets("assets");
  return write_file(assets / "hero.gltf") &&
         write_file(assets / "hero.gltf.meta",
                    "{\"schemaVersion\":1,\"guid\":"
                    "\"379c998f-6eb1-4d93-b620-eeca50ff1083\"}") &&
         write_file(assets / "hero.bin") && write_file(assets / "hero.mesh") &&
         write_file(assets / "hero.mesh.hull") &&
         write_file(assets / "hero.walk.anim") &&
         write_file(assets / "hero.mesh.cookjournal") &&
         write_file(assets / "hero.mesh.cookstamp",
                    "SCHEMA 5\n"
                    "SOURCE_GUID 379c998f-6eb1-4d93-b620-eeca50ff1083\n"
                    "DEP_HASH 9483021311390001 hero.bin\n"
                    "ASSET 432408a2e33116bc hero.mesh\n"
                    "OUTPUT ae6998885c9dd1bf hero.mesh.hull\n"
                    "ASSET e8d6ab7fb39fe763 hero.walk.anim\n");
}

const char *folder() noexcept {
  return editor_session().contentBrowser.filter.folder;
}

void check_rows() noexcept {
  const std::string root = frame();
  check(has(root, "props") && !has(root, "[Folder]"),
        "a folder row shows its name, its symbol standing for the kind");
  const std::string props =
      (fs::path(asset_index_root_folder()) / "props").generic_string();
  content_browser_navigate(props.c_str());
  const std::string inside = frame();
  check(has(inside, "rock.gltf") && !has(inside, "[Mesh]"),
        "an asset row shows its name without a type prefix");
  check(has(inside, "Assets") && has(inside, "props"),
        "inside a folder the path reads Assets / props");
}

/// EXPECTATION (#1637): folders and assets come by name. On base assets came
/// as the file system has them, which on Linux and macOS is in no order, and on
/// Windows with '_' after the letters; and folders in capitals came first.
void check_order() noexcept {
  const char *const names[] = {"bark",       "Moss",      "wood",    "clay.mat",
                               "rock_b.mat", "rocka.mat", "Sand.mat"};
  const fs::path order = fs::path("assets") / "order";
  std::error_code ec{};
  bool ready = fs::create_directories(order, ec);
  // The last first, for a file system that lists them as they were made.
  for (std::size_t i = std::size(names); i-- > 0U;) {
    const fs::path path = order / names[i];
    ready = (path.has_extension() ? write_file(path)
                                  : fs::create_directories(path, ec)) &&
            ready;
  }
  check(ready && rebuild_asset_index(), "folders and files are made");
  content_browser_navigate(order.generic_string().c_str());
  const std::string listed = frame();
  std::size_t at = 0U;
  for (const char *name : names) {
    at = listed.find(name, at);
    check(at != std::string::npos, "each is listed after the ones before it");
  }
}

/// A session that starts in a remembered folder, with no history yet, still
/// steps to the root from the Assets button, and back again.
void check_restored_folder(const std::string &props) noexcept {
  ContentBrowserState &browser = editor_session().contentBrowser;
  browser.navHistory = ContentBrowserNavHistory{};
  std::snprintf(browser.filter.folder, sizeof(browser.filter.folder), "%s",
                props.c_str());
  static_cast<void>(frame());
  click(find_on_toolbar("Assets"));
  check(folder()[0] == '\0',
        "the Assets button goes to the root from a restored folder");
  click(find_on_toolbar("##back"));
  check(props == folder(), "and Back returns to the restored folder");
}

void check_navigation() noexcept {
  const ImVec2 assets = find_on_toolbar("Assets");
  check(assets.x >= 0.0F, "the path's Assets button is on the toolbar");
  click(assets);
  check(folder()[0] == '\0', "the Assets button goes back to the root");
  click(find_on_toolbar("##back"));
  check(std::strstr(folder(), "props") != nullptr,
        "Back returns to the folder before");
  click(find_on_toolbar("##forward"));
  check(folder()[0] == '\0', "Forward goes where Back came from");
  static_cast<void>(frame());
  ImGui::GetIO().AddMousePosEvent(find_on_toolbar("##forward").x,
                                  find_on_toolbar("##forward").y);
  static_cast<void>(frame());
  check(GImGui->HoveredIdIsDisabled,
        "Forward is disabled at the end of the history");
  std::string props;
  for (const std::string &child :
       editor_session().contentBrowser.childFolderCache.children) {
    if (fs::path(child).filename() == "props") {
      props = child;
    }
  }
  check_restored_folder(props);
}

void check_filter() noexcept {
  click(find_on_toolbar("##type_filter"));
  static_cast<void>(frame());
  check(ImGui::IsPopupOpen("asset_type_filter", ImGuiPopupFlags_AnyPopupId),
        "the filter button opens the asset type list");
  ImGui::ClosePopupsExceptModals();
  static_cast<void>(frame());
}

/// Where the item `id`, pushed under `scope`, lies in the panel, found by
/// hovering every point a few pixels apart; (-1, -1) when none hovers it.
ImVec2 find_in_panel(const char *scope, const char *id,
                     float step = 24.0F) noexcept {
  ImGuiWindow *window = ImGui::FindWindowByName(kAssetsWindow);
  if (window == nullptr) {
    return ImVec2(-1.0F, -1.0F);
  }
  // The rows sit in the region under the toolbar, whose ID seeds theirs.
  const ImGuiWindow *rows = rows_region();
  if (rows == nullptr) {
    return ImVec2(-1.0F, -1.0F);
  }
  const ImGuiID target = ImGui::GetIDWithSeed(
      id, nullptr, ImGui::GetIDWithSeed(scope, nullptr, rows->ID));
  for (float y = window->ContentRegionRect.Min.y;
       y < window->Pos.y + window->Size.y; y += 8.0F) {
    for (float x = window->Pos.x; x < window->Pos.x + window->Size.x;
         x += step) {
      ImGui::GetIO().AddMousePosEvent(x, y);
      static_cast<void>(frame());
      if (GImGui->HoveredId == target) {
        return ImVec2(x, y);
      }
    }
  }
  return ImVec2(-1.0F, -1.0F);
}

/// The index's OS path of the entry named `name`; "" when none is.
std::string indexed_path(const char *name) noexcept {
  for (std::size_t i = 0U; i < asset_index_count(); ++i) {
    const AssetIndexEntry *entry = asset_index_entry(i);
    if (std::strcmp(entry->name, name) == 0) {
      return entry->osPath;
    }
  }
  return std::string();
}

/// A model's cooked parts fold under it: its stamp names the mesh and the
/// clip it made and the buffer it read, so they are not tiles of their own
/// until the model's expander opens it, and its hull is never one.
void check_parts() noexcept {
  ContentBrowserState &browser = editor_session().contentBrowser;
  browser.filter.folder[0] = '\0';
  const std::string closed = frame();
  check(has(closed, "hero.gltf") && !has(closed, "hero.mesh") &&
            !has(closed, "hero.walk.anim") && !has(closed, "hero.bin"),
        "a model's cooked mesh, clip and buffer fold under it");
  check(!has(closed, "hero.mesh.hull"), "a mesh's cooked hull is hidden");
  check(!has(closed, "hero.mesh.cookjournal"), "and so is a cook's journal");
  const std::string model = indexed_path("hero.gltf");
  const ImVec2 expander = find_in_panel(model.c_str(), "##expand", 4.0F);
  check(expander.x >= 0.0F, "the model's tile has an expander");
  click(expander);
  const std::string open = frame();
  check(has(open, "hero.mesh") && has(open, "hero.walk.anim") &&
            has(open, "hero.bin"),
        "its expander shows the parts after it");
  check(editor_session().selectedAssetPath[0] == '\0' ||
            std::strcmp(editor_session().selectedAssetPath, model.c_str()) !=
                0,
        "the expander opens the model without selecting it");
  click(find_in_panel(model.c_str(), "##expand", 4.0F));
  check(!has(frame(), "hero.walk.anim"), "and hides them again");
  std::snprintf(browser.filter.query, sizeof(browser.filter.query), "hero");
  check(has(frame(), "hero.walk.anim"), "a search lists a part flat");
  browser.filter.query[0] = '\0';
  browser.filter.typeMask =
      asset_kind_bit(engine::content::AssetTypeTag::Animation);
  check(has(frame(), "hero.walk.anim"),
        "a type filter lists a part flat, though its model is filtered out");
  browser.filter.typeMask = kAssetKindMaskAll;
}

void check_grid() noexcept {
  ContentBrowserState &browser = editor_session().contentBrowser;
  browser.filter.folder[0] = '\0';
  check(browser.gridView, "the grid is the default view");
  static_cast<void>(frame());
  // The folder as the panel keeps it, whose spelling is the platform's.
  std::string props;
  for (const std::string &child : browser.childFolderCache.children) {
    if (fs::path(child).filename() == "props") {
      props = child;
    }
  }
  const ImVec2 tile = find_in_panel(props.c_str(), "##tile");
  check(tile.x >= 0.0F, "a folder is a tile in the grid");
  select_entity(engine::runtime::Entity{3U, 1U}, false);
  click(tile);
  check(std::strcmp(editor_session().selectedAssetPath, props.c_str()) == 0,
        "a click on a tile selects it");
  check(editor_session().selectedEntityCount == 0U,
        "selecting an asset clears the entity selection, as Unity's one "
        "selection does");
  const std::string panel = frame();
  check(!has(panel, "Selected:") && !has(panel, "Import Settings"),
        "the Assets panel draws no details under its tiles");
  const std::string inspector = inspector_frame();
  check(has(inspector, "props") && has(inspector, "assets/props") &&
            has(inspector, "Folder Import Settings"),
        "the Inspector shows the selected folder: its name, its project "
        "path and its import settings");
  check(!has(inspector, "engine_assets_panel_test_wd"),
        "the Inspector names the project path, never the disk path");
  select_entity(engine::runtime::Entity{3U, 1U}, false);
  check(editor_session().selectedAssetPath[0] == '\0',
        "selecting an entity clears the asset selection");
  select_asset(props.c_str());
  ImGuiIO &io = ImGui::GetIO();
  io.AddMousePosEvent(tile.x, tile.y);
  static_cast<void>(frame());
  for (int press = 0; press < 2; ++press) {
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    static_cast<void>(frame());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    static_cast<void>(frame());
  }
  check(std::strstr(folder(), "props") != nullptr,
        "a double-click on a folder's tile opens it");
  const std::string inside = frame();
  check(has(inside, "rock.gltf"), "the folder's tiles name its assets");
  click(find_on_toolbar("##grid_view"));
  check(!browser.gridView && has(frame(), "rock.gltf"),
        "the view button switches to the list, which names them too");
  click(find_on_toolbar("##grid_view"));
  check(browser.gridView, "and back to the grid");
}

/// The panel never scrolls as a whole: rows taller than it scroll in the
/// region under the toolbar, and rows that fit show no scroll bar at all.
void check_fits() noexcept {
  editor_session().contentBrowser.filter.folder[0] = '\0';
  static_cast<void>(frame(400.0F));
  static_cast<void>(frame(400.0F));
  ImGuiWindow *window = ImGui::FindWindowByName(kAssetsWindow);
  ImGuiWindow *rows = rows_region();
  check((window != nullptr) && (rows != nullptr) && !window->ScrollbarY &&
            !rows->ScrollbarY,
        "rows that fit show no scroll bar");
  static_cast<void>(frame(90.0F));
  static_cast<void>(frame(90.0F));
  check((window != nullptr) && (rows != nullptr) && !window->ScrollbarY &&
            (window->ScrollMax.y == 0.0F) && rows->ScrollbarY,
        "rows taller than the panel scroll under its toolbar, and the panel "
        "itself does not");
  static_cast<void>(frame());
}

/// Selects the asset at OS path `path` and returns what the Inspector
/// shows for it.
std::string inspected(const char *path) noexcept {
  select_asset(path);
  return inspector_frame();
}

void check_reimport_row() {
  if (!write_file(fs::path("assets") / "glow.surface",
                  "ENGINE_PARAM_FLOAT(u_glow, 0.5);\n")) {
    g_tests.fail("write a surface");
    return;
  }
  const std::string surface = inspected("assets/glow.surface");
  check(has(surface, "assets/glow.surface") && has(surface, "Reimport"),
        "a surface has a Reimport button");
  check(has(inspected("assets/props/rock.gltf"), "Reimport"),
        "a model has one");
  const std::string material = inspected("assets/ground.mat");
  check(has(material, "assets/ground.mat") && !has(material, "Reimport"),
        "a material, which is not cooked, has none");
}

/// Where the first row of the move prompt's folder list, the asset root's,
/// can be clicked; (-1, -1) while the list is not shown.
ImVec2 first_folder_row() noexcept {
  for (const ImGuiWindow *window : GImGui->Windows) {
    if (window->Active && (std::strstr(window->Name, "##folders") != nullptr)) {
      return ImVec2(window->Pos.x + 60.0F, window->Pos.y + 8.0F);
    }
  }
  return ImVec2(-1.0F, -1.0F);
}

void check_move_prompt() noexcept {
  AssetMovePrompt &prompt = editor_session().contentBrowser.movePrompt;
  open_asset_move_prompt(&prompt, "assets/ground.mat");
  check(std::strcmp(prompt.folder, "assets") == 0,
        "an asset at the root is in the project's assets folder");
  open_asset_move_prompt(&prompt, "assets/props/rock.gltf");
  check(std::strcmp(prompt.folder, "assets/props") == 0,
        "a move starts from the asset's folder, by its project path");
  for (int i = 0; i < 3; ++i) {
    static_cast<void>(frame());
  }
  check(has(frame(), "Move rock.gltf"), "the prompt says what it moves");
  click(first_folder_row());
  check(std::strcmp(prompt.folder, "assets") == 0,
        "a click on a listed folder picks it");
  ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
  static_cast<void>(frame());
  ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
  static_cast<void>(frame());
  check((first_folder_row().x < 0.0F) &&
            fs::exists(fs::path("assets") / "props" / "rock.gltf"),
        "Escape closes the prompt and moves nothing");
}

void check_search() noexcept {
  ContentBrowserState &browser = editor_session().contentBrowser;
  std::snprintf(browser.filter.query, sizeof(browser.filter.query), "rock");
  const std::string found = frame();
  check(has(found, "rock.gltf") && has(found, "in "),
        "a search lists a match with the folder it lives in");
  browser.filter.query[0] = '\0';
}

} // namespace

int main() {
  constexpr const char *kWorkDir = "engine_assets_panel_test_wd";
  std::error_code ec{};
  const fs::path previous = fs::current_path(ec);
  fs::remove_all(kWorkDir, ec);
  fs::create_directories(fs::path(kWorkDir) / "assets" / "props", ec);
  fs::current_path(kWorkDir, ec);
  if (ec || !write_file(fs::path("assets") / "props" / "rock.gltf") ||
      !write_file(fs::path("assets") / "ground.mat") ||
      !write_hero_model() ||
      !engine::core::initialize_logging() ||
      !engine::core::initialize_cvars() ||
      !engine::core::initialize_vfs() ||
      !engine::core::mount("assets", "assets")) {
    return 2;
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
  register_editor_theme();
  paint_editor_theme();
  static_cast<void>(rebuild_asset_index());
  static_cast<void>(frame());

  check_rows();
  check_navigation();
  check_filter();
  check_search();
  check_grid();
  check_parts();
  check_fits();
  check_reimport_row();
  check_move_prompt();
  check_order();

  ImGui::DestroyContext();
  asset_index_reset();
  engine::core::shutdown_vfs();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  fs::current_path(previous, ec);
  fs::remove_all(kWorkDir, ec);
  return g_tests.finish("editor_assets_panel");
}
