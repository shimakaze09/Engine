// Verifies that an asset chosen away from its row in the Assets panel is
// the one that row then shows selected, on a project a headless engine has
// open, through the production panels on headless ImGui frames:
// - a material created in a folder through the panel's own name prompt;
// - on a double-click of its line in the Log, an asset named by its project
//   path, a script a Lua error names by its path on disk, a mesh cooked
//   from a model, and an asset at the root. The Assets panel leaves its
//   search, stops hiding the asset's type, goes to the folder it is in and
//   opens the model a mesh is part of; where it already is in that folder
//   its history gains no step.
// A line that names no asset of the project selects nothing and says so.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include "editor_asset_index.h"
#include "editor_console_capture.h"
#include "editor_panels_assets.h"
#include "editor_panels_console.h"
#include "editor_panels_inspector.h"
#include "editor_session.h"
#include "editor_theme.h"
#include "engine/core/logging.h"
#include "engine/engine.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/scripting/scripting.h"
#include "scripting_test_hooks.h"

#include "../asset_root.h"
#include "../test_harness.h"

namespace {

namespace fs = std::filesystem;
using namespace engine::editor;

engine::tests::TestContext g_tests{};

constexpr const char *kProject = "editor_asset_selection_project";
constexpr const char *kStateFolder = "editor_asset_selection_state";

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

bool write_text(const fs::path &path, const std::string &text) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << text;
  out.close();
  return out.good();
}

/// Writes `text` at `path` in the project, with a sidecar holding `guid`.
bool write_asset(const char *path, const std::string &text, const char *guid) {
  const std::string file = std::string(kProject) + "/" + path;
  return write_text(file, text) &&
         write_text(file + ".meta",
                    std::string("{\"schemaVersion\":1,\"guid\":\"") + guid +
                        "\"}\n");
}

/// Writes the project: a material in looks/, a script that raises an error
/// in scripts/, and at the root a model with the mesh its cook made, which
/// the stamp beside the mesh records.
bool write_project() {
  constexpr const char *kHeroGuid = "379c998f-6eb1-4d93-b620-eeca50ff1083";
  std::error_code ec{};
  fs::remove_all(kProject, ec);
  fs::remove_all(kStateFolder, ec);
  const fs::path root(kProject);
  fs::create_directories(root / "looks", ec);
  fs::create_directories(root / "scripts", ec);
  return !ec &&
         write_asset("looks/base.mat", "{\"version\": 4}\n",
                     "0c4b7a52-93e1-4d0f-8a6b-1f2e3d4c5b6a") &&
         write_asset("scripts/enemy.lua", "error(\"no target\")\n",
                     "5d1e8f30-27ab-4c69-9f04-6b7a8c9d0e1f") &&
         write_asset("hero.gltf", "{}", kHeroGuid) &&
         write_text(root / "hero.mesh", "cooked") &&
         write_text(root / "hero.mesh.cookstamp",
                    std::string("SCHEMA 5\nSOURCE_GUID ") + kHeroGuid +
                        "\nASSET 432408a2e33116bc hero.mesh\n");
}

/// Draws one frame of the panel `draw` draws and returns its text.
std::string frame(void (*draw)() noexcept) {
  ImGui::NewFrame();
  ImGui::LogToBuffer();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(700.0F, 500.0F));
  draw();
  const std::string text = GImGui->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::Render();
  return text;
}

/// Presses and releases `button` at `at` over the panel `draw` draws,
/// `times` in a row, then draws it once more.
void click(void (*draw)() noexcept, ImVec2 at, ImGuiMouseButton button,
           int times = 1) {
  ImGuiIO &io = ImGui::GetIO();
  io.AddMousePosEvent(at.x, at.y);
  static_cast<void>(frame(draw));
  for (int press = 0; press < times; ++press) {
    io.AddMouseButtonEvent(button, true);
    static_cast<void>(frame(draw));
    io.AddMouseButtonEvent(button, false);
    static_cast<void>(frame(draw));
  }
  static_cast<void>(frame(draw));
}

/// The region of `panel` whose name holds `id`, or null.
const ImGuiWindow *region(const char *panel, const char *id) {
  const ImGuiWindow *const window = ImGui::FindWindowByName(panel);
  for (const ImGuiWindow *child : GImGui->Windows) {
    if ((window != nullptr) && (child->ParentWindow == window) &&
        (std::strstr(child->Name, id) != nullptr)) {
      return child;
    }
  }
  return nullptr;
}

