// Verifies that the editor imports a file copied into the open project by
// itself (#1637, the first criterion of #150), with the production pipeline
// running headless, the editor's asset work done once a frame as its frame
// does it, and the real asset packer behind it:
// - opening a project imports a model it holds that was never cooked; opened
//   again with nothing changed it is only listed, and a texture copied in
//   before the editor's first frame is imported;
// - a glTF and a PNG copied in while the editor runs are left alone until
//   its window gets the focus back, and then have an identity, a record a
//   material or a scene can name, and a picture on their tile;
// - a model that does not cook is reported once with why, not again for a
//   change elsewhere, and is imported once its file is right and the buffer
//   it reads, which the report names, is beside it;
// - a model moved without its cooked files keeps them, what names its mesh
//   still finds it, and it can be placed in the scene;
// - one renamed there keeps its mesh's identity through a Reimport, and
//   through the editor's own Rename after it, which gives both one name, or
//   back to the name its mesh still has;
// - one renamed there with all it was cooked to is cooked under its new name,
//   once and without an error in the Log, keeps the identity of each file, and
//   has a material of it that is open with an unsaved edit stay open; saved
//   before the editor has looked at the folder again, that is written under its
//   new name and stays its author's, and another model copied in at the old
//   name takes nothing of the first one's;
// - one renamed there with all but a material that its author changed gets that
//   as it is, an asset of the author's own that has the name of another stays
//   theirs, and a second cook of the model, made by hand, does not have the
//   editor cook it over and over;
// - one copied beside itself, .meta and all, under another name is not cooked,
//   and leaves the original the assets it has, until its .meta is deleted;
// - what a model was cooked to, deleted while the model is there, is made
//   again and not said to be gone; a material its next Reimport no longer makes
//   is, at once, when a scene uses it (#1652);
// - a model copied in under the name of one that was deleted is not placed as
//   that one, whose cooked files are still there, but imported;
// - a model's folder copied whole, sidecars and cooked files included, leaves
//   the original's files as they are, whatever is done with the copy, which
//   has an identity of its own once its copied sidecar is deleted;
// - one copied without its cooked files is not cooked while the original is
//   there, and is once it is gone;
// - of two sources that cook to one name the first keeps it, and the second
//   takes it over when the first is gone;
// - a model with no mesh of its own is not placed, and the Log says whether
//   it is still being imported, why it could not be, or whose the mesh is;
// - nothing is taken in by itself while the scene plays, and what an agent
//   asks for then waits for Stop to be cooked;
// - asset_refresh and asset_import_status say all of it to an agent.

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <system_error>
#include <vector>

#include "editor_asset_documents.h"
#include "editor_asset_move.h"
#include "editor_asset_place.h"
#include "editor_material_edit.h"
#include "editor_reimport.h"
#include "engine/runtime/world.h"

#include "../cook_fixture.h"
#include "../environment.h"
#include "../model_files.h"
#include "editor_import_project.h"

#ifndef ENGINE_TEST_ASSET_PACKER
#error "ENGINE_TEST_ASSET_PACKER names the asset packer"
#endif
#ifndef ENGINE_TEST_MATERIALS_GLTF
#error "ENGINE_TEST_MATERIALS_GLTF names a model of four named materials"
#endif
#ifndef ENGINE_TEST_SOURCE_GLB
#error "ENGINE_TEST_SOURCE_GLB names a second source called as the model is"
#endif

