// Verifies the project hub over an engine running with no project: a
// project is shown under its document's stem or its directory's name; a
// path that opens no project is refused with the reason and its detail in
// the hub and requests no switch, and the modal that shows it while a
// project is open names it until acknowledged; a document the codec
// refuses shows the codec's reason; a listed project that is gone stays
// listed and is marked missing until removed; creating a project from the
// engine's template lists it by its .project document and requests the switch
// to it; a project opened by its directory is listed by its document, once; a
// name the document refuses creates nothing; the hub draws its title,
// actions and every recent project, which its search narrows; a click on a
// project's row opens it, unless it is gone, and its menu takes it off the
// list; the hub's Preferences page is the Preferences window's; and its
// first frame lies under a title bar drawn in the same one.

#if defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) &&        \
    !defined(__PRFCHWINTRIN_H)
#define __PRFCHWINTRIN_H // NOLINT(bugprone-reserved-identifier)
#endif

#include "imgui.h"
#include "imgui_internal.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include "../asset_root.h"
#include "../test_harness.h"
#include "../user_data_folder.h"
#include "editor_project_hub.h"
#include "engine/core/logging.h"
#include "engine/engine.h"
#include "engine/project.h"
#include "engine/runtime/editor_bridge.h"

namespace {

namespace fs = std::filesystem;
using namespace engine::editor;

engine::tests::TestContext g_tests;

/// The pending switch, taken: its path, or "(none)" when none is pending.
std::string take_switch() {
  char path[engine::kProjectOsPathCapacity] = {};
  bool toHub = false;
  if (!engine::take_project_switch(path, sizeof(path), &toHub)) {
    return "(none)";
  }
  return path;
}

std::string name_of(const char *path) {
  char name[64] = {};
  return project_display_name(path, name, sizeof(name)) ? name : "(refused)";
}

/// Draws one hub frame and returns what it rendered as text.
std::string hub_frame() {
  ImGui::NewFrame();
  ImGui::LogToBuffer();
  draw_project_hub();
  std::string text = GImGui->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::Render();
  return text;
}

/// The line the hub draws now that holds `part`, from `part` on; "" when
/// it draws none.
std::string hub_line(const char *part) {
  const std::string text = hub_frame();
  const std::size_t at = text.find(part);
  return (at == std::string::npos) ? std::string{}
                                   : text.substr(at, text.find('\n', at) - at);
}

/// The hub's very first frame, under a bar drawn in the same frame, as the
/// editor's own title bar is: a hub placed by the frame before, which had no
/// bar, would lie under it.
void check_first_frame() {
  constexpr float kBar = 35.0F;
  ImGui::NewFrame();
  static_cast<void>(ImGui::BeginViewportSideBar(
      "##bar", ImGui::GetMainViewport(), ImGuiDir_Up, kBar,
      ImGuiWindowFlags_NoDecoration));
  ImGui::End();
  draw_project_hub();
  const ImGuiWindow *const hub = ImGui::FindWindowByName(kProjectHubWindow);
  g_tests.check((hub != nullptr) && (hub->Pos.y == kBar) &&
                    (hub->Size.y == ImGui::GetIO().DisplaySize.y - kBar),
                "the hub's first frame lies under the title bar");
  ImGui::Render();
}

/// Draws one frame of the failed-open modal and returns what it rendered.
std::string error_popup_frame() {
  ImGui::NewFrame();
  ImGui::LogToBuffer();
  draw_project_open_error_popup();
  std::string text = GImGui->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::Render();
  return text;
}

/// Whether `window` is the hub's child window `child`, one inside it, or a
/// child of that name inside another.
bool is_hub_child(const ImGuiWindow *window, const std::string &child) {
  const std::string name = window->Name;
  const std::string prefix = std::string(kProjectHubWindow) + "/";
  const std::size_t last = name.rfind('/');
  return (name.compare(0U, prefix.size() + child.size(), prefix + child) ==
          0) ||
         ((name.compare(0U, prefix.size(), prefix) == 0) &&
          (name.compare(last + 1U, child.size(), child) == 0));
}

/// Where the hub's item `id`, in its child window named from `child`, is,
/// found by hovering across the child; (-1, -1) when nothing there hovers
/// it. An item of a project's row is found by the row's index as well.
ImVec2 find_in_hub(const char *child, const char *id, int row = -1) {
  for (ImGuiWindow *window : GImGui->Windows) {
    if (!is_hub_child(window, child)) {
      continue;
    }
    const ImGuiID target =
        (row < 0) ? window->GetID(id) : ImHashStr(id, 0U, window->GetID(row));
    for (float y = window->Pos.y; y < window->Pos.y + window->Size.y;
         y += 6.0F) {
      for (float x = window->Pos.x; x < window->Pos.x + window->Size.x;
           x += 12.0F) {
        ImGui::GetIO().AddMousePosEvent(x, y);
        static_cast<void>(hub_frame());
        if (GImGui->HoveredId == target) {
          return ImVec2(x, y);
        }
      }
    }
  }
  return ImVec2(-1.0F, -1.0F);
}

/// Clicks at `at` and returns what the hub draws after it.
std::string click_hub(ImVec2 at) {
  ImGuiIO &io = ImGui::GetIO();
  io.AddMousePosEvent(at.x, at.y);
  static_cast<void>(hub_frame());
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
  static_cast<void>(hub_frame());
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
  static_cast<void>(hub_frame());
  io.AddMousePosEvent(-100.0F, -100.0F);
  return hub_frame();
}

/// The sidebar's pages: New Project shows the templates and a form that
/// suggests a name free in the last project's folder, and its Create
/// Project makes the project from the chosen template and switches to it;
/// Samples shows the sample beside the executable, or says there is none.
void check_pages(const std::string &location) {
  ImGui::GetIO().ConfigInputTrickleEventQueue = false;
  static_cast<void>(hub_frame());
  const ImVec2 newPage = find_in_hub("##hub_sidebar", "###page_New Project");
  g_tests.check(newPage.x >= 0.0F, "the sidebar lists New Project");
  const std::string form = click_hub(newPage);
  g_tests.check((form.find("Empty 3D") != std::string::npos) &&
                    (form.find("/My Project with a My Project.project file "
                               "inside.") != std::string::npos),
                "New Project shows the templates and suggests a free name");
  const ImVec2 create = find_in_hub("##hub_page", "Create Project");
  static_cast<void>(click_hub(create));
  g_tests.check(
      (create.x >= 0.0F) &&
          (take_switch() ==
           (fs::path(location) / "My Project" / "My Project.project")
               .generic_string()),
      "Create Project makes it from the template and switches to it");

  const ImVec2 samples = find_in_hub("##hub_sidebar", "###page_Samples");
  const std::string page = click_hub(samples);
  char sample[engine::kProjectOsPathCapacity] = {};
  const bool installed =
      engine::find_bundled_sample_project(sample, sizeof(sample));
  g_tests.check(
      installed ? (page.find("Open Sample") != std::string::npos)
                : (page.find("No samples were installed") != std::string::npos),
      "Samples offers the sample beside the executable, or says there is "
      "none");
}

/// Types `text` into the field that has the keyboard and returns what the
/// hub draws after it.
std::string type_in_hub(const char *text) {
  ImGui::GetIO().AddInputCharactersUTF8(text);
  static_cast<void>(hub_frame());
  return hub_frame();
}

/// The Projects page over the two projects the checks before it made,
/// `location`'s "My Project", opened last, and "Game": the search keeps the
/// rows whose name or path holds what is typed, a click opens a project
/// that is there, and a row's menu takes it off the list.
void check_projects_page(const std::string &location) {
  const std::string game =
      (fs::path(location) / "Game" / "Game.project").generic_string();
  const std::string other =
      (fs::path(location) / "My Project" / "My Project.project")
          .generic_string();
  std::string page =
      click_hub(find_in_hub("##hub_sidebar", "###page_Projects"));
  g_tests.check((page.find(game) != std::string::npos) &&
                    (page.find(other) != std::string::npos) &&
                    (page.find("Just now") != std::string::npos),
                "the page lists both projects and when they were opened");

  static_cast<void>(click_hub(find_in_hub("##recent", "##project", 1)));
  g_tests.check((take_switch() == game) &&
                    (game == recent_list_at(&recent_projects(), 0U)),
                "a click on a project's row opens it");

  static_cast<void>(click_hub(find_in_hub("##hub_page", "##project_search")));
  page = type_in_hub("GAME.PRO");
  g_tests.check((page.find(game) != std::string::npos) &&
                    (page.find(other) == std::string::npos),
                "the search keeps what it matches, in any case");
  page = type_in_hub("x");
  g_tests.check(
      (page.find(game) == std::string::npos) &&
          (page.find("No project matches \"GAME.PROx\".") != std::string::npos),
      "and says when nothing does");
  ImGuiIO &io = ImGui::GetIO();
  io.AddKeyEvent(ImGuiKey_Escape, true);
  static_cast<void>(hub_frame());
  io.AddKeyEvent(ImGuiKey_Escape, false);
  page = hub_frame();
  g_tests.check((page.find(game) != std::string::npos) &&
                    (page.find(other) != std::string::npos),
                "Escape lists them all again");

  std::error_code ec{};
  fs::remove_all(fs::path(location) / "My Project", ec);
  project_hub_reset();
  static_cast<void>(click_hub(find_in_hub("##recent", "##project", 1)));
  g_tests.check(take_switch() == "(none)",
                "a click on a project that is gone opens nothing");
  page = click_hub(find_in_hub("##recent", "##more", 1));
  g_tests.check((page.find("Show in File Manager") != std::string::npos) &&
                    (page.find("Copy Path") != std::string::npos) &&
                    !GImGui->OpenPopupStack.empty(),
                "its button opens the row's menu");
  if (GImGui->OpenPopupStack.empty()) {
    return;
  }
  const ImGuiWindow *menu = GImGui->OpenPopupStack.back().Window;
  // Remove from List is the menu's last row.
  static_cast<void>(
      click_hub(ImVec2(menu->Pos.x + (menu->Size.x * 0.5F),
                       menu->Pos.y + menu->Size.y - menu->WindowPadding.y -
                           (ImGui::GetFontSize() * 0.5F))));
  g_tests.check((recent_list_count(&recent_projects()) == 1U) &&
                    (game == recent_list_at(&recent_projects(), 0U)) &&
                    (take_switch() == "(none)"),
                "and Remove from List takes that project off, no other");
}

/// The hub's Preferences are the window's own pages.
void check_preferences_page() {
  const std::string page =
      click_hub(find_in_hub("##hub_sidebar", "###page_Preferences"));
  g_tests.check((page.find("Appearance") != std::string::npos) &&
                    (page.find("Accent") != std::string::npos) &&
                    (page.find("Keyboard") != std::string::npos),
                "the hub shows the Preferences window's pages");
  const std::string scene =
      click_hub(find_in_hub("##preferences_pages", "###page_Scene"));
  g_tests.check((scene.find("Autosave") != std::string::npos) &&
                    (scene.find("Accent") == std::string::npos),
                "and opens the one chosen");
}

} // namespace