/// Moves the mouse down the Assets panel's menu opened last until it is on
/// the item `label` names, and returns where that is; (-1, -1) when no menu
/// is open or it has no such item.
ImVec2 point_at_menu_item(const char *label) {
  const ImGuiContext &g = *GImGui;
  if (g.OpenPopupStack.empty() || (g.OpenPopupStack.back().Window == nullptr)) {
    return ImVec2(-1.0F, -1.0F);
  }
  ImGuiWindow *const menu = g.OpenPopupStack.back().Window;
  const ImRect rows = menu->Rect();
  const float x = rows.Min.x + (rows.GetWidth() * 0.3F);
  // Finer than half a row, so no item is stepped over.
  const float step = ImGui::GetFontSize() * 0.4F;
  for (float y = rows.Min.y + step; y < rows.Max.y; y += step) {
    ImGui::GetIO().AddMousePosEvent(x, y);
    static_cast<void>(frame(&draw_asset_browser_panel));
    if (g.HoveredId == menu->GetID(label)) {
      return ImVec2(x, y);
    }
  }
  return ImVec2(-1.0F, -1.0F);
}

/// The entry the index lists for the asset at `virtualPath`, or null.
const AssetIndexEntry *listed(const char *virtualPath) {
  for (std::size_t i = 0U; i < asset_index_count(); ++i) {
    const AssetIndexEntry *entry = asset_index_entry(i);
    if (std::strcmp(entry->virtualPath, virtualPath) == 0) {
      return entry;
    }
  }
  return nullptr;
}

/// Whether the Assets panel shows the asset at `virtualPath` and it is the
/// one selected, compared as the panel compares it with its row.
bool selected_in_panel(const char *virtualPath) {
  const AssetIndexEntry *entry = listed(virtualPath);
  if (entry == nullptr) {
    std::fprintf(stderr, "not listed: %s\n", virtualPath);
    return false;
  }
  const char *selected = editor_session().selectedAssetPath;
  const bool shown =
      frame(&draw_asset_browser_panel).find(entry->name) != std::string::npos;
  if (!shown || (std::strcmp(selected, entry->osPath) != 0)) {
    std::fprintf(stderr, "'%s' is %s; selected '%s'\n", entry->osPath,
                 shown ? "shown" : "not shown", selected);
    return false;
  }
  return true;
}

/// Whether the Inspector shows the asset at `virtualPath`: its path in the
/// project, and the labels it keeps only for an asset the project lists.
bool inspected(const char *virtualPath) {
  const std::string text = frame(&draw_inspector_panel);
  return (text.find(virtualPath) != std::string::npos) &&
         (text.find("Labels") != std::string::npos);
}

/// Creates a material named Fresh in the folder the panel lists: Create,
/// Material... in the empty space's menu, then its name and Enter.
void create_through_prompt() {
  static_cast<void>(frame(&draw_asset_browser_panel));
  const ImGuiWindow *panel = ImGui::FindWindowByName(kAssetsWindow);
  if (panel == nullptr) {
    return;
  }
  click(&draw_asset_browser_panel,
        ImVec2(panel->Pos.x + (panel->Size.x * 0.5F),
               panel->Pos.y + panel->Size.y - 20.0F),
        ImGuiMouseButton_Right);
  ImGuiIO &io = ImGui::GetIO();
  static_cast<void>(point_at_menu_item("Create"));
  for (int i = 0; i < 4; ++i) {
    static_cast<void>(frame(&draw_asset_browser_panel));
  }
  // The submenu beside it is the menu opened last now.
  click(&draw_asset_browser_panel, point_at_menu_item("Material..."),
        ImGuiMouseButton_Left);
  io.AddInputCharactersUTF8("Fresh");
  static_cast<void>(frame(&draw_asset_browser_panel));
  io.AddKeyEvent(ImGuiKey_Enter, true);
  static_cast<void>(frame(&draw_asset_browser_panel));
  io.AddKeyEvent(ImGuiKey_Enter, false);
  static_cast<void>(frame(&draw_asset_browser_panel));
}

void check_created() {
  const AssetIndexEntry *base = listed("assets/looks/base.mat");
  if (base == nullptr) {
    g_tests.fail("the project's material is listed");
    return;
  }
  content_browser_navigate(base->folder);
  create_through_prompt();
  check(selected_in_panel("assets/looks/Fresh.mat"),
        "a material created in a folder is the one the panel selects");
  check(inspected("assets/looks/Fresh.mat"),
        "and the Inspector shows its labels");
}

/// Shows the Assets panel's root with nothing selected and an empty Log,
/// long enough after the last click for the next to begin a double-click.
void start_over() {
  content_browser_navigate("");
  select_asset("");
  console_capture_clear();
  ImGuiIO &io = ImGui::GetIO();
  const float step = io.DeltaTime;
  io.DeltaTime = io.MouseDoubleClickTime * 2.0F;
  static_cast<void>(frame(&draw_console_panel));
  io.DeltaTime = step;
}