namespace {

using namespace engine::tests::import_project;

/// Moves the project's file at `from` to `to` as a file manager does.
bool move_file(const char *from, const char *to) {
  std::error_code ec{};
  fs::create_directories(in_project(to).parent_path(), ec);
  fs::rename(in_project(from), in_project(to), ec);
  return !ec;
}

/// The files of a model an author knows of, and those its cook makes beside
/// them.
constexpr std::initializer_list<const char *> kSourceFiles = {
    ".gltf", ".gltf.meta", ".bin"};
constexpr std::initializer_list<const char *> kCookedFiles = {
    ".mesh", ".mesh.cookmeta", ".mesh.cookstamp", ".mesh.hull", ".prefab"};

/// Copies `files` of the project's model `from` to the model `to`, as copying
/// its folder with a file manager does.
bool copy_files(const std::string &from, const std::string &to,
                std::initializer_list<const char *> files) {
  bool copied = true;
  for (const char *file : files) {
    copied = write_bytes((to + file).c_str(),
                         read_bytes(in_project((from + file).c_str()))) &&
             copied;
  }
  return copied;
}

/// The bytes of all that the cook of the model `base` made.
std::string cooked_bytes(const std::string &base) {
  std::string bytes{};
  for (const char *file : kCookedFiles) {
    bytes += read_bytes(in_project((base + file).c_str()));
  }
  return bytes;
}

bool remove_from_project(const char *relative) {
  std::error_code ec{};
  return (fs::remove_all(in_project(relative), ec) > 0U) && !ec;
}

/// Puts the project's asset at `relative` in the scene, as the Inspector's
/// Place in Scene does, and returns the id of the mesh it shows; 0 when it
/// was not placed.
engine::content::AssetId place(const char *relative) {
  const engine::editor::AssetIndexEntry *entry = listed(relative);
  engine::runtime::MeshComponent mesh{};
  const bool placed = (entry != nullptr) &&
                      editor_session().world->get_mesh_component(
                          engine::editor::execute_asset_place(*entry), &mesh);
  return placed ? mesh.meshAssetId : 0U;
}

/// The project holds a model that was never cooked, as one cloned without its
/// cooked files does.
void check_opening(engine::EnginePipeline &pipeline) {
  g_tests.check(engine::core::asset_guid_is_valid(guid_of("props/start.gltf")),
                "opening the project gives a new model its identity");
  g_tests.check(settle(pipeline) && exists("props/start.mesh") &&
                    mesh_is_referable("props/start.gltf"),
                "and its first frames cook it");
}

/// The project again, as the last run left it.
void check_reopening(engine::EnginePipeline &pipeline) {
  LogWatch walks(engine::core::LogLevel::Trace, "asset catalog: ");
  g_tests.check(run_some_frames(pipeline) && (walks.count() == 0U) &&
                    (engine::editor::asset_index_count() > 0U),
                "a project opened with nothing changed is only listed");
}

/// The project once more, a folder of it copied whole since: nothing tells
/// which of the two models is the original.
void check_copied_while_closed(engine::EnginePipeline &pipeline) {
  const std::string cooked = cooked_bytes("pack/coin");
  g_tests.check(settle(pipeline) && (parts_of("a_copy/coin.gltf") > 0U) &&
                    (parts_of("pack/coin.gltf") > 0U),
                "each of two models with one identity shows its own parts");
  g_tests.check((editor_session().imports.status().imported == 0U) &&
                    (editor_session().imports.status().failed == 0U) &&
                    (cooked_bytes("a_copy/coin") == cooked) &&
                    (cooked_bytes("pack/coin") == cooked),
                "and neither is cooked");
}

/// And once more, with a file that comes when it has been catalogued.
void check_copied_while_opening(engine::EnginePipeline &pipeline) {
  g_tests.check(copy_picture("looks/early.png") && run_some_frames(pipeline) &&
                    settle(pipeline) && referable("looks/early.png") &&
                    exists("looks/.thumbnails/early.png.png"),
                "a texture copied in while the project opened is imported");
}

/// A model and a texture copied in with a file manager.
void check_copied_files(engine::EnginePipeline &pipeline) {
  g_tests.check(copy_model("props/coin") && copy_picture("looks/gold.png"),
                "copy a model and a texture in");
  g_tests.check(run_some_frames(pipeline) && !exists("props/coin.gltf.meta"),
                "nothing is imported while the author is still elsewhere");
  LogWatch imported(engine::core::LogLevel::Info, "imported assets/");
  LogWatch refusals(engine::core::LogLevel::Warning, "cannot place");
  engine::editor::look_for_asset_changes();
  g_tests.check(
      engine::tests::run_frames_until(pipeline, &advance,
                                      []() {
                                        return editor_session().imports.pending(
                                            "assets/props/coin.gltf");
                                      }) &&
          (place("props/coin.gltf") == 0U) &&
          refusals.says("still being imported"),
      "a model is not placed before its import is done");
  g_tests.check(settle(pipeline), "the editor imports what it found");
  g_tests.check(referable("looks/gold.png"),
                "the texture has an identity a material can name it by");
  g_tests.check(mesh_is_referable("props/coin.gltf"),
                "the model is cooked, and its mesh can be named by its");
  g_tests.check(exists("looks.meta") && !exists("props/coin.bin.meta"),
                "the new folder has one too, and the model's buffer none");
  const engine::editor::AssetIndexEntry *texture = listed("looks/gold.png");
  const engine::editor::AssetIndexEntry *model = listed("props/coin.gltf");
  g_tests.check((texture != nullptr) && texture->hasThumbnail &&
                    texture->hasSidecar &&
                    exists("looks/.thumbnails/gold.png.png"),
                "the texture's tile shows its picture");
  g_tests.check((model != nullptr) && (model->partCount > 0U) &&
                    (model->thumbnailPart != engine::editor::kNoAssetEntry),
                "the model's tile shows its mesh's, and opens to its parts");
  g_tests.check((imported.count() == 1U) &&
                    imported.says("assets/props/coin.gltf"),
                "one line in the Log names the model");
  g_tests.check((place("props/coin.gltf") == mesh_id("props/coin.gltf")) &&
                    (refusals.count() == 1U),
                "and then it is placed with its mesh");
}

/// A model the packer cannot read, until its author exports it again.
void check_broken_model(engine::EnginePipeline &pipeline) {
  LogWatch failures(engine::core::LogLevel::Error, "could not import");
  g_tests.check(write_bytes("props/ring.gltf", "{ not a glTF") &&
                    come_back(pipeline),
                "a file that is no glTF is copied in");
  const engine::editor::AssetImportStatus broken =
      editor_session().imports.status();
  g_tests.check((failures.count() == 1U) &&
                    failures.is("could not import assets/props/ring.gltf: "
                                "failed to parse glTF file") &&
                    (broken.failed == 1U) && (broken.left == 0U),
                "one error names it and says why, each once");
  const std::size_t from = engine::core::console_output_line_count();
  g_tests.check(
      run("asset_import_status").ok &&
          printed_since(from, "failed_source: assets/props/ring.gltf") &&
          printed_since(from, "failed_reason: failed to parse glTF file"),
      "asset_import_status tells an agent the same");
  LogWatch refusals(engine::core::LogLevel::Warning, "cannot place");
  g_tests.check((place("props/ring.gltf") == 0U) &&
                    refusals.says("not imported: failed to parse glTF file"),
                "and so does placing it");
  g_tests.check(copy_picture("looks/silver.png") && come_back(pipeline) &&
                    referable("looks/silver.png") && (failures.count() == 1U),
                "a change elsewhere does not try it again");
  g_tests.check(copy_gltf("props/ring") && come_back(pipeline) &&
                    (failures.count() == 2U) &&
                    failures.says("cannot load ring.bin (file not found)"),
                "a good export over it is tried, and fails for want of its "
                "buffer, by name");
  g_tests.check(copy_buffer("props/ring") && come_back(pipeline) &&
                    mesh_is_referable("props/ring.gltf") &&
                    (failures.count() == 2U) &&
                    (editor_session().imports.status().failed == 0U),
                "which imports it by being copied in beside it");
}

/// The files of a model that an author knows of, moved without those its
/// cook made.
void check_moved_model(engine::EnginePipeline &pipeline) {
  LogWatch errors(engine::core::LogLevel::Error, "");
  const engine::content::AssetId id = mesh_id("props/ring.gltf");
  g_tests.check(
      move_file("props/ring.gltf", "models/ring.gltf") &&
          move_file("props/ring.gltf.meta", "models/ring.gltf.meta") &&
          move_file("props/ring.bin", "models/ring.bin") && come_back(pipeline),
      "a model is moved to a new folder");
  g_tests.check((id != 0U) && (mesh_id("models/ring.gltf") == id),
                "what names its mesh still finds it");
  const engine::editor::AssetIndexEntry *model = listed("models/ring.gltf");
  g_tests.check((model != nullptr) && (model->partCount > 0U) &&
                    exists("props/ring.mesh") && !exists("models/ring.mesh"),
                "the model shows the parts it was cooked to where they are");
  g_tests.check(place("models/ring.gltf") == id,
                "it is placed with the mesh it was cooked to");
  g_tests.check((errors.count() == 0U) &&
                    (editor_session().imports.status().failed == 0U),
                "and nothing is reported");
}

/// Cooks the model at `relative` at twice its size, as an author does with
/// its import settings and Reimport.
bool reimport_doubled(engine::EnginePipeline &pipeline, const char *relative) {
  const std::string path = in_project(relative).string();
  engine::content::AssetSidecar sidecar{};
  if (engine::content::read_asset_sidecar(path.c_str(), &sidecar) !=
      engine::content::SidecarReadResult::Ok) {
    return false;
  }
  sidecar.hasMeshImport = true;
  sidecar.meshImport.scaleFactor = 2.0F;
  if (!engine::content::write_asset_sidecar(path.c_str(), sidecar)) {
    return false;
  }
  const auto id = editor_session().reimport.request(path.c_str());
  if (!id.has_value() || !settle(pipeline)) {
    return false;
  }
  const engine::editor::ReimportJob *job = editor_session().reimport.find(*id);
  return (job != nullptr) &&
         (job->state == engine::editor::ReimportState::Succeeded);
}

/// A model given another name, with its sidecar, in the folder it was cooked
/// in.
void check_renamed_model(engine::EnginePipeline &pipeline) {
  LogWatch errors(engine::core::LogLevel::Error, "");
  g_tests.check(copy_model("tiles/slab") && come_back(pipeline),
                "a model is imported");
  const engine::content::AssetId id = mesh_id("tiles/slab.gltf");
  g_tests.check(
      move_file("tiles/slab.gltf", "tiles/plate.gltf") &&
          move_file("tiles/slab.gltf.meta", "tiles/plate.gltf.meta") &&
          come_back(pipeline) && (id != 0U) &&
          (mesh_id("tiles/plate.gltf") == id),
      "renamed outside, it still has its mesh");
  const std::string mesh = read_bytes(in_project("tiles/slab.mesh"));
  g_tests.check(reimport_doubled(pipeline, "tiles/plate.gltf") &&
                    (read_bytes(in_project("tiles/slab.mesh")) != mesh) &&
                    !exists("tiles/plate.mesh") &&
                    (mesh_id("tiles/plate.gltf") == id),
                "Reimport cooks it to that mesh, which is the same asset");
  g_tests.check(
      engine::editor::register_asset_move_command(&editor_session().reimport),
      "register the editor's Rename");
  const std::string from = in_project("tiles/plate.gltf").generic_string();
  const std::string to = in_project("tiles/step.gltf").generic_string();
  g_tests.check(run(("asset_move " + from + " " + to).c_str()).ok &&
                    exists("tiles/step.mesh") && !exists("tiles/slab.mesh") &&
                    !exists("tiles/plate.gltf") &&
                    (mesh_id("tiles/step.gltf") == id),
                "and Rename gives the model and its mesh one name again");
  g_tests.check(move_file("tiles/step.gltf", "tiles/stair.gltf") &&
                    move_file("tiles/step.gltf.meta", "tiles/stair.gltf.meta"),
                "rename it outside once more");
  const std::string stair = in_project("tiles/stair.gltf").generic_string();
  g_tests.check(come_back(pipeline) &&
                    run(("asset_move " + stair + " " + to).c_str()).ok &&
                    exists("tiles/step.gltf") && !exists("tiles/stair.gltf") &&
                    exists("tiles/step.mesh") &&
                    (mesh_id("tiles/step.gltf") == id) &&
                    (parts_of("tiles/step.gltf") > 0U),
                "Rename takes it back to the name its mesh still has");
  static_cast<void>(engine::core::console_unregister(
      "asset_move", &editor_session().reimport));
  g_tests.check((errors.count() == 0U) && settle(pipeline),
                "nothing of it is reported");
}

/// Copies a model of four materials into the project as `base`.gltf, with the
/// identity `guid` and import settings that cook each material to a file of
/// its own.
bool copy_model_with_materials(const std::string &base,
                               const std::string &guid) {
  return write_bytes((base + ".gltf").c_str(),
                     read_bytes(ENGINE_TEST_MATERIALS_GLTF)) &&
         write_bytes((base + ".gltf.meta").c_str(),
                     "{\"schemaVersion\": 1, \"guid\": \"" + guid +
                         "\", \"importSettings\": "
                         "{\"primitivesAsSections\": true}}\n");
}

/// Opens the project's material at `relative` and gives it that roughness,
/// unsaved, as its panel does.
void edit_roughness(const char *relative, float roughness) {
  using namespace engine::editor;
  open_material_editor((std::string("assets/") + relative).c_str());
  MaterialEditorState &material = material_editor_state();
  const engine::renderer::Material before = material.buffer;
  material.buffer.roughness = roughness;
  material_editor_apply_frame(before, material.textureSlots, true, false);
}

/// Whether the project's material at `relative` is saved with that roughness.
bool roughness_is(const char *relative, const char *roughness) {
  return read_bytes(in_project(relative))
             .find(std::string("\"roughness\": ") + roughness) !=
         std::string::npos;
}

/// Gives every file in the project's folder `folder` that is named after
/// `from` the name `to` instead.
bool rename_all(const char *folder, const char *from, const char *to) {
  return engine::tests::rename_files_named_after(in_project(folder), from, to);
}

/// A model renamed together with everything beside it, whose stamp has the
/// names the files had.
void check_renamed_with_its_cook(engine::EnginePipeline &pipeline) {
  using namespace engine::editor;
  g_tests.check(copy_model_with_materials(
                    "cast/hero", "5b0e6a17-3c92-4d48-a1f5-90c7e2d8b364") &&
                    come_back(pipeline),
                "a model with materials is imported");
  const engine::content::AssetId id = mesh_id("cast/hero.gltf");
  const std::size_t imported = editor_session().imports.status().imported;
  edit_roughness("cast/hero.Skin.mat", 0.125F);
  const MaterialEditorState &material = material_editor_state();
  g_tests.check((id != 0U) && material_editor_is_dirty(),
                "one of its materials is open with an unsaved edit");
  LogWatch errors(engine::core::LogLevel::Error, "");
  g_tests.check(rename_all("cast", "hero", "knight") && come_back(pipeline) &&
                    come_back(pipeline),
                "all of it is renamed at once");
  g_tests.check(editor_session().imports.status().imported == imported + 1U,
                "it is cooked again, and once");
  g_tests.check((errors.count() == 0U) && exists("cast/knight.mesh") &&
                    exists("cast/knight.mesh.cookstamp") &&
                    !exists("cast/hero.mesh") &&
                    (mesh_id("cast/knight.gltf") == id) &&
                    (parts_of("cast/knight.gltf") > 0U),
                "it is cooked under its new name, its mesh is the same asset, "
                "and nothing is reported");
  g_tests.check(
      (std::strcmp(material.virtualPath, "assets/cast/knight.Skin.mat") == 0) &&
          material_editor_is_dirty() && (material.buffer.roughness == 0.125F),
      "the open material is the renamed one, its edit unsaved");
  g_tests.check(save_editor_document(material_editor_document(), false) &&
                    roughness_is("cast/knight.Skin.mat", "0.125") &&
                    !exists("cast/hero.Skin.mat"),
                "and is saved there");
  reset_material_editor();
}

/// All of it renamed once more, a material saved before the editor has looked,
/// and another model copied in at the name that left free.
void check_name_of_renamed_model(engine::EnginePipeline &pipeline) {
  using namespace engine::editor;
  const engine::content::AssetId id = mesh_id("cast/knight.gltf");
  LogWatch errors(engine::core::LogLevel::Error, "");
  edit_roughness("cast/knight.Skin.mat", 0.25F);
  g_tests.check(rename_all("cast", "knight", "page") &&
                    save_editor_document(material_editor_document(), false) &&
                    roughness_is("cast/page.Skin.mat", "0.25") &&
                    !exists("cast/knight.Skin.mat"),
                "a material saved right after a rename has its new name");
  reset_material_editor();
  g_tests.check(copy_model_with_materials(
                    "cast/knight", "c4d1f0a8-7e36-4b95-9d20-6a8b3e5f1c72") &&
                    come_back(pipeline) && (errors.count() == 0U),
                "another model is copied in at the old one");
  g_tests.check((id != 0U) && (place("cast/page.gltf") == id) &&
                    exists("cast/page.prefab") &&
                    roughness_is("cast/page.Skin.mat", "0.25"),
                "the first is placed with the mesh it had, and has all of its "
                "files, the saved one as it is");
  g_tests.check(
      (mesh_id("cast/knight.gltf") != 0U) &&
          (mesh_id("cast/knight.gltf") != id) &&
          (place("cast/knight.gltf") == mesh_id("cast/knight.gltf")) &&
          exists("cast/knight.prefab") && exists("cast/knight.Skin.mat") &&
          !roughness_is("cast/knight.Skin.mat", "0.25"),
      "and the other has files of its own");
}

/// Where the catalog has the asset `part` of the project's model at `model`;
/// empty when it has none.
std::string path_of(const char *model, const char *part) {
  char path[512] = {};
  return engine::runtime::editor_asset_display_path(
             engine::runtime::editor_asset_id(
                 {guid_of(model), engine::content::asset_local_id(part)}),
             path, sizeof(path))
             ? std::string(path)
             : std::string{};
}

/// rename_all, but for the files `from` with one of `left` after it.
bool rename_but_for(const std::string &folder, const std::string &from,
                    const std::string &to,
                    std::initializer_list<const char *> left) {
  bool renamed = true;
  for (const std::string &name :
       engine::tests::files_named_after(in_project(folder.c_str()), from)) {
    const std::string part = name.substr(from.size());
    if (std::find(left.begin(), left.end(), part) == left.end()) {
      renamed = move_file((folder + "/" + name).c_str(),
                          (folder + "/" + to + part).c_str()) &&
                renamed;
    }
  }
  return renamed;
}

/// A model whose material Wood its author changed, renamed without it and
/// without its Metal, for which a material of the author's own has the name.
void check_renamed_in_part(engine::EnginePipeline &pipeline) {
  using namespace engine::editor;
  g_tests.check(copy_model_with_materials(
                    "forge/saw", "72e4b9d0-5a1c-4f83-8d6e-3b90f7a2c145") &&
                    write_bytes("forge/drill.Metal.mat",
                                "{\n  \"version\": 4,\n  \"roughness\": 0.625\n"
                                "}\n") &&
                    come_back(pipeline),
                "a model with materials is imported, and a material");
  edit_roughness("forge/saw.Wood.mat", 0.375F);
  g_tests.check(
      save_editor_document(material_editor_document(), false) &&
          write_bytes("forge/saw.low.mesh",
                      read_bytes(in_project("forge/saw.mesh"))) &&
          write_bytes("forge/saw.low.mesh.cookstamp",
                      engine::tests::asset_stamp_text(guid_of("forge/saw.gltf"),
                                                      {"saw.low.mesh"})) &&
          come_back(pipeline),
      "one of the model's is changed, and it is cooked by hand to a "
      "second name");
  reset_material_editor();
  const engine::core::AssetGuid own = guid_of("forge/drill.Metal.mat");
  g_tests.check(engine::core::asset_guid_is_valid(own),
                "the material copied in is an asset of its own");

  LogWatch errors(engine::core::LogLevel::Error, "");
  LogWatch imported(engine::core::LogLevel::Info,
                    "imported assets/forge/drill.gltf");
  g_tests.check(
      rename_but_for("forge", "saw", "drill", {".Wood.mat", ".Metal.mat"}) &&
          come_back(pipeline),
      "all but two of its materials is renamed");
  g_tests.check(roughness_is("forge/drill.Wood.mat", "0.375") &&
                    !exists("forge/saw.Wood.mat") &&
                    (path_of("forge/drill.gltf", "Wood.mat") ==
                     "assets/forge/drill.Wood.mat"),
                "the changed one follows, as its author left it");
  g_tests.check((guid_of("forge/drill.Metal.mat") == own) &&
                    roughness_is("forge/drill.Metal.mat", "0.625") &&
                    referable("forge/drill.Metal.mat") &&
                    (path_of("forge/drill.gltf", "Metal.mat") !=
                     "assets/forge/drill.Metal.mat"),
                "the author's own is not the model's");
  // A file a cook could read has the editor try again what it could not import.
  g_tests.check(copy_picture("forge/tin.png") && come_back(pipeline) &&
                    (imported.count() == 1U) && (errors.count() == 0U),
                "it is cooked once, whatever comes beside it after, and "
                "nothing is reported");
}

/// A model copied beside itself with its sidecar and all it was cooked to.
void check_copied_beside(engine::EnginePipeline &pipeline) {
  const auto original = []() {
    return read_bytes(in_project("cast/page.mesh")) +
           read_bytes(in_project("cast/page.prefab")) +
           read_bytes(in_project("cast/page.Skin.mat")) +
           read_bytes(in_project("cast/page.mesh.cookstamp"));
  };
  const std::string cooked = original();
  const engine::content::AssetId id = mesh_id("cast/page.gltf");
  LogWatch refused(engine::core::LogLevel::Error, "could not import");
  g_tests.check(engine::tests::copy_files_named_after(in_project("cast"),
                                                      "page", "squire") &&
                    come_back(pipeline),
                "a model is copied beside itself");
  g_tests.check((refused.count() == 1U) &&
                    refused.says("assets/cast/squire.gltf: its .meta gives it "
                                 "the identity of assets/cast/page.gltf"),
                "it is not imported, and the reason names both");
  LogWatch unplaced(engine::core::LogLevel::Warning, "cannot place");
  g_tests.check((place("cast/squire.gltf") == 0U) &&
                    unplaced.says("the identity of assets/cast/page.gltf"),
                "the copy is not placed as the original");
  g_tests.check(
      (id != 0U) && (mesh_id("cast/page.gltf") == id) &&
          (path_of("cast/page.gltf", "mesh") == "assets/cast/page.mesh") &&
          (path_of("cast/page.gltf", "Skin.mat") ==
           "assets/cast/page.Skin.mat") &&
          (original() == cooked),
      "which has the assets and the files it had");
  g_tests.check(remove_from_project("cast/squire.gltf.meta") &&
                    come_back(pipeline) &&
                    mesh_is_referable("cast/squire.gltf") &&
                    (mesh_id("cast/squire.gltf") != id) &&
                    (mesh_id("cast/page.gltf") == id) &&
                    (original() == cooked) && (refused.count() == 1U),
                "without the copied sidecar the copy is a model of its own");
}

/// Another model copied in under the name of one that was deleted, when what
/// that one was cooked to is still there.
void check_name_of_deleted_model(engine::EnginePipeline &pipeline) {
  g_tests.check(copy_model("yard/post") && come_back(pipeline),
                "a model is imported");
  const engine::core::AssetGuid deleted = guid_of("yard/post.gltf");
  g_tests.check(mesh_is_referable("yard/post.gltf") &&
                    remove_from_project("yard/post.gltf") &&
                    remove_from_project("yard/post.gltf.meta") &&
                    come_back(pipeline) && exists("yard/post.mesh"),
                "and deleted, but not what it was cooked to");
  LogWatch refusals(engine::core::LogLevel::Warning, "cannot place");
  g_tests.check(copy_model("yard/post"), "another is copied in by its name");
  engine::editor::look_for_asset_changes();
  g_tests.check(
      engine::tests::run_frames_until(pipeline, &advance,
                                      []() {
                                        return editor_session().imports.pending(
                                            "assets/yard/post.gltf");
                                      }) &&
          (place("yard/post.gltf") == 0U) &&
          refusals.says("still being imported"),
      "it is not placed with the mesh of the deleted one");
  g_tests.check(settle(pipeline) && !(guid_of("yard/post.gltf") == deleted) &&
                    mesh_is_referable("yard/post.gltf") &&
                    (place("yard/post.gltf") == mesh_id("yard/post.gltf")),
                "and is with its own once it is imported");
}

/// Deletes every file in the project's folder `folder` that is named after
/// `base` but the model and its sidecar.
bool delete_cooked(const char *folder, const std::string &base) {
  std::vector<fs::path> cooked{};
  std::error_code ec{};
  for (const fs::directory_entry &entry :
       fs::directory_iterator(in_project(folder), ec)) {
    const std::string name = entry.path().filename().string();
    if (name.starts_with(base + ".") && !name.starts_with(base + ".gltf")) {
      cooked.push_back(entry.path());
    }
  }
  bool deleted = !ec && !cooked.empty();
  for (const fs::path &file : cooked) {
    deleted = fs::remove(file, ec) && deleted;
  }
  return deleted;
}

/// A scene that uses a material of a cooked model: the model's cooked files
/// are deleted, and then the model has that material no more.
void check_cooked_files_in_use(engine::EnginePipeline &pipeline) {
  const std::string model = "8c3f6e21-0b9d-4a57-92e4-d1a75f08b6c3";
  char skin[engine::content::kAssetRefTextLength + 1U] = {};
  g_tests.check(copy_model_with_materials("room/pump", model) &&
                    come_back(pipeline) &&
                    engine::content::format_asset_ref(
                        {guid_of("room/pump.gltf"),
                         engine::content::asset_local_id("Skin.mat")},
                        skin, sizeof(skin)) &&
                    write_bytes("room/hall.scene",
                                std::string("{\"version\": 6, \"used\": \"") +
                                    skin + "\"}") &&
                    come_back(pipeline),
                "a scene uses a material of an imported model");
  LogWatch gone(engine::core::LogLevel::Warning, "still use");
  g_tests.check(delete_cooked("room", "pump") && come_back(pipeline) &&
                    exists("room/pump.Skin.mat") && (gone.count() == 0U),
                "its cooked files, deleted, are made again, and not said to be "
                "gone");

  const std::string path = in_project("room/pump.gltf").string();
  std::string text = read_bytes(path);
  const std::size_t at = text.find("\"Skin\"");
  g_tests.check(
      (at != std::string::npos) &&
          write_bytes("room/pump.gltf", text.replace(at, 6U, "\"Hide\"")) &&
          editor_session().reimport.request(path.c_str()).has_value() &&
          settle(pipeline) && exists("room/pump.Hide.mat") &&
          !exists("room/pump.Skin.mat"),
      "with the material renamed in the model, Reimport makes "
      "another");
  g_tests.check((gone.count() == 1U) &&
                    gone.is("assets/room/pump.Skin.mat: the asset that was "
                            "here is gone, but assets/room/hall.scene still "
                            "uses it; bring it back, or choose another asset "
                            "there"),
                "which says at once that the scene used the first");
  g_tests.check(
      run("asset_refresh").ok && printed_since(0U, "missing: 1") &&
          printed_since(0U, "missing_asset: assets/room/pump.Skin.mat") &&
          printed_since(0U, "used_by: assets/room/hall.scene") &&
          settle(pipeline) && (gone.count() == 1U),
      "asset_refresh says so too, and the Log not again");
}

/// A folder duplicated with all that is in it: the copy of the model has the
/// original's identity, and so does the copy of its mesh.
void check_copied_folder(engine::EnginePipeline &pipeline) {
  const std::string original = cooked_bytes("props/coin");
  const std::size_t before = editor_session().imports.status().imported;
  LogWatch failures(engine::core::LogLevel::Error, "could not import");
  LogWatch claims(engine::core::LogLevel::Error, "claims the identity");
  g_tests.check(copy_files("props/coin", "kit/coin", kSourceFiles) &&
                    copy_files("props/coin", "kit/coin", kCookedFiles) &&
                    come_back(pipeline),
                "a model's folder is copied whole");
  g_tests.check((claims.count() == 2U) && claims.says("assets/kit/coin.") &&
                    claims.says("assets/props/coin."),
                "the Log says that two meshes, and two prefabs, share an "
                "identity");
  g_tests.check((parts_of("props/coin.gltf") > 0U) &&
                    (parts_of("kit/coin.gltf") > 0U) &&
                    (editor_session().imports.status().imported == before) &&
                    (cooked_bytes("props/coin") == original) &&
                    (cooked_bytes("kit/coin") == original),
                "each model shows its own, and neither is cooked again");
  g_tests.check(reimport_doubled(pipeline, "kit/coin.gltf") &&
                    (cooked_bytes("kit/coin") != original) &&
                    (cooked_bytes("props/coin") == original),
                "Reimport of the copy leaves the original's mesh alone");
  g_tests.check(reimport_doubled(pipeline, "props/coin.gltf") &&
                    (cooked_bytes("props/coin") != original),
                "and one of the original is still possible");
  const std::string doubled = cooked_bytes("props/coin");
  g_tests.check(remove_from_project("kit/coin.gltf.meta") &&
                    come_back(pipeline) && mesh_is_referable("kit/coin.gltf") &&
                    (mesh_id("kit/coin.gltf") != mesh_id("props/coin.gltf")),
                "without the copied sidecar the copy is a model of its own");
  g_tests.check((cooked_bytes("props/coin") == doubled) &&
                    (failures.count() == 0U),
                "which costs the original nothing");
}

/// The same without what the cook made, as a folder has it that is copied out
/// of version control.
void check_copied_sources(engine::EnginePipeline &pipeline) {
  const std::string original = cooked_bytes("kit/coin");
  const engine::content::AssetId id = mesh_id("kit/coin.gltf");
  LogWatch failures(engine::core::LogLevel::Error, "could not import");
  g_tests.check(copy_files("kit/coin", "pack/coin", kSourceFiles) &&
                    come_back(pipeline) && !exists("pack/coin.mesh") &&
                    (cooked_bytes("kit/coin") == original),
                "a model copied with its sidecar alone is not cooked");
  g_tests.check((failures.count() == 1U) &&
                    failures.says("assets/pack/coin.gltf: its .meta gives it "
                                  "the identity of assets/kit/coin.gltf"),
                "one error names both");
  LogWatch refusals(engine::core::LogLevel::Warning, "cannot place");
  g_tests.check((place("pack/coin.gltf") == 0U) &&
                    refusals.says("the identity of assets/kit/coin.gltf"),
                "it is not placed as the other one");
  g_tests.check(copy_picture("looks/copper.png") && come_back(pipeline) &&
                    (failures.count() == 1U),
                "a change elsewhere does not say it again");
  g_tests.check(remove_from_project("kit") && come_back(pipeline) &&
                    exists("pack/coin.mesh") && !exists("kit") && (id != 0U) &&
                    (mesh_id("pack/coin.gltf") == id) &&
                    (failures.count() == 1U),
                "with the original gone it is cooked in its own folder, and "
                "what named the original's mesh finds it");
}

/// coin.glb copied beside coin.gltf, which already cooks to coin.mesh.
void check_shared_name(engine::EnginePipeline &pipeline) {
  const std::string mesh = read_bytes(in_project("props/coin.mesh"));
  LogWatch failures(engine::core::LogLevel::Error, "could not import");
  g_tests.check(
      write_bytes("props/coin.glb", read_bytes(ENGINE_TEST_SOURCE_GLB)) &&
          come_back(pipeline),
      "a second source of the same name is copied in");
  g_tests.check((failures.count() == 1U) &&
                    failures.says("assets/props/coin.gltf") &&
                    failures.says("rename one"),
                "the Log names both and says what to do");
  LogWatch refusals(engine::core::LogLevel::Warning, "cannot place");
  g_tests.check((place("props/coin.glb") == 0U) &&
                    refusals.says("assets/props/coin.gltf"),
                "the second is not placed as the first");
  g_tests.check((read_bytes(in_project("props/coin.mesh")) == mesh) &&
                    mesh_is_referable("props/coin.gltf"),
                "what the first cooked to is as it was");
  std::error_code ec{};
  for (const char *file :
       {"props/coin.gltf", "props/coin.gltf.meta", "props/coin.bin"}) {
    static_cast<void>(fs::remove(in_project(file), ec));
  }
  g_tests.check(come_back(pipeline) && (failures.count() == 1U) &&
                    (read_bytes(in_project("props/coin.mesh")) != mesh) &&
                    mesh_is_referable("props/coin.glb"),
                "with the first gone the second is imported in its place");
}

/// A texture copied in while the scene plays.
void check_play(engine::EnginePipeline &pipeline) {
  editor_session().playState = PlayState::Playing;
  g_tests.check(copy_picture("looks/late.png"), "copy a texture during play");
  engine::editor::look_for_asset_changes();
  g_tests.check(run_some_frames(pipeline) && !exists("looks/late.png.meta"),
                "coming back to the editor leaves a playing scene alone");
  const engine::core::ConsoleResult refresh = run("asset_refresh");
  g_tests.check(refresh.ok && (refresh.integer == 1) &&
                    referable("looks/late.png"),
                "asset_refresh takes it in at once, and says one import is "
                "left");
  const engine::core::ConsoleResult paused = run("asset_import_status");
  g_tests.check(run_some_frames(pipeline) &&
                    !exists("looks/.thumbnails/late.png.png") && paused.ok &&
                    (std::strcmp(paused.text, "paused") == 0),
                "which waits, and asset_import_status says so");
  editor_session().playState = PlayState::Stopped;
  g_tests.check(settle(pipeline) && exists("looks/.thumbnails/late.png.png"),
                "Stop lets it go on");
  const engine::core::ConsoleResult idle = run("asset_import_status");
  g_tests.check(idle.ok && (std::strcmp(idle.text, "idle") == 0),
                "and nothing is left");
}

void check_first_run(engine::EnginePipeline &pipeline) {
  check_opening(pipeline);
  check_copied_files(pipeline);
  check_broken_model(pipeline);
  check_moved_model(pipeline);
  check_renamed_model(pipeline);
  check_renamed_with_its_cook(pipeline);
  check_name_of_renamed_model(pipeline);
  check_renamed_in_part(pipeline);
  check_copied_beside(pipeline);
  check_name_of_deleted_model(pipeline);
  check_cooked_files_in_use(pipeline);
  check_copied_folder(pipeline);
  check_copied_sources(pipeline);
  check_shared_name(pipeline);
  check_play(pipeline);
  const engine::core::ConsoleResult again = run("asset_refresh");
  g_tests.check(again.ok && (again.integer == 0),
                "with nothing new, asset_refresh leaves nothing to import");
}

} // namespace

int main() {
  static_cast<void>(engine::tests::set_environment("ENGINE_ASSET_PACKER",
                                                   ENGINE_TEST_ASSET_PACKER));
  g_project = "editor_asset_import_project";
  std::error_code ec{};
  fs::remove_all(g_project, ec);
  if (!copy_model("props/start")) {
    g_tests.fail("write the project");
    return g_tests.finish("editor asset import tests");
  }
  run_engine(&check_first_run);
  run_engine(&check_reopening);
  g_tests.check(copy_files("pack/coin", "a_copy/coin", kSourceFiles) &&
                    copy_files("pack/coin", "a_copy/coin", kCookedFiles),
                "copy a model's folder whole while no editor is open");
  run_engine(&check_copied_while_closed);
  run_engine(&check_copied_while_opening);
  fs::remove_all(g_project, ec);
  return g_tests.finish("editor asset import tests");
}
