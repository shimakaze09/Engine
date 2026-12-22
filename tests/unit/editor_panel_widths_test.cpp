// Verifies that no editor window cuts what it shows at its edge. Each is
// drawn headless, in the editor's own fonts, at every width from narrow to
// wide and at interface scales of 1 and 1.5, holding what is hardest to
// fit: an entity with every component, long names deep in a tree, long
// paths and long lines. Neither the window nor a part of it may hold
// content wider than itself, except a part made to scroll sideways, nor
// taller than itself where it cannot scroll. The project's settings, whose
// page here has every row, also give each an id of its own.

#include "editor_project_fixture.h"
#include "editor_ui_fixture.h"

#include <cstdio>
#include <filesystem>
#include <string>

#include "../asset_root.h"
#include "../test_harness.h"
#include "editor_asset_index.h"
#include "editor_component_registry.h"
#include "editor_console_capture.h"
#include "editor_look.h"
#include "editor_material_edit.h"
#include "editor_panel_windows.h"
#include "editor_panels_assets.h"
#include "editor_panels_console.h"
#include "editor_panels_diagnostics.h"
#include "editor_panels_entities.h"
#include "editor_panels_inspector.h"
#include "editor_panels_material.h"
#include "editor_panels_particle.h"
#include "editor_panels_post_profile.h"
#include "editor_panels_rendering.h"
#include "editor_particle_edit.h"
#include "editor_post_profile_edit.h"
#include "editor_preferences.h"
#include "editor_project_settings.h"
#include "editor_session.h"
#include "engine/content/project_document.h"
#include "engine/core/console.h"
#include "engine/core/engine_stats.h"
#include "engine/runtime/particle_system.h"
#include "engine/runtime/reflect_types.h"

