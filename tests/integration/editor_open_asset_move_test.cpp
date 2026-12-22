// Verifies that what the editor has open, selected or listed follows an
// asset it moves, with the production pipeline running headless and the
// real asset packer behind asset_move. Each check opens what it needs:
// - a material, a Particle System and a Post Profile stay open across a
//   rename and across their folder's move with their unsaved edits and
//   undo history, and Save writes the file where it is now, never one
//   where it was;
// - an open material keeps a parent that was renamed;
// - a file the move itself rewrote is no outside change, while one changed
//   outside the editor still asks before it is written over;
// - an asset or a scene waiting behind an unsaved-changes prompt opens
//   where it is once the prompt resolves;
// - Recent Scenes lists a renamed scene in its place under its new name,
//   for the next session too;
// - the Inspector's asset or folder, the folder the Assets panel lists, now
//   and when the project is next opened, the ones it steps back through and
//   the sources it shows open follow, and what a move does not carry stays.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <new>
#include <string>
#include <system_error>

#include "../unit/editor_scene_document_fixture.h"
#include "editor_asset_documents.h"
#include "editor_asset_index.h"
#include "editor_asset_move.h"
#include "editor_commands.h"
#include "editor_material_edit.h"
#include "editor_particle_edit.h"
#include "editor_post_profile_edit.h"
#include "editor_reimport.h"
#include "editor_scene_document.h"
#include "editor_session.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"
#include "engine/core/console.h"
#include "engine/editor/editor.h"
#include "engine/engine.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/world.h"

#include "../asset_root.h"
#include "../test_harness.h"
#include "../tool_run.h"

#ifndef ENGINE_TEST_ASSET_PACKER
#error "ENGINE_TEST_ASSET_PACKER names the asset packer"
#endif

