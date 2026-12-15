// Verifies the Project Settings window's Scripting section through its
// production draft, checks and save:
// - the draft shows the limits in force, the engine's defaults where the
//   document sets none;
// - a limit outside the document's range, or a memory limit the running
//   scripts already exceed, is refused with a reason;
// - Apply writes the limits into the .project document, keeping every
//   other field, and puts them on the running VM; saving the defaults
//   back leaves the document byte-identical to one that never set them;
// - a refused draft (out of range, or below what running scripts hold), a
//   missing document and a malformed one each change neither the file nor
//   the running limits;
// - the Physics section refuses a layer name that is not a token or
//   repeats another, and a one-sided matrix, naming the layer;
// - its Apply writes the layers into the document, keeping every other
//   field, then makes them the project's and installs the matrix on the
//   world; saving the defaults back leaves the document byte-identical,
//   and a refused set changes neither the file nor the running layers;
// - the Saves section refuses a save limit outside 1..256 MiB; its Apply
//   writes the limit into the document, keeping every other field, and
//   makes it the running limit; saving the default back leaves the
//   document byte-identical, and a refused limit changes neither the file
//   nor the running limit;
// - the window, drawn on a headless ImGui frame, shows the project, its
//   limits and its physics and saves sections, or says the document will
//   not read;
// - it lists its categories under All, draws one action row for the whole
//   window, and on a category's page shows that category alone;
// - its one Apply writes every changed category in one save and applies
//   them, leaves an unchanged one as the document has it, writes nothing
//   when nothing changed, and when one changed category is refused writes
//   and applies none of them.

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
#include <memory>
#include <new>
#include <string>
#include <system_error>

#include "../test_harness.h"
#include "editor_inspector_metadata.h"
#include "editor_project_settings.h"
#include "engine/content/project_document.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/physics/physics.h"
#include "engine/physics/physics_context.h"
#include "engine/runtime/collision_layers.h"
#include "engine/runtime/save_data.h"
#include "engine/runtime/world.h"
#include "engine/scripting/script_limits.h"
#include "engine/scripting/scripting.h"