/// Double-clicks the Log's first line.
void open_log_line() {
  static_cast<void>(frame(&draw_console_panel));
  const ImGuiWindow *lines = region(kLogWindow, "##ConsoleScroll");
  if (lines == nullptr) {
    g_tests.fail("the Log draws its lines");
    return;
  }
  click(&draw_console_panel,
        ImVec2(lines->Pos.x + 60.0F,
               lines->Pos.y + (ImGui::GetFrameHeight() * 0.5F)),
        ImGuiMouseButton_Left, 2);
}

/// Starts over with the Assets panel searching for `query`.
void start_searching(const char *query) {
  start_over();
  AssetFilterState &filter = editor_session().contentBrowser.filter;
  std::snprintf(filter.query, sizeof(filter.query), "%s", query);
}

/// Logs an error about the file at `path`, as every asset loader logs one,
/// and double-clicks it.
void open_error_about(const char *path) {
  engine::core::log_path_diagnostic(engine::core::LogLevel::Error, "test", path,
                                    "a test reason");
  open_log_line();
}

void check_log_lines() {
  start_over();
  open_error_about("assets/looks/base.mat");
  check(selected_in_panel("assets/looks/base.mat"),
        "a line naming an asset by its project path selects it in the folder "
        "it is in");
  check(inspected("assets/looks/base.mat"),
        "and the Inspector shows that asset");

  start_searching("base");
  editor_session().contentBrowser.filter.typeMask &=
      ~asset_kind_bit(engine::content::AssetTypeTag::Script);
  static_cast<void>(engine::scripting::load_script("assets/scripts/enemy.lua"));
  open_log_line();
  check(selected_in_panel("assets/scripts/enemy.lua"),
        "a Lua error selects its script, though the panel was searching for "
        "something else and hiding scripts");

  start_over();
  open_error_about("assets/hero.mesh");
  check(selected_in_panel("assets/hero.mesh"),
        "a cooked mesh is selected in the model it is part of");

  start_searching("base");
  const ContentBrowserNavHistory &history =
      editor_session().contentBrowser.navHistory;
  const std::size_t step = history.position;
  open_error_about("assets/hero.gltf");
  check(selected_in_panel("assets/hero.gltf") && (history.position == step),
        "an asset in the folder the panel was searching from is shown there, "
        "and Back gains no step");
}

/// Files outside the project, and one the project no longer has.
void check_unlisted_lines() {
  for (const char *path : {"notes/elsewhere.txt", "../../elsewhere.mat",
                           "assets/looks/gone.mat"}) {
    start_over();
    open_error_about(path);
    ConsoleEntry said{};
    const std::string expected =
        std::string("the project lists no asset at ") + path;
    check((editor_session().selectedAssetPath[0] == '\0') &&
              console_capture_get_entry(1U, &said) &&
              (expected == said.message),
          (std::string("a line naming ") + path +
           " selects nothing, and the Log says why")
              .c_str());
  }
}

void begin_imgui() {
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
}

void run_checks() {
  // The panel's own state goes beside the project, not to the developer's.
  content_browser_state_set_directory_override_for_tests(kStateFolder);
  content_browser_state_reset();
  console_capture_initialize();
  begin_imgui();
  check(rebuild_asset_index(), "index the project");
  check_created();
  check_log_lines();
  check_unlisted_lines();
  ImGui::DestroyContext();
  console_capture_shutdown();
  content_browser_state_reset();
  content_browser_state_set_directory_override_for_tests("");
}

} // namespace

int main() {
  if (!write_project()) {
    g_tests.fail("write the project");
    return g_tests.finish("editor asset selection tests");
  }
  // The panels are drawn here on their own. The editor's bridge, which its
  // library registers, would open the editor itself, and a headless run has
  // no render device for it to draw with.
  engine::runtime::set_editor_bridge(nullptr);
  engine::EngineConfig config{};
  config.core.platform.headless = true;
  config.assetMount = "assets";
  config.assetRoot = kProject;
  const std::string engineRoot = engine::tests::engine_root_path();
  config.engineRoot = engineRoot.c_str();
  config.editorAssetRoot = kProject;
  config.editorScenePath = "editor_asset_selection_missing.scene";
  if (!engine::bootstrap(config)) {
    g_tests.fail("bootstrap");
  } else {
    // The pipeline brings the asset service a new material is written by.
    engine::EnginePipeline pipeline;
    if (!pipeline.initialize(0U)) {
      g_tests.fail("initialize the pipeline");
    } else {
      run_checks();
    }
    pipeline.teardown();
    engine::shutdown();
  }
  std::error_code ec{};
  fs::remove_all(kProject, ec);
  fs::remove_all(kStateFolder, ec);
  return g_tests.finish("editor asset selection tests");
}