namespace {

using namespace engine::editor;
namespace rt = engine::runtime;
using engine::tests::EditorUi;
using engine::tests::write_file;

engine::tests::TestContext g_tests;

constexpr const char *kProject = "Widths.project";
constexpr const char *kLook = "assets/looks/a_long_name_of_a_look.postprofile";
constexpr const char *kSparks = "assets/looks/a_long_name_of_sparks.particles";
constexpr const char *kRock = "assets/looks/a_long_name_of_a_rock.mat";

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

/// A window and the sizes, at a scale of 1, an author may give it: every
/// width from narrow to wide at one height.
struct Subject final {
  const char *window;
  void (*draw)();
  float narrow = 200.0F;
  float wide = 640.0F;
  float height = 700.0F;
};

/// What of the window named `name` and its parts is cut; "" for nothing.
std::string cut_parts(const char *name) {
  std::string cut;
  const ImGuiWindow *const root = ImGui::FindWindowByName(name);
  for (const ImGuiWindow *window : GImGui->Windows) {
    if (!window->Active || (window->RootWindow != root)) {
      continue;
    }
    char line[256] = {};
    if (((window->Flags & ImGuiWindowFlags_HorizontalScrollbar) == 0) &&
        (window->ScrollMax.x > 0.0F)) {
      std::snprintf(line, sizeof(line), "\n    %.120s: %.0f too wide",
                    window->Name, static_cast<double>(window->ScrollMax.x));
      cut += line;
    }
    if (((window->Flags & ImGuiWindowFlags_NoScrollbar) != 0) &&
        (window->ScrollMax.y > 0.0F)) {
      std::snprintf(line, sizeof(line), "\n    %.120s: %.0f too tall",
                    window->Name, static_cast<double>(window->ScrollMax.y));
      cut += line;
    }
  }
  return cut;
}

/// Draws `subject` at each of its widths and checks that nothing is cut.
void check_widths(EditorUi &ui, const Subject &subject, const char *what) {
  const float scale = interface_scale();
  std::string all;
  static_cast<void>(ui.frame(subject.draw));
  if (ImGui::FindWindowByName(subject.window) == nullptr) {
    g_tests.fail(what);
    return;
  }
  ImGui::SetWindowPos(subject.window, ImVec2(0.0F, 0.0F));
  for (float width = subject.narrow; width <= subject.wide; width += 20.0F) {
    ImGui::SetWindowSize(subject.window,
                         ImVec2(width * scale, subject.height * scale));
    // A part measures its content in the frame after it was drawn, and a
    // column its widest label in the one after that.
    for (int i = 0; i < 4; ++i) {
      static_cast<void>(ui.frame(subject.draw));
    }
    const std::string cut = cut_parts(subject.window);
    if (!cut.empty()) {
      char at[64] = {};
      std::snprintf(at, sizeof(at), "\n  at %.0f:", static_cast<double>(width));
      all += at + cut;
    }
  }
  if (!all.empty()) {
    std::fprintf(stderr, "%s at a scale of %.1f%s\n", what,
                 static_cast<double>(scale), all.c_str());
  }
  check(all.empty(), what);
}

const engine::core::EngineStats &stats() noexcept {
  static const engine::core::EngineStats measured{};
  return measured;
}

void draw_project_settings() { draw_project_settings_window(kProject); }
void draw_profiler() { draw_profiler_panel(stats()); }

/// The settings windows, a page after another.
void check_settings(EditorUi &ui) {
  static_cast<void>(
      engine::core::cvar_set_bool("editor.show_project_settings", true));
  for (const char *page :
       {"all", "physics", "rendering", "saves", "scripting"}) {
    static_cast<void>(
        engine::core::cvar_set_string("editor.project_settings_page", page));
    char what[96] = {};
    std::snprintf(what, sizeof(what), "Project Settings, %s", page);
    check_widths(ui,
                 {"Project Settings", &draw_project_settings, 480.0F, 1000.0F},
                 what);
  }
  static_cast<void>(
      engine::core::cvar_set_bool("editor.show_preferences", true));
  check_widths(ui,
               {"Preferences", &draw_editor_preferences_panel, 480.0F, 1000.0F},
               "Preferences");
}

/// Every category of the project's settings on one page, tall enough to show
/// all its rows: no two answer to one id.
void check_settings_ids(EditorUi &ui) {
  static_cast<void>(
      engine::core::cvar_set_string("editor.project_settings_page", "all"));
  ImGui::SetWindowSize("Project Settings",
                       ImVec2(760.0F, ImGui::GetIO().DisplaySize.y));
  static_cast<void>(ui.frame(&draw_project_settings));
  const std::string shared = engine::tests::find_shared_ids(
      ImGui::FindWindowByName("Project Settings")->Rect(),
      [&ui]() { static_cast<void>(ui.frame(&draw_project_settings)); });
  if (!shared.empty()) {
    std::fprintf(stderr, "Project Settings, under one id:%s\n", shared.c_str());
  }
  check(shared.empty(), "every row of the project's settings has its own id");
}

/// The editors of a material, a Particle System and a Post Profile.
void check_asset_editors(EditorUi &ui) {
  check_widths(ui,
               {"Material Editor", &draw_material_editor_panel, 300.0F, 640.0F},
               "the Material Editor");
  check_widths(
      ui,
      {"Particle System Editor", &draw_particle_editor_panel, 300.0F, 640.0F},
      "the Particle System Editor");
  check_widths(
      ui,
      {"Post Profile Editor", &draw_post_profile_editor_panel, 300.0F, 640.0F},
      "the Post Profile Editor");
}

void check_panels(EditorUi &ui, rt::Entity everything, rt::Entity other) {
  select_entity(everything, false);
  check_widths(ui, {"Inspector", &draw_inspector_panel},
               "the Inspector of an entity with every component");
  editor_session().playState = PlayState::Playing;
  editor_session().liveEditEnabled = true;
  check_widths(ui, {"Inspector", &draw_inspector_panel},
               "the Inspector while a run plays");
  editor_session().liveEditEnabled = false;
  editor_session().playState = PlayState::Stopped;
  select_entity(other, true);
  check_widths(ui, {"Inspector", &draw_inspector_panel},
               "the Inspector of two entities");
  check_widths(ui, {"Entities", &draw_entities_panel, 160.0F, 480.0F},
               "Entities");
  clear_entity_selection();
  check_widths(ui, {"Inspector", &draw_inspector_panel},
               "the Inspector of nothing");
  check_widths(ui, {"Rendering", &draw_rendering_panel}, "Rendering");
  // The panels at the bottom are as often low as tall.
  for (const float height : {700.0F, 180.0F}) {
    check_widths(ui, {"Profiler", &draw_profiler, 320.0F, 1000.0F, height},
                 "Profiler");
    check_widths(ui, {"Log", &draw_console_panel, 280.0F, 1000.0F, height},
                 "the Log");
    for (const bool grid : {true, false}) {
      editor_session().contentBrowser.gridView = grid;
      check_widths(
          ui,
          {kAssetsWindow, &draw_asset_browser_panel, 280.0F, 1000.0F, height},
          grid ? "Assets, as tiles" : "Assets, as a list");
    }
  }
}

/// An entity carrying every component, as Add Component makes each.
rt::Entity add_everything(rt::World &world) {
  const rt::Entity entity = world.create_scene_object();
  std::size_t added = 0U;
  for (std::size_t i = 0U; i < kComponentEditTypeCount; ++i) {
    const auto type = static_cast<ComponentEditType>(i);
    const ComponentEditSnapshot fresh{};
    if (has_component_of_type(type, entity) ||
        apply_component_snapshot(type, entity, true, fresh)) {
      ++added;
    }
  }
  rt::NameComponent name{};
  std::snprintf(name.name, sizeof(name.name), "%s",
                "An entity whose name goes on for longer than a panel is wide");
  check((added == kComponentEditTypeCount) &&
            world.add_name_component(entity, name),
        "an entity carries every component");
  return entity;
}

/// A branch of entities each under the last, their names long.
rt::Entity add_branch(rt::World &world, rt::Entity root) {
  rt::Entity parent = root;
  for (int depth = 0; depth < 8; ++depth) {
    rt::Transform transform{};
    transform.parentId = world.persistent_id(parent);
    const rt::Entity child = world.create_scene_object(transform);
    rt::NameComponent name{};
    std::snprintf(name.name, sizeof(name.name),
                  "A long name on level %d of a deep branch", depth);
    static_cast<void>(world.add_name_component(child, name));
    parent = child;
  }
  return parent;
}

bool write_project() {
  engine::content::ProjectDocument document{};
  std::snprintf(document.name, sizeof(document.name), "Widths");
  std::snprintf(document.version, sizeof(document.version), "0.1.0");
  document.guid =
      engine::core::AssetGuid{0x5a17f00d0badcafeULL, 0x1234567890abcdefULL};
  std::snprintf(document.contentRoot, sizeof(document.contentRoot), "assets");
  std::snprintf(document.cacheRoot, sizeof(document.cacheRoot), ".cache");
  std::snprintf(document.scenes[0], sizeof(document.scenes[0]),
                "assets/main.scene");
  document.sceneCount = 1U;
  std::snprintf(document.startupScene, sizeof(document.startupScene),
                "assets/main.scene");
  for (std::uint32_t bit = 0U; bit < 20U; ++bit) {
    char (&name)[engine::content::kCollisionLayerNameCapacity] =
        document.collisionLayers.names[bit];
    std::snprintf(name, sizeof(name), "a_layer_of_long_name_%02u", bit);
  }
  return engine::content::write_project_document(kProject, document) &&
         write_file(kLook, "{\"version\": 1}") &&
         write_file(kRock, "{\"version\":4}") &&
         write_file("assets/a/deep/folder/of/files/with_a_long_name.mat",
                    "{\"version\":4}") &&
         rt::save_particle_system(kSparks, rt::ParticleSystemDesc{});
}

/// The Log's lines, one of them longer than any panel.
void write_log() {
  engine::core::log_message(engine::core::LogLevel::Warning, "widths",
                            "a warning for the log");
  const std::string longLine(400U, 'x');
  engine::core::log_message(engine::core::LogLevel::Info, "widths",
                            longLine.c_str());
}

/// Everything the panels read before the first frame.
void register_everything() {
  register_panel_cvars();
  register_editor_preferences();
  register_project_settings();
  register_stats_cvars();
  for (int i = 0; i < static_cast<int>(EditorPanel::Count); ++i) {
    static_cast<void>(engine::core::cvar_set_bool(
        panel_window(static_cast<EditorPanel>(i)).cvar, true));
  }
}

} // namespace