namespace {

namespace fs = std::filesystem;
namespace ct = engine::content;
namespace sc = engine::scripting;
using namespace engine::editor;

constexpr std::size_t kMiB = 1024U * 1024U;

engine::tests::TestContext g_tests;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

std::string read_all(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

/// Writes a valid document setting no limits and returns its bytes.
std::string write_plain_project(const fs::path &file) {
  ct::ProjectDocument doc{};
  std::snprintf(doc.name, sizeof(doc.name), "%s", "Island");
  std::snprintf(doc.version, sizeof(doc.version), "%s", "0.1.0");
  doc.guid = engine::core::AssetGuid{0x5a17f00d0badcafeULL,
                                     0x1234567890abcdefULL};
  std::snprintf(doc.contentRoot, sizeof(doc.contentRoot), "%s", "assets");
  std::snprintf(doc.cacheRoot, sizeof(doc.cacheRoot), "%s", ".cache");
  std::snprintf(doc.scenes[0], sizeof(doc.scenes[0]), "%s",
                "assets/main.scene");
  std::snprintf(doc.scenes[1], sizeof(doc.scenes[1]), "%s",
                "assets/level.scene");
  doc.sceneCount = 2U;
  std::snprintf(doc.startupScene, sizeof(doc.startupScene), "%s",
                "assets/main.scene");
  std::snprintf(doc.mainScript, sizeof(doc.mainScript), "%s",
                "assets/main.lua");
  const std::string path = file.string();
  if (!ct::write_project_document(path.c_str(), doc)) {
    return {};
  }
  return read_all(file);
}

void set_running_defaults() noexcept {
  sc::set_instruction_limit(sc::kDefaultInstructionLimit);
  sc::set_memory_limit(sc::kDefaultMemoryLimit);
}

bool running_is(int instructions, std::size_t bytes) noexcept {
  return (sc::get_instruction_limit() == instructions) &&
         (sc::get_memory_limit() == bytes);
}

void check_draft() {
  const ProjectSettingsDraft defaults =
      project_settings_draft(ct::ProjectScriptLimits{});
  check((defaults.instructionLimit == sc::kDefaultInstructionLimit) &&
            (static_cast<std::size_t>(defaults.memoryLimitMiB) * kMiB ==
             sc::kDefaultMemoryLimit),
        "a document setting no limits shows the engine's defaults");
  const ProjectSettingsDraft restored = default_project_settings_draft();
  check((restored.instructionLimit == defaults.instructionLimit) &&
            (restored.memoryLimitMiB == defaults.memoryLimitMiB),
        "Restore Defaults is the engine's defaults");
  const ProjectSettingsDraft set =
      project_settings_draft(ct::ProjectScriptLimits{true, 0U, true, 256U});
  check((set.instructionLimit == 0) && (set.memoryLimitMiB == 256),
        "a document's own limits, 0 for unlimited, show as set");
}

void check_problems() {
  struct Case final {
    int instructions;
    int memoryMiB;
    std::size_t used;
    bool accepted;
    const char *name;
  };
  const Case cases[] = {
      {1000000, 64, 0U, true, "the defaults are accepted"},
      {0, 0, 0U, true, "0 (unlimited) is accepted for both"},
      {100000, 16, 0U, true, "the lowest limits are accepted"},
      {1000000000, 2048, 0U, true, "the highest limits are accepted"},
      {99999, 64, 0U, false, "an instruction limit below the range"},
      {1000000001, 64, 0U, false, "an instruction limit above the range"},
      {-1, 64, 0U, false, "a negative instruction limit"},
      {1000000, 15, 0U, false, "a memory limit below the range"},
      {1000000, 2049, 0U, false, "a memory limit above the range"},
      {1000000, -16, 0U, false, "a negative memory limit"},
      {1000000, 16, 16U * kMiB, false,
       "a memory limit the scripts already reach"},
      {1000000, 16, (16U * kMiB) - 1U, true,
       "a memory limit just above what the scripts hold"},
      {1000000, 0, 4096U * kMiB, true,
       "unlimited memory whatever the scripts hold"},
  };
  for (const Case &c : cases) {
    const char *problem = project_settings_problem(
        ProjectSettingsDraft{c.instructions, c.memoryMiB}, c.used);
    check(c.accepted ? (problem == nullptr)
                     : ((problem != nullptr) && (problem[0] != '\0')),
          c.name);
  }
}

void check_save(const fs::path &root) {
  const fs::path file = root / "Island.project";
  const std::string original = write_plain_project(file);
  check(!original.empty(), "write a project that sets no limits");
  const std::string path = file.string();
  set_running_defaults();

  check(save_project_settings(path.c_str(),
                              ProjectSettingsDraft{2500000, 128}),
        "Apply saves new limits");
  ct::ProjectDocument reread{};
  check(ct::read_project_document(path.c_str(), &reread).has_value() &&
            reread.scriptLimits.instructionLimitSet &&
            (reread.scriptLimits.instructionLimit == 2500000U) &&
            reread.scriptLimits.memoryLimitSet &&
            (reread.scriptLimits.memoryLimitMiB == 128U),
        "the document holds the new limits");
  check((std::strcmp(reread.name, "Island") == 0) &&
            (reread.sceneCount == 2U) &&
            (std::strcmp(reread.scenes[1], "assets/level.scene") == 0) &&
            (std::strcmp(reread.mainScript, "assets/main.lua") == 0),
        "every other field is kept");
  check(running_is(2500000, 128U * kMiB),
        "the running scripts are under the new limits at once");

  check(save_project_settings(path.c_str(),
                              ProjectSettingsDraft{2500000, 64}),
        "Apply saves one limit back to its default");
  check(ct::read_project_document(path.c_str(), &reread).has_value() &&
            reread.scriptLimits.instructionLimitSet &&
            !reread.scriptLimits.memoryLimitSet,
        "a limit equal to the default is left unset");

  check(save_project_settings(path.c_str(), default_project_settings_draft()),
        "Apply saves the defaults");
  check(read_all(file) == original,
        "the defaults leave the document byte-identical to one that never "
        "set limits");
  check(running_is(sc::kDefaultInstructionLimit, sc::kDefaultMemoryLimit),
        "and the running scripts are back on the defaults");

  check(!save_project_settings(path.c_str(), ProjectSettingsDraft{1000000, 8}),
        "a draft out of range is not saved");
  check((read_all(file) == original) &&
            running_is(sc::kDefaultInstructionLimit, sc::kDefaultMemoryLimit),
        "and neither the document nor the running limits change");

  // Scripts that already hold 17 MiB: a 16 MiB limit would starve them,
  // so it is refused even though it is inside the document's range.
  const fs::path hog = root / "hog.lua";
  {
    std::ofstream out(hog, std::ios::binary);
    out << "held = string.rep('x', 17 * 1024 * 1024)\n";
  }
  const std::string hogPath = hog.string();
  if (sc::initialize_scripting() && sc::load_script(hogPath.c_str()) &&
      (sc::get_memory_used() > 16U * kMiB)) {
    check(!save_project_settings(path.c_str(),
                                 ProjectSettingsDraft{1000000, 16}),
          "a memory limit the running scripts already exceed is not saved");
    check((read_all(file) == original) &&
              running_is(sc::kDefaultInstructionLimit, sc::kDefaultMemoryLimit),
          "and neither the document nor the running limits change");
  } else {
    g_tests.fail("run a script holding 17 MiB");
  }
  sc::shutdown_scripting();

  const fs::path missing = root / "Missing.project";
  const std::string missingPath = missing.string();
  std::error_code ec{};
  check(!save_project_settings(missingPath.c_str(),
                               ProjectSettingsDraft{2500000, 128}) &&
            !fs::exists(missing, ec) &&
            running_is(sc::kDefaultInstructionLimit, sc::kDefaultMemoryLimit),
        "a missing document is not created, and the limits do not change");

  const fs::path broken = root / "Broken.project";
  {
    std::ofstream out(broken, std::ios::binary);
    out << "{\"schemaVersion\": 1, \"identity\": ";
  }
  const std::string brokenText = read_all(broken);
  const std::string brokenPath = broken.string();
  check(!save_project_settings(brokenPath.c_str(),
                               ProjectSettingsDraft{2500000, 128}) &&
            (read_all(broken) == brokenText) &&
            running_is(sc::kDefaultInstructionLimit, sc::kDefaultMemoryLimit),
        "a malformed document is left as it was, and the limits do not "
        "change");
}

bool layers_equal(const ct::ProjectCollisionLayers &a,
                  const ct::ProjectCollisionLayers &b) noexcept {
  for (std::size_t i = 0U; i < ct::kMaxCollisionLayers; ++i) {
    if ((a.collides[i] != b.collides[i]) ||
        (std::strcmp(a.names[i], b.names[i]) != 0)) {
      return false;
    }
  }
  return true;
}

void check_physics(const fs::path &root) {
  char problem[160] = {};
  ct::ProjectCollisionLayers layers{};
  check(!project_physics_problem(layers, problem, sizeof(problem)),
        "physics: the default layers have no problem");
  std::snprintf(layers.names[3], sizeof(layers.names[3]), "%s", "Two words");
  check(project_physics_problem(layers, problem, sizeof(problem)) &&
            (std::strstr(problem, "Layer 3's name") != nullptr),
        "physics: a name that is not a token is a problem naming the layer");
  std::snprintf(layers.names[3], sizeof(layers.names[3]), "%s", "Player");
  std::snprintf(layers.names[9], sizeof(layers.names[9]), "%s", "PLAYER");
  check(project_physics_problem(layers, problem, sizeof(problem)) &&
            (std::strstr(problem, "Layer 9's name") != nullptr),
        "physics: a name repeated ignoring case is a problem");
  layers.names[9][0] = '\0';
  layers.collides[2] &= ~(1U << 5U);
  check(project_physics_problem(layers, problem, sizeof(problem)) &&
            (std::strstr(problem, "collision matrix") != nullptr),
        "physics: a one-sided matrix is a problem");
  layers.collides[2] = 0xFFFFFFFFU;

  const fs::path file = root / "Physics.project";
  const std::string original = write_plain_project(file);
  const std::string path = file.string();
  std::unique_ptr<engine::runtime::World> world(new (std::nothrow)
                                                    engine::runtime::World());
  check(!original.empty() && (world != nullptr),
        "physics: a project and a world to apply to");
  if (world == nullptr) {
    return;
  }
  world->end_frame_phase();
  engine::runtime::set_project_collision_layers(ct::ProjectCollisionLayers{});

  std::snprintf(layers.names[4], sizeof(layers.names[4]), "%s", "Enemy");
  ct::set_collision_layer_pair(&layers, 3U, 4U, false);
  check(save_project_physics(path.c_str(), layers, world.get()),
        "physics: Apply saves named layers and an ignored pair");
  ct::ProjectDocument reread{};
  check(ct::read_project_document(path.c_str(), &reread).has_value() &&
            layers_equal(reread.collisionLayers, layers),
        "physics: the document holds the layers");
  check((reread.sceneCount == 2U) &&
            (std::strcmp(reread.mainScript, "assets/main.lua") == 0) &&
            !reread.scriptLimits.instructionLimitSet,
        "physics: every other field is kept");
  check(layers_equal(engine::runtime::project_collision_layers(), layers),
        "physics: the project's layers are the saved ones at once");
  check(engine::physics::get_collision_matrix(*world).rows[3] == ~(1U << 4U),
        "physics: the world's matrix is the saved one at once");

  ct::ProjectCollisionLayers repeated = layers;
  std::snprintf(repeated.names[5], sizeof(repeated.names[5]), "%s", "enemy");
  const std::string beforeRefusal = read_all(file);
  check(!save_project_physics(path.c_str(), repeated, world.get()) &&
            (read_all(file) == beforeRefusal) &&
            layers_equal(engine::runtime::project_collision_layers(), layers),
        "physics: a refused set changes neither the file nor the running "
        "layers");

  check(save_project_physics(path.c_str(), ct::ProjectCollisionLayers{},
                             world.get()),
        "physics: Apply saves the default layers");
  check(read_all(file) == original,
        "physics: the defaults leave the document byte-identical to one "
        "that never named a layer");
  check(engine::physics::get_collision_matrix(*world).rows ==
            engine::physics::CollisionLayerMatrix{}.rows,
        "physics: and the world is back on the default matrix");
}

std::string draw_frame(const char *projectFile) noexcept {
  ImGui::NewFrame();
  ImGui::LogToBuffer();
  ImGui::SetNextWindowPos(ImVec2(0.0F, 0.0F));
  ImGui::SetNextWindowSize(ImVec2(700.0F, 500.0F));
  draw_project_settings_window(projectFile);
  const std::string text = GImGui->LogBuffer.c_str();
  ImGui::LogFinish();
  ImGui::Render();
  return text;
}

void check_saves(const fs::path &root) {
  const fs::path file = root / "Saves.project";
  const std::string original = write_plain_project(file);
  check(!original.empty(), "write a project that sets no save limit");
  const std::string path = file.string();
  ct::ProjectDocument reread{};
  check(ct::read_project_document(path.c_str(), &reread).has_value() &&
            (project_saves_draft(reread.saveSettings) == 4),
        "the draft shows the engine's default save limit");
  check((project_saves_problem(0) != nullptr) &&
            (project_saves_problem(257) != nullptr) &&
            (project_saves_problem(1) == nullptr) &&
            (project_saves_problem(256) == nullptr),
        "a save limit is from 1 to 256 MiB");

  check(save_project_saves(path.c_str(), 32), "Apply saves a new save limit");
  check(ct::read_project_document(path.c_str(), &reread).has_value() &&
            reread.saveSettings.maxSlotMiBSet &&
            (reread.saveSettings.maxSlotMiB == 32U) &&
            (std::strcmp(reread.mainScript, "assets/main.lua") == 0) &&
            (reread.sceneCount == 2U),
        "the document holds the limit and every other field");
  check(engine::runtime::save_slot_limit() == 32U * kMiB,
        "the running save limit is the new one at once");

  const std::string before = read_all(file);
  check(!save_project_saves(path.c_str(), 0) && (read_all(file) == before) &&
            (engine::runtime::save_slot_limit() == 32U * kMiB),
        "a refused limit changes neither the file nor the running limit");

  check(save_project_saves(path.c_str(), 4), "Apply saves the default back");
  check(read_all(file) == original,
        "the default leaves the document byte-identical to one that never "
        "set it");
  check(engine::runtime::save_slot_limit() ==
            engine::runtime::kDefaultSaveSlotLimitBytes,
        "and the running limit is the default again");
}

void check_window(const fs::path &root) {
  const fs::path file = root / "Island.project";
  const std::string path = file.string();
  check(save_project_settings(path.c_str(), ProjectSettingsDraft{2500000, 0}),
        "set limits for the window to show");
  const std::string text = draw_frame(path.c_str());
  check(text.find("Project: Island") != std::string::npos,
        "the window names the project");
  check((text.find("Instructions per frame") != std::string::npos) &&
            (text.find("Memory limit (MiB)") != std::string::npos),
        "the window shows both limits");
  check((text.find("Apply") != std::string::npos) &&
            (text.find("Restore Defaults") != std::string::npos),
        "the window offers Apply and Restore Defaults");
  check((text.find("Physics") != std::string::npos) &&
            (text.find("Layer Names") != std::string::npos) &&
            (text.find("Layer Collision Matrix") != std::string::npos),
        "the window shows the physics section");
  check((text.find("Saves") != std::string::npos) &&
            (text.find("Largest save (MiB)") != std::string::npos),
        "the window shows the saves section");
  const std::string broken = (root / "Broken.project").string();
  const std::string refused = draw_frame(broken.c_str());
  check((refused.find("will not read") != std::string::npos) &&
            (refused.find("Instructions per frame") == std::string::npos),
        "a document that will not read is reported, and nothing is "
        "editable");
  set_running_defaults();
}

std::size_t occurrences(const std::string &text, const char *word) {
  std::size_t count = 0U;
  for (std::size_t at = text.find(word); at != std::string::npos;
       at = text.find(word, at + 1U)) {
    ++count;
  }
  return count;
}

void check_window_layout(const fs::path &root) {
  const std::string path = (root / "Island.project").string();
  const std::string all = draw_frame(path.c_str());
  check((all.find("All") != std::string::npos) &&
            (all.find("Scripting") != std::string::npos) &&
            (all.find("Physics") != std::string::npos) &&
            (all.find("Saves") != std::string::npos),
        "the window lists All and each category");
  check((occurrences(all, "Apply") == 1U) &&
            (occurrences(all, "Revert") == 1U) &&
            (occurrences(all, "Restore Defaults") == 1U),
        "one action row serves the whole window");

  static_cast<void>(
      engine::core::cvar_set_string("editor.project_settings_page", "physics"));
  const std::string physics = draw_frame(path.c_str());
  check((physics.find("Layer Names") != std::string::npos) &&
            (physics.find("Instructions per frame") == std::string::npos) &&
            (physics.find("Largest save (MiB)") == std::string::npos) &&
            (occurrences(physics, "Apply") == 1U),
        "the Physics page shows the physics settings alone, and the one "
        "action row");
  static_cast<void>(
      engine::core::cvar_set_string("editor.project_settings_page", "saves"));
  const std::string saves = draw_frame(path.c_str());
  check((saves.find("Largest save (MiB)") != std::string::npos) &&
            (saves.find("Layer Names") == std::string::npos),
        "the Saves page shows the save limit alone");
  static_cast<void>(
      engine::core::cvar_set_string("editor.project_settings_page", "nope"));
  const std::string unknown = draw_frame(path.c_str());
  check((unknown.find("Instructions per frame") != std::string::npos) &&
            (unknown.find("Largest save (MiB)") != std::string::npos),
        "a page the window does not have shows All");
  static_cast<void>(
      engine::core::cvar_set_string("editor.project_settings_page", "all"));
}

void check_combined_save(const fs::path &root) {
  const fs::path file = root / "Combined.project";
  const std::string original = write_plain_project(file);
  check(!original.empty(), "write a project for the combined save");
  const std::string path = file.string();
  set_running_defaults();
  static_cast<void>(engine::runtime::set_save_slot_limit(
      engine::runtime::kDefaultSaveSlotLimitBytes));
  std::unique_ptr<ct::ProjectDocument> doc(new (std::nothrow)
                                               ct::ProjectDocument());
  check((doc != nullptr) &&
            ct::read_project_document(path.c_str(), doc.get()).has_value(),
        "read the project for its drafts");
  if (doc == nullptr) {
    return;
  }
  const ProjectSettingsDrafts saved = project_settings_drafts(*doc);
  check(save_project_settings_drafts(path.c_str(), saved, saved, nullptr) &&
            (read_all(file) == original),
        "with nothing changed, Apply writes nothing");

  ProjectSettingsDrafts drafts = saved;
  drafts.scripting = ProjectSettingsDraft{2500000, 128};
  drafts.saveMiB = 0; // refused: below 1 MiB
  check(!save_project_settings_drafts(path.c_str(), drafts, saved, nullptr) &&
            (read_all(file) == original) &&
            running_is(sc::kDefaultInstructionLimit, sc::kDefaultMemoryLimit),
        "one refused category stops the save: nothing written or applied");

  drafts.saveMiB = 32;
  check(save_project_settings_drafts(path.c_str(), drafts, saved, nullptr),
        "Apply saves two changed categories");
  check(ct::read_project_document(path.c_str(), doc.get()).has_value() &&
            doc->scriptLimits.instructionLimitSet &&
            (doc->scriptLimits.instructionLimit == 2500000U) &&
            (doc->scriptLimits.memoryLimitMiB == 128U) &&
            doc->saveSettings.maxSlotMiBSet &&
            (doc->saveSettings.maxSlotMiB == 32U) &&
            (std::strcmp(doc->collisionLayers.names[0],
                         saved.layers.names[0]) == 0) &&
            (std::strcmp(doc->mainScript, "assets/main.lua") == 0),
        "the document holds both, the unchanged layers and every other field");
  check(running_is(2500000, 128U * kMiB) &&
            (engine::runtime::save_slot_limit() == 32U * kMiB),
        "both are in force at once");

  const ProjectSettingsDrafts now = project_settings_drafts(*doc);
  check(save_project_settings_drafts(path.c_str(), saved, now, nullptr) &&
            (read_all(file) == original),
        "applying the defaults back leaves the document byte-identical");
  set_running_defaults();
  static_cast<void>(engine::runtime::set_save_slot_limit(
      engine::runtime::kDefaultSaveSlotLimitBytes));
}

/// Render layer names (#1492): a refused name stops the save with nothing
/// written or applied; a valid set is written, becomes the project's render
/// layers and labels the Inspector's render bits; clearing them back
/// leaves the document byte-identical.
void check_rendering(const fs::path &root) {
  const fs::path file = root / "Rendering.project";
  const std::string original = write_plain_project(file);
  check(!original.empty(), "write a project for the render names");
  const std::string path = file.string();
  engine::runtime::set_project_render_layers(ct::ProjectRenderLayers{});
  std::unique_ptr<ct::ProjectDocument> doc(new (std::nothrow)
                                               ct::ProjectDocument());
  if ((doc == nullptr) ||
      !ct::read_project_document(path.c_str(), doc.get()).has_value()) {
    check(false, "read the project for its render drafts");
    return;
  }
  const ProjectSettingsDrafts saved = project_settings_drafts(*doc);
  ProjectSettingsDrafts drafts = saved;
  std::snprintf(drafts.renderLayers.names[1],
                sizeof(drafts.renderLayers.names[1]), "%s", "Body");
  std::snprintf(drafts.renderLayers.names[2],
                sizeof(drafts.renderLayers.names[2]), "%s", "BODY");
  char problem[160] = {};
  check(project_rendering_problem(drafts.renderLayers, problem,
                                  sizeof(problem)) &&
            (std::strncmp(problem, "Layer 2's name", 14U) == 0),
        "a repeated render name is a problem naming its layer");
  check(!save_project_settings_drafts(path.c_str(), drafts, saved, nullptr) &&
            (read_all(file) == original) &&
            ct::render_layers_are_default(
                engine::runtime::project_render_layers()),
        "a refused render name stops the save: nothing written or applied");
  drafts.renderLayers.names[2][0] = '\0';
  check(save_project_settings_drafts(path.c_str(), drafts, saved, nullptr) &&
            ct::read_project_document(path.c_str(), doc.get()).has_value() &&
            (ct::find_render_layer(doc->renderLayers, "body") == 1) &&
            ct::collision_layers_are_default(doc->collisionLayers),
        "render names are written to the document's rendering section");
  check((ct::find_render_layer(engine::runtime::project_render_layers(),
                               "Body") == 1) &&
            (std::strcmp(inspector_layer_name(1U, LayerNameSet::Render),
                         "Body") == 0) &&
            (std::strcmp(inspector_layer_name(2U, LayerNameSet::Render),
                         "Layer 2") == 0),
        "the saved names label the Inspector's render bits");
  const ProjectSettingsDrafts now = project_settings_drafts(*doc);
  check(save_project_settings_drafts(path.c_str(), saved, now, nullptr) &&
            (read_all(file) == original),
        "clearing the render names leaves the document byte-identical");
  engine::runtime::set_project_render_layers(ct::ProjectRenderLayers{});
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  static_cast<void>(engine::core::initialize_cvars());
  register_project_settings();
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

  const fs::path root =
      fs::temp_directory_path() / "engine_editor_project_settings_test";
  std::error_code ec{};
  fs::remove_all(root, ec);
  fs::create_directories(root, ec);

  check_draft();
  check_problems();
  check_save(root);
  check_physics(root);
  check_saves(root);
  check_window(root);
  check_window_layout(root);
  check_combined_save(root);
  check_rendering(root);

  fs::remove_all(root, ec);
  ImGui::DestroyContext();
  engine::core::shutdown_cvars();
  engine::core::shutdown_logging();
  return g_tests.finish("editor_project_settings");
}