int main() {
  // The engine's content root, which the template lives under, found the
  // way an installed engine finds it.
  if (!engine::tests::enter_asset_root()) {
    return 2;
  }
  // The hub's functions need the engine running, not the editor's device
  // objects, which a headless run has no device for.
  engine::runtime::set_editor_bridge(nullptr);
  std::error_code ec{};
  const fs::path scratch =
      fs::temp_directory_path(ec) / "engine_editor_project_hub_test";
  fs::remove_all(scratch, ec);
  fs::create_directories(scratch / "projects", ec);
  engine::tests::UserDataFolder user;
  if (ec || !user.use_empty(scratch / "user")) {
    return 4;
  }
  engine::EngineConfig config{};
  config.core.platform.headless = true;
  engine::configure_without_project(&config);
  if (!engine::bootstrap(config)) {
    return 3;
  }
  project_hub_reset();
  // A context for the frames the modal and the hub draw.
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  io.DisplaySize = ImVec2(1280.0F, 720.0F);
  io.DeltaTime = 1.0F / 60.0F;
  io.IniFilename = nullptr;
  unsigned char *pixels = nullptr;
  int width = 0;
  int height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

  g_tests.check(name_of("/work/My Game/My Game.project") == "My Game",
                "a document is shown under its stem");
  g_tests.check(name_of("/work/Other") == "Other" &&
                    name_of("/work/Other/") == "Other",
                "a directory is shown under its name");
  g_tests.check(name_of("") == "(refused)" &&
                    name_of(("/w/" + std::string(80, 'n')).c_str()) ==
                        "(refused)",
                "an empty path or a name too long for the buffer is refused");

  // Before any other frame the hub draws.
  check_first_frame();

  // A path that is no project.
  const std::string nowhere = (scratch / "nowhere").string();
  g_tests.check(!project_hub_open(nowhere.c_str()) &&
                    !hub_line("no project found").empty(),
                "a path that is no project is refused with the reason");
  g_tests.check(take_switch() == "(none)" &&
                    (recent_list_count(&recent_projects()) == 0U),
                "and neither switches nor is listed");
  g_tests.check(!hub_line("not a directory or a .project document").empty(),
                "the reason carries the refusal's detail");

  // With a project open the hub is not drawn: the failure is a modal
  // until acknowledged, then forgotten.
  g_tests.check(project_hub_open_error_pending(),
                "a failed open waits to be acknowledged");
  const std::string popup = error_popup_frame();
  g_tests.check((popup.find("Could not open project") != std::string::npos) &&
                    (popup.find("this one stays open") != std::string::npos) &&
                    (popup.find(nowhere) != std::string::npos) &&
                    (popup.find("not a directory or a .project document") !=
                     std::string::npos),
                "the modal names the path, the reason and its detail");
  project_hub_acknowledge_error();
  // The frame that closes a modal still draws its title; the next draws
  // nothing.
  static_cast<void>(error_popup_frame());
  const std::string closed = error_popup_frame();
  g_tests.check(
      !project_hub_open_error_pending() &&
          hub_line("no project found").empty() &&
          (closed.find("Could not open project") == std::string::npos),
      "acknowledging closes it and forgets the reason, so the hub "
      "does not show it later");

  // A document the codec refuses: its own reason reaches the author.
  const fs::path broken = scratch / "broken";
  fs::create_directories(broken, ec);
  {
    std::ofstream out(broken / "Broken.project", std::ios::binary);
    out << "{\"schema";
  }
  engine::ProjectStorage probeStorage{};
  engine::EngineConfig probeConfig{};
  const auto refused = engine::open_project(broken.string().c_str(),
                                            &probeStorage, &probeConfig);
  g_tests.check(
      !refused.has_value() && (refused.error().document.reason[0] != '\0') &&
          !project_hub_open(broken.string().c_str()) &&
          !hub_line(engine::project_open_failure_text(
                        engine::ProjectOpenFailureKind::DocumentRefused))
               .empty() &&
          !hub_line(refused.error().document.reason).empty(),
      "a refused document shows the kind and the codec's reason");
  project_hub_acknowledge_error();

  // Create and open.
  const std::string location = (scratch / "projects").string();
  g_tests.check(project_hub_create(location.c_str(), "Game") &&
                    hub_line("The project was not created").empty(),
                "a project is created from the template");
  const std::string gameFile =
      (fs::path(location) / "Game" / "Game.project").generic_string();
  g_tests.check((recent_list_count(&recent_projects()) == 1U) &&
                    (gameFile == recent_list_at(&recent_projects(), 0U)),
                "it is listed by its document");
  g_tests.check(take_switch() == gameFile, "and the switch to it is asked");

  // Opened by its directory: listed once, by its document.
  const std::string gameDir = (fs::path(location) / "Game").string();
  recent_list_add(&recent_projects(), gameDir.c_str());
  g_tests.check(project_hub_open(gameDir.c_str()) &&
                    (recent_list_count(&recent_projects()) == 1U) &&
                    (gameFile == recent_list_at(&recent_projects(), 0U)),
                "a project opened by its directory is listed once, by its "
                "document");
  g_tests.check(take_switch() == gameFile, "and switches to its document");

  // A refused name creates nothing.
  g_tests.check(!project_hub_create(location.c_str(), "bad/name") &&
                    (hub_line("The project was not created: ").find(" name ") !=
                     std::string::npos),
                "a name the document refuses is refused with the reason");
  g_tests.check(!fs::exists(fs::path(location) / "bad", ec) &&
                    (take_switch() == "(none)"),
                "and creates and switches to nothing");

  // The screen.
  const std::string text = hub_frame();
  g_tests.check((text.find("Projects") != std::string::npos) &&
                    (text.find("New Project...") != std::string::npos) &&
                    (text.find("Open...") != std::string::npos),
                "the hub offers New Project and Open");
  g_tests.check((text.find("Game") != std::string::npos) &&
                    (text.find(gameFile) != std::string::npos),
                "and lists the recent project with its location");
  const ImGuiWindow *window = ImGui::FindWindowByName(kProjectHubWindow);
  g_tests.check((window != nullptr) && window->Active &&
                    (window->Size.x == io.DisplaySize.x),
                "over the whole viewport");

  // A listed project that is gone stays listed, marked, after the list
  // is read again: it may be on a drive that is not connected.
  g_tests.check(project_hub_create(location.c_str(), "Gone") &&
                    (take_switch() != "(none)"),
                "a second project is created");
  const std::string goneFile =
      (fs::path(location) / "Gone" / "Gone.project").generic_string();
  fs::remove_all(fs::path(location) / "Gone", ec);
  project_hub_reset();
  g_tests.check((recent_list_count(&recent_projects()) == 2U) &&
                    (goneFile == recent_list_at(&recent_projects(), 0U)),
                "a project that is gone is kept in the list when it is read");
  const std::string marked = hub_frame();
  g_tests.check(marked.find("Missing: " + goneFile) != std::string::npos,
                "and the hub marks it missing");
  g_tests.check(marked.find("Missing: " + gameFile) == std::string::npos,
                "but not a project that is there");
  g_tests.check(!project_hub_open(goneFile.c_str()) &&
                    (take_switch() == "(none)") &&
                    (recent_list_count(&recent_projects()) == 2U),
                "opening it is refused, and it stays listed");
  project_hub_acknowledge_error();
  recent_list_remove(&recent_projects(), goneFile.c_str());
  project_hub_reset();
  g_tests.check((recent_list_count(&recent_projects()) == 1U) &&
                    (gameFile == recent_list_at(&recent_projects(), 0U)),
                "Remove drops it for good");
  check_pages(location);
  check_projects_page(location);
  check_preferences_page();
  ImGui::DestroyContext();

  project_hub_reset();
  engine::shutdown();
  fs::remove_all(scratch, ec);
  return g_tests.finish("editor_project_hub");
}