namespace {

namespace fs = std::filesystem;
namespace rt = engine::runtime;
using namespace engine::editor;

engine::tests::TestContext g_tests{};

constexpr const char *kProject = "editor_open_asset_move_project";
constexpr const char *kStateFolder = "editor_open_asset_move_state";
constexpr const char *kRecentFolder = "editor_open_asset_move_recent";
constexpr const char *kMount = "assets/";

/// The three asset editors, in editor_asset_documents' order.
enum Editor : std::size_t { kMaterial, kParticles, kProfile };

/// Where the project's three editable assets are.
struct OpenAssets final {
  const char *material;
  const char *particles;
  const char *profile;
};

/// An edit of each: the value its editor is left holding unsaved.
struct Edits final {
  float roughness;
  float rate;
  float exposure;
};

/// The file on disk of the asset at `virtualPath`.
std::string on_disk(const char *virtualPath) {
  return std::string(kProject) + "/" + (virtualPath + std::strlen(kMount));
}

bool exists(const char *virtualPath) {
  std::error_code ec{};
  return fs::exists(on_disk(virtualPath), ec);
}

bool write_text(const char *virtualPath, const std::string &text) {
  std::ofstream out(on_disk(virtualPath), std::ios::binary | std::ios::trunc);
  out << text;
  out.close();
  return out.good();
}

bool file_holds(const char *virtualPath, const std::string &text) {
  std::ifstream in(on_disk(virtualPath), std::ios::binary);
  const std::string held((std::istreambuf_iterator<char>(in)),
                         std::istreambuf_iterator<char>());
  return held.find(text) != std::string::npos;
}

bool give_identities() {
  return engine::tests::run_tool(
             {ENGINE_TEST_ASSET_PACKER, "--init-meta", kProject}) == 0;
}

/// The text a document names the asset at `virtualPath` by; "" without an
/// identity.
std::string reference_to(const char *virtualPath) {
  engine::content::AssetSidecar sidecar{};
  char text[engine::content::kAssetRefTextLength + 1U] = {};
  const bool named =
      (engine::content::read_asset_sidecar(on_disk(virtualPath).c_str(),
                                           &sidecar) ==
       engine::content::SidecarReadResult::Ok) &&
      engine::content::format_asset_ref(
          engine::core::AssetRef{sidecar.guid, 0U}, text, sizeof(text));
  return named ? std::string(text) : std::string();
}

/// A material of roughness 0.5 whose parent is base.mat, holding a member
/// this build does not read that names the script by its path.
std::string crate_text(const std::string &parent) {
  return "{\"version\": 4, \"parent\": \"" + parent +
         "\", \"roughness\": 0.5, \"tool\": \"assets/scripts/hop.lua\"}\n";
}

/// Writes the project: the three assets and the material's parent in
/// looks/, and a script in scripts/.
bool write_project() {
  std::error_code ec{};
  fs::remove_all(kProject, ec);
  fs::remove_all(kStateFolder, ec);
  fs::create_directories(on_disk("assets/looks"), ec);
  fs::create_directories(on_disk("assets/scripts"), ec);
  const bool parents = write_text("assets/looks/base.mat",
                                  "{\"version\": 4, \"metallic\": 0.5}\n") &&
                       write_text("assets/scripts/hop.lua", "return {}\n") &&
                       give_identities();
  return !ec && parents &&
         write_text("assets/looks/crate.mat",
                    crate_text(reference_to("assets/looks/base.mat"))) &&
         write_text("assets/looks/spark.particles",
                    "{\"version\": 1, \"rate\": 10}\n") &&
         write_text("assets/looks/dusk.postprofile",
                    "{\"version\": 1, \"exposure\": 2}\n") &&
         give_identities();
}

/// Runs `asset_move <from> <to>` and returns whether it moved, printing
/// why not.
bool move_asset(const char *from, const char *to) {
  engine::core::ConsoleResult result{};
  const std::string line = std::string("asset_move ") + from + " " + to;
  static_cast<void>(engine::core::console_execute(line.c_str(), &result));
  if (!result.ok) {
    std::fprintf(stderr, "%s: %s\n", line.c_str(), result.error);
  }
  return result.ok;
}

AssetDocumentRef document(Editor which) {
  AssetDocumentRef documents[kEditorAssetDocumentCount] = {};
  static_cast<void>(
      editor_asset_documents(documents, kEditorAssetDocumentCount));
  return documents[which];
}

/// Whether the editor has the asset at `path` open, with unsaved edits or
/// without.
bool holds(Editor which, const char *path, bool dirty) {
  const AssetDocumentRef ref = document(which);
  return ref.document->open && ref.document->found &&
         (std::strcmp(ref.document->virtualPath, path) == 0) &&
         (asset_document_is_dirty(*ref.document, *ref.history) == dirty);
}

bool all_hold(const OpenAssets &at, bool dirty) {
  return holds(kMaterial, at.material, dirty) &&
         holds(kParticles, at.particles, dirty) &&
         holds(kProfile, at.profile, dirty);
}

/// Saves as the panel's Save does; false, printing why, when refused.
bool save(Editor which) {
  const AssetDocumentRef ref = document(which);
  const bool saved =
      asset_document_save(*ref.document, *ref.history, ref.ops, false);
  if (!saved) {
    std::fprintf(stderr, "Save refused: %s\n", ref.document->lastSaveError);
  }
  return saved;
}

/// One finished edit in each editor, through the functions its panel calls.
void edit_roughness(float roughness) {
  MaterialEditorState &state = material_editor_state();
  const engine::renderer::Material before = state.buffer;
  const engine::renderer::MaterialTextureSlots slots = state.textureSlots;
  state.buffer.roughness = roughness;
  material_editor_apply_frame(before, slots, true, false);
}
void edit_rate(float rate) {
  ParticleEditorState &state = editor_session().particleEditor;
  const rt::ParticleSystemDesc before = state.buffer;
  state.buffer.rate = rate;
  particle_editor_apply_frame(state, before, true, false);
}
void edit_exposure(float exposure) {
  PostProfileEditorState &state = editor_session().postProfileEditor;
  const rt::PostProfile before = state.buffer;
  state.buffer.exposure = exposure;
  value_document_apply_frame(state, before, true, false);
}

/// Whether the file at `virtualPath` holds the value, read as the runtime
/// reads it; a material's is read as text, since the runtime keeps the
/// record it has.
bool holds_roughness(const char *virtualPath, float roughness) {
  char member[48] = {};
  std::snprintf(member, sizeof(member), "\"roughness\": %g",
                static_cast<double>(roughness));
  return file_holds(virtualPath, member);
}
bool holds_rate(const char *virtualPath, float rate) {
  rt::ParticleSystemDesc desc{};
  return rt::load_particle_system(virtualPath, &desc) && (desc.rate == rate);
}
bool holds_exposure(const char *virtualPath, float exposure) {
  rt::PostProfile profile{};
  return rt::load_post_profile(virtualPath, &profile) &&
         (profile.exposure == exposure);
}

/// Closes every asset editor, so a check opens only what it needs.
void close_editors() {
  reset_material_editor();
  reset_particle_editor(editor_session().particleEditor);
  reset_value_document(editor_session().postProfileEditor);
}

/// Opens the three at `at` and leaves `edits` unsaved in them.
bool open_edited(const OpenAssets &at, const Edits &edits) {
  close_editors();
  open_material_editor(at.material);
  open_particle_editor(editor_session().particleEditor, at.particles);
  open_value_document(editor_session().postProfileEditor, at.profile);
  edit_roughness(edits.roughness);
  edit_rate(edits.rate);
  edit_exposure(edits.exposure);
  return all_hold(at, true);
}

/// The three followed `how` from `before` to `after`: they are open there
/// with `edits` unsaved, and Save writes them there and nowhere else.
void check_followed(const char *how, const OpenAssets &before,
                    const OpenAssets &after, const Edits &edits) {
  const std::string prefix = std::string(how) + ": ";
  const auto check = [&prefix](bool passed, const char *what) {
    g_tests.check(passed, (prefix + what).c_str());
  };
  check(all_hold(after, true),
        "each is open where it is now, its edit still unsaved");
  check(save(kMaterial), "the material saves");
  check(save(kParticles), "the Particle System saves");
  check(save(kProfile), "the Post Profile saves");
  check(holds_roughness(after.material, edits.roughness),
        "the material's edit is in its file");
  check(holds_rate(after.particles, edits.rate),
        "the Particle System's edit is in its file");
  check(holds_exposure(after.profile, edits.exposure),
        "the Post Profile's edit is in its file");
  check(!exists(before.material) && !exists(before.particles) &&
            !exists(before.profile),
        "no file comes back where they were");
}

/// Renamed one by one, then moved with their folder. A rename leaves the
/// folder there, so a save to the old name would write a stray file.
void check_moves() {
  const OpenAssets first{"assets/looks/crate.mat",
                         "assets/looks/spark.particles",
                         "assets/looks/dusk.postprofile"};
  const OpenAssets renamed{"assets/looks/box.mat",
                           "assets/looks/ember.particles",
                           "assets/looks/dawn.postprofile"};
  const OpenAssets moved{"assets/finish/box.mat",
                         "assets/finish/ember.particles",
                         "assets/finish/dawn.postprofile"};
  const Edits early{0.25F, 40.0F, 4.0F};
  g_tests.check(open_edited(first, early) &&
                    move_asset(first.material, renamed.material) &&
                    move_asset(first.particles, renamed.particles) &&
                    move_asset(first.profile, renamed.profile),
                "three assets open with unsaved edits are renamed");
  check_followed("renamed", first, renamed, early);

  const Edits late{0.75F, 80.0F, 8.0F};
  g_tests.check(open_edited(renamed, late) &&
                    move_asset("assets/looks", "assets/finish"),
                "the folder three such assets are in moves");
  check_followed("moved with their folder", renamed, moved, late);
}

/// Undo and redo cross a move: the edits before it are still there.
void check_history() {
  close_editors();
  ParticleEditorState &state = editor_session().particleEditor;
  open_particle_editor(state, "assets/finish/ember.particles");
  const float saved = state.buffer.rate;
  edit_rate(saved + 10.0F);
  g_tests.check(move_asset("assets/finish/ember.particles",
                           "assets/finish/flare.particles") &&
                    state.history.undo() && (state.buffer.rate == saved) &&
                    holds(kParticles, "assets/finish/flare.particles", false),
                "undo takes back an edit made before the move, and the asset "
                "matches its file again");
  g_tests.check(state.history.redo() && save(kParticles) &&
                    holds_rate("assets/finish/flare.particles", saved + 10.0F),
                "redo makes it again, and it saves to the moved file");
}

/// The parent of an open material is renamed.
void check_parent_rename() {
  close_editors();
  open_material_editor("assets/finish/box.mat");
  edit_roughness(0.375F);
  const std::string parent = reference_to("assets/finish/base.mat");
  g_tests.check(
      move_asset("assets/finish/base.mat", "assets/finish/matte.mat") &&
          (std::strcmp(material_editor_state().parentVirtualPath,
                       "assets/finish/matte.mat") == 0),
      "an open material shows its parent's new name");
  g_tests.check(
      save(kMaterial) && holds_roughness("assets/finish/box.mat", 0.375F) &&
          !parent.empty() && file_holds("assets/finish/box.mat", parent),
      "it saves, still a child of the renamed parent");
}

/// The move rewrites the open material's own file, which names the script
/// by its path: first as the editor left it, then changed outside.
void check_rewritten_file() {
  close_editors();
  open_material_editor("assets/finish/box.mat");
  edit_roughness(0.125F);
  g_tests.check(
      move_asset("assets/scripts/hop.lua", "assets/scripts/jump.lua") &&
          file_holds("assets/finish/box.mat", "assets/scripts/jump.lua"),
      "a move rewrites the path an open asset's file names");
  g_tests.check(
      save(kMaterial) && holds_roughness("assets/finish/box.mat", 0.125F) &&
          file_holds("assets/finish/box.mat", "assets/scripts/jump.lua"),
      "which is no outside change: the edit saves over it, and the "
      "new path is kept");

  edit_roughness(0.25F);
  const bool changed = write_text(
      "assets/finish/box.mat", "{\"version\": 4, \"roughness\": 1, \"tool\": "
                               "\"assets/scripts/jump.lua\"}\n");
  g_tests.check(
      changed &&
          move_asset("assets/scripts/jump.lua", "assets/scripts/hop.lua") &&
          file_holds("assets/finish/box.mat", "assets/scripts/hop.lua") &&
          !save(kMaterial) && document(kMaterial).document->diskConflict &&
          holds_roughness("assets/finish/box.mat", 1.0F),
      "a rewritten file someone had changed is not written over");
}

/// The open Post Profile's file is changed outside, then renamed.
void check_outside_change() {
  close_editors();
  open_value_document(editor_session().postProfileEditor,
                      "assets/finish/dawn.postprofile");
  edit_exposure(3.0F);
  const bool changed = write_text("assets/finish/dawn.postprofile",
                                  "{\"version\": 1, \"exposure\": 16}\n");
  g_tests.check(changed &&
                    move_asset("assets/finish/dawn.postprofile",
                               "assets/finish/haze.postprofile") &&
                    !save(kProfile) &&
                    document(kProfile).document->diskConflict &&
                    holds_exposure("assets/finish/haze.postprofile", 16.0F),
                "a file changed outside the editor is not written over after "
                "a move");
  const AssetDocumentRef ref = document(kProfile);
  g_tests.check(
      asset_document_save(*ref.document, *ref.history, ref.ops, true) &&
          holds_exposure("assets/finish/haze.postprofile", 3.0F) &&
          !exists("assets/finish/dawn.postprofile"),
      "until the author chooses Overwrite");
}

/// The asset waiting to open behind the unsaved-changes prompt is renamed.
void check_waiting_asset() {
  close_editors();
  open_material_editor("assets/finish/box.mat");
  edit_roughness(0.5F);
  open_material_editor("assets/finish/matte.mat");
  g_tests.check(
      material_editor_prompt_open() &&
          move_asset("assets/finish/matte.mat", "assets/finish/satin.mat"),
      "the asset an unsaved-changes prompt will open is renamed");
  material_editor_prompt_choose_discard();
  g_tests.check(holds(kMaterial, "assets/finish/satin.mat", false),
                "Discard opens it under its new name");
  close_editors();
}

/// The path the Assets panel lists the asset at `virtualPath` by; "none"
/// when it lists none.
std::string listed_file(const char *virtualPath) {
  for (std::size_t i = 0U; i < asset_index_count(); ++i) {
    const AssetIndexEntry &entry = *asset_index_entry(i);
    if (std::strcmp(entry.virtualPath, virtualPath) == 0) {
      return entry.osPath;
    }
  }
  return "none";
}

/// The path it lists the project's folder `name` by; "none" when it lists
/// none.
std::string listed_folder(const char *name) {
  AssetChildFolderCache cache{};
  static_cast<void>(refresh_child_folder_cache("", &cache));
  for (const std::string &child : cache.children) {
    if (fs::path(child).filename() == name) {
      return child;
    }
  }
  return "none";
}

/// What the Inspector shows, compared as the panel highlights its row.
void check_selection() {
  const char *selected = editor_session().selectedAssetPath;
  select_asset(listed_file("assets/finish/box.mat").c_str());
  g_tests.check(
      move_asset("assets/finish/box.mat", "assets/finish/crate.mat") &&
          (listed_file("assets/finish/crate.mat") == selected),
      "the asset the Inspector shows is the renamed one");
  g_tests.check(move_asset("assets/finish", "assets/final") &&
                    (listed_file("assets/final/crate.mat") == selected),
                "it stays selected when its folder moves");
  select_asset(listed_folder("final").c_str());
  g_tests.check(move_asset("assets/final", "assets/looks") &&
                    (listed_folder("looks") == selected),
                "so does a folder that is selected itself");
  g_tests.check(move_asset("assets/scripts", "assets/code") &&
                    (listed_folder("looks") == selected),
                "a move of something else leaves the selection");
  select_asset("");
  g_tests.check(move_asset("assets/code", "assets/scripts") &&
                    (selected[0] == '\0'),
                "with nothing selected, nothing is after a move");
}

/// The folder the Assets panel lists, the ones it steps back through and
/// the sources it shows open.
void check_panel_folders() {
  ContentBrowserState &browser = editor_session().contentBrowser;
  const char *folder = browser.filter.folder;
  content_browser_navigate(listed_folder("scripts").c_str());
  content_browser_navigate(listed_folder("looks").c_str());
  content_browser_toggle_expanded(
      browser, listed_file("assets/looks/crate.mat").c_str());
  g_tests.check(move_asset("assets/looks", "assets/finish") &&
                    (listed_folder("finish") == folder),
                "the Assets panel goes on listing a folder that moves");
  g_tests.check(content_browser_expanded(
                    browser, listed_file("assets/finish/crate.mat").c_str()) &&
                    (browser.expandedCount == 1U),
                "a source it shows open in it stays open");
  g_tests.check(move_asset("assets/scripts", "assets/code") &&
                    (listed_folder("finish") == folder),
                "it stays there when another folder moves");
  content_browser_go_back();
  g_tests.check(listed_folder("code") == folder,
                "and Back steps to that one where it is now");
  g_tests.check(move_asset("assets/code", "assets/tools"),
                "the folder it lists moves again");
  content_browser_state_reset();
  content_browser_state_load_once();
  g_tests.check(listed_folder("tools") == folder,
                "and the project's next session lists it there");
}

/// The scene waiting to open behind the unsaved-changes prompt, at
/// `waiting` on disk, is renamed from `from` to `to`.
void check_waiting_scene(const char *what, const std::string &waiting,
                         const char *from, const char *to) {
  editor_session().document.unrecordedEdit = true;
  request_scene_open(waiting.c_str());
  const bool renamed = scene_document_prompt_open() && move_asset(from, to);
  scene_document_prompt_choose_discard();
  char opened[kMaxAssetIndexPath] = {};
  g_tests.check(
      renamed && !scene_document_prompt_open() &&
          asset_virtual_path(scene_document_path(), opened, sizeof(opened)) &&
          (std::strcmp(opened, to) == 0),
      what);
}

/// Whether Recent Scenes holds exactly these three, most recent first.
bool recent_scenes_are(const char *first, const char *second,
                       const char *third) {
  return (recent_scene_count() == 3U) &&
         (std::strcmp(recent_scene_at(0U), first) == 0) &&
         (std::strcmp(recent_scene_at(1U), second) == 0) &&
         (std::strcmp(recent_scene_at(2U), third) == 0);
}

/// Two of the recent scenes are renamed while a third is open: one in a
/// session that has read the list, one in a session that has not yet.
void check_recent_scenes() {
  g_tests.check(recent_scenes_are("kept.scene", "later.scene", "open.scene"),
                "the scenes opened under their new names are the recent ones");
  g_tests.check(move_asset("assets/later.scene", "assets/next.scene") &&
                    recent_scenes_are("kept.scene", "next.scene", "open.scene"),
                "Recent Scenes lists a renamed scene in its place under its "
                "new name");
  recent_scenes_forget();
  g_tests.check(
      move_asset("assets/open.scene", "assets/first.scene") &&
          recent_scenes_are("kept.scene", "next.scene", "first.scene"),
      "and one renamed before the session read the list");
  recent_scenes_forget();
  g_tests.check(recent_scenes_are("kept.scene", "next.scene", "first.scene"),
                "the next session reads the new names");
}

/// The Assets panel names a scene from the asset root as the editor was
/// given it, a file dialog and Recent Scenes by its absolute path; it
/// follows a rename either way.
void check_scenes() {
  engine::tests::RecentScenesGuard recent;
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  if ((world == nullptr) || !recent.arm(kRecentFolder)) {
    g_tests.fail("set up a world for the scenes");
    return;
  }
  editor_set_world(world.get());
  g_tests.check(
      perform_scene_save_as(on_disk("assets/next.scene").c_str()) &&
          perform_scene_save_as(on_disk("assets/spare.scene").c_str()) &&
          perform_scene_save_as(on_disk("assets/open.scene").c_str()),
      "three scenes are saved, the last of them open");
  check_waiting_scene("a scene waiting behind the unsaved-changes prompt "
                      "opens under its new name",
                      on_disk("assets/next.scene"), "assets/next.scene",
                      "assets/later.scene");
  std::error_code ec{};
  check_waiting_scene(
      "so does one named by its absolute path",
      fs::absolute(on_disk("assets/spare.scene"), ec).generic_string(),
      "assets/spare.scene", "assets/kept.scene");
  check_recent_scenes();
  editor_set_world(nullptr);
  g_tests.check(recent.disarm(), "the real recent-scenes file is untouched");
}

bool bridge_is_playing() noexcept { return false; }
bool bridge_is_paused() noexcept { return false; }

void set_packer_env(const char *value) {
#if defined(_WIN32)
  static_cast<void>(_putenv_s("ENGINE_ASSET_PACKER", value));
#else
  static_cast<void>(setenv("ENGINE_ASSET_PACKER", value, 1));
#endif
}

void run_checks() {
  // The panel's own state goes beside the project, not to the developer's.
  content_browser_state_set_directory_override_for_tests(kStateFolder);
  content_browser_state_reset();
  g_tests.check(rebuild_asset_index(), "index the project");
  check_moves();
  check_history();
  check_parent_rename();
  check_rewritten_file();
  check_outside_change();
  check_waiting_asset();
  check_selection();
  check_panel_folders();
  check_scenes();
  content_browser_state_reset();
  content_browser_state_set_directory_override_for_tests("");
}

/// Bootstraps the engine on the project and runs the checks.
void run_engine() {
  rt::EditorBridge bridge{};
  bridge.is_playing = &bridge_is_playing;
  bridge.is_paused = &bridge_is_paused;
  rt::set_editor_bridge(&bridge);
  engine::EngineConfig config{};
  config.core.platform.headless = true;
  config.assetMount = "assets";
  config.assetRoot = kProject;
  const std::string engineRoot = engine::tests::engine_root_path();
  config.engineRoot = engineRoot.c_str();
  config.editorAssetRoot = kProject;
  config.editorScenePath = "editor_open_asset_move_missing.scene";
  if (!engine::bootstrap(config)) {
    g_tests.fail("bootstrap");
  } else {
    std::unique_ptr<ReimportQueue> queue(new (std::nothrow) ReimportQueue());
    engine::EnginePipeline pipeline;
    if ((queue == nullptr) || !register_asset_move_command(queue.get())) {
      g_tests.fail("register the move command");
    } else if (!pipeline.initialize(0U)) {
      g_tests.fail("initialize the pipeline");
    } else {
      run_checks();
    }
    static_cast<void>(
        engine::core::console_unregister("asset_move", queue.get()));
    pipeline.teardown();
    engine::shutdown();
  }
  rt::set_editor_bridge(nullptr);
}

} // namespace

int main() {
  set_packer_env(ENGINE_TEST_ASSET_PACKER);
  if (!write_project()) {
    g_tests.fail("write the project");
    return g_tests.finish("editor open asset move tests");
  }
  run_engine();
  std::error_code ec{};
  fs::remove_all(kProject, ec);
  fs::remove_all(kStateFolder, ec);
  fs::remove_all(kRecentFolder, ec);
  return g_tests.finish("editor open asset move tests");
}