int main() {
  // The engine's own content holds the fonts; found before the project's
  // folder becomes the working directory.
  std::filesystem::path root;
  if (!engine::tests::find_workspace_root(&root)) {
    std::fprintf(stderr, "the engine's content was not found\n");
    return 2;
  }
  const std::string engineContent = (root / "engine_assets").string();
  engine::tests::ScratchProject project("engine_panel_widths_test_wd");
  if (!project.ready() ||
      !engine::core::mount("engine", engineContent.c_str()) ||
      !write_project() || !rebuild_asset_index()) {
    return 2;
  }
  EditorUi ui(1800.0F, 1400.0F, engine::tests::UiFont::Editor);
  if (!ui.ready() || !engine::core::initialize_console()) {
    return 3;
  }
  console_capture_initialize();
  write_log();
  register_everything();
  rt::ensure_runtime_reflection_registered();
  const rt::Entity everything = add_everything(project.world());
  const rt::Entity leaf = add_branch(project.world(), everything);
  open_value_document(editor_session().postProfileEditor, kLook);
  open_particle_editor(editor_session().particleEditor, kSparks);
  editor_session().particleEditor.preview.playing = false;
  open_material_editor(kRock);
  for (const float scale : {1.0F, 1.5F}) {
    set_interface_scale(scale);
    refresh_editor_scale();
    check_panels(ui, everything, leaf);
    check_asset_editors(ui);
    check_settings(ui);
  }
  check_settings_ids(ui);
  close_value_document(editor_session().postProfileEditor);
  reset_particle_editor(editor_session().particleEditor);
  close_material_editor();
  asset_index_reset();
  console_capture_shutdown();
  engine::core::shutdown_console();
  return g_tests.finish("editor_panel_widths");
}
