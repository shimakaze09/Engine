// Verifies that what is copied in the project's asset folder together with its
// .meta becomes an asset of its own in the editor (#1649), with the production
// pipeline running headless and the real asset packer behind it:
// - a model copied beside itself under another name, with all it was cooked
//   to, is cooked by itself: its mesh, prefab and materials are its own, one
//   its author changed is as they left it, and it is placed with its own mesh;
// - a folder copied whole is the same, and either model is reimported without
//   the other;
// - the original keeps its identity, its files byte for byte, and what uses
//   it;
// - a model copied without what its cook made is cooked too, and asset_refresh
//   names the copy and what it was copied of;
// - a copied texture and material are assets a document can name;
// - one that is put in place of another asset takes its place, so what used
//   that one uses the copy;
// - a folder copied while no editor was open is told when the project is
//   opened, before anything of it is catalogued;
// - each is said once in the Log, and nothing of it is an error.

#include <filesystem>
#include <map>
#include <string>
#include <system_error>

#include "../environment.h"
#include "../model_files.h"
#include "editor_import_models.h"

#ifndef ENGINE_TEST_ASSET_PACKER
#error "ENGINE_TEST_ASSET_PACKER names the asset packer"
#endif

namespace {

using namespace engine::tests::import_project;

/// The identity of the first model, which the project keeps from one run to
/// the next.
engine::core::AssetGuid g_coin{};

/// What the Log says of a copy that is the only one.
std::string said_of(const char *copy, const char *original) {
  return std::string("assets/") + copy + ": this copy of assets/" + original +
         " has an identity of its own now; what uses the original still does";
}

/// What every file in the project's folder `folder` that is named after `stem`
/// holds, by what its name adds to that.
std::map<std::string, std::string> files_of(const char *folder,
                                            const std::string &stem) {
  std::map<std::string, std::string> files{};
  for (const std::string &name :
       engine::tests::files_named_after(in_project(folder), stem)) {
    files[name.substr(stem.size())] = read_bytes(in_project(folder) / name);
  }
  return files;
}

/// The text of an identity, as a document names it.
std::string text_of(const engine::core::AssetGuid &guid) {
  char text[engine::content::kAssetGuidTextLength + 1U] = {};
  static_cast<void>(
      engine::content::format_asset_guid(guid, text, sizeof(text)));
  return text;
}

bool holds(const std::string &text, const std::string &wanted) {
  return text.find(wanted) != std::string::npos;
}

/// A model copied beside itself with its sidecar and all it was cooked to.
void check_copied_beside(engine::EnginePipeline &pipeline) {
  g_tests.check(
      copy_model_with_materials("cast/page",
                                "5b0e6a17-3c92-4d48-a1f5-90c7e2d8b364") &&
          come_back(pipeline) &&
          write_bytes("cast/page.Wood.mat",
                      "{\n  \"version\": 4,\n  \"roughness\": 0.375\n}\n") &&
          come_back(pipeline),
      "a model is imported, and one of its materials changed");
  const engine::core::AssetGuid page = guid_of("cast/page.gltf");
  const engine::content::AssetId id = mesh_id("cast/page.gltf");
  const std::map<std::string, std::string> original = files_of("cast", "page");
  const std::size_t before = editor_session().imports.status().imported;
  LogWatch errors(engine::core::LogLevel::Error, "");
  LogWatch told(engine::core::LogLevel::Info, "an identity of its own");
  g_tests.check(engine::tests::copy_files_named_after(in_project("cast"),
                                                      "page", "squire") &&
                    come_back(pipeline),
                "it is copied beside itself");
  g_tests.check(
      (told.count() == 1U) &&
          told.is(said_of("cast/squire.gltf", "cast/page.gltf").c_str()) &&
          (editor_session().imports.status().imported == before + 1U) &&
          (errors.count() == 0U),
      "the copy is told, once, and the only one that is cooked");

  const engine::core::AssetGuid squire = guid_of("cast/squire.gltf");
  const std::map<std::string, std::string> copy = files_of("cast", "squire");
  g_tests.check(engine::core::asset_guid_is_valid(squire) &&
                    !(squire == page) && (mesh_id("cast/squire.gltf") != 0U) &&
                    (mesh_id("cast/squire.gltf") != id) &&
                    (place("cast/squire.gltf") == mesh_id("cast/squire.gltf")),
                "it has a mesh of its own, which it is placed with");
  g_tests.check(copy.contains(".prefab") &&
                    holds(copy.at(".prefab"), text_of(squire)) &&
                    !holds(copy.at(".prefab"), text_of(page)) &&
                    (path_of("cast/squire.gltf", "prefab") ==
                     "assets/cast/squire.prefab") &&
                    (path_of("cast/squire.gltf", "Skin.mat") ==
                     "assets/cast/squire.Skin.mat"),
                "and a prefab that shows it, in materials of its own");
  g_tests.check((copy.size() == original.size()) &&
                    holds(copy.at(".Wood.mat"), "0.375") &&
                    (path_of("cast/squire.gltf", "Wood.mat") ==
                     "assets/cast/squire.Wood.mat"),
                "the changed one is as its author left it");
  g_tests.check(
      (id != 0U) && (mesh_id("cast/page.gltf") == id) &&
          (path_of("cast/page.gltf", "mesh") == "assets/cast/page.mesh") &&
          (path_of("cast/page.gltf", "Skin.mat") ==
           "assets/cast/page.Skin.mat") &&
          (files_of("cast", "page") == original),
      "and the original is the asset it was, byte for byte");
}

/// A folder duplicated with all that is in it.
void check_copied_folder(engine::EnginePipeline &pipeline) {
  g_tests.check(copy_model("props/coin") && come_back(pipeline),
                "a model is copied in");
  g_coin = guid_of("props/coin.gltf");
  const engine::content::AssetId id = mesh_id("props/coin.gltf");
  const std::map<std::string, std::string> original = files_of("props", "coin");
  LogWatch errors(engine::core::LogLevel::Error, "");
  LogWatch told(engine::core::LogLevel::Info, "an identity of its own");
  LogWatch news(engine::core::LogLevel::Info, "");
  std::error_code ec{};
  fs::copy(in_project("props"), in_project("props - Copy"),
           fs::copy_options::recursive, ec);
  g_tests.check(
      !ec && come_back(pipeline) && (told.count() == 1U) &&
          told.is(said_of("props - Copy/coin.gltf", "props/coin.gltf").c_str()),
      "its folder is copied whole");
  g_tests.check((news.count() == 3U) &&
                    news.says("imported assets/props - Copy/coin.gltf"),
                "the Log says that a folder is new, what is a copy in it, and "
                "that it is cooked, and no more");
  g_tests.check((mesh_id("props - Copy/coin.gltf") != 0U) &&
                    (mesh_id("props - Copy/coin.gltf") != id) &&
                    (parts_of("props - Copy/coin.gltf") > 0U) &&
                    exists("props - Copy.meta"),
                "the model in the copy is one of its own");
  g_tests.check(
      (id != 0U) && (mesh_id("props/coin.gltf") == id) &&
          (path_of("props/coin.gltf", "mesh") == "assets/props/coin.mesh") &&
          (files_of("props", "coin") == original),
      "and the one that was copied is as it was");
  g_tests.check(reimport_doubled(pipeline, "props - Copy/coin.gltf") &&
                    (files_of("props", "coin") == original),
                "Reimport of the copy leaves the original's files alone");
  const std::string copied = cooked_bytes("props - Copy/coin");
  g_tests.check(
      reimport_doubled(pipeline, "props/coin.gltf") &&
          (cooked_bytes("props - Copy/coin") == copied) &&
          (read_bytes(in_project("props/coin.mesh")) != original.at(".mesh")),
      "and one of the original the copy's");
  g_tests.check(errors.count() == 0U, "nothing of it is an error");
}

/// The same without what the cook made, as a folder has it that is copied out
/// of version control, taken in by an agent.
void check_copied_sources(engine::EnginePipeline &pipeline) {
  LogWatch errors(engine::core::LogLevel::Error, "");
  g_tests.check(copy_files("props/coin", "pack/coin", kSourceFiles) &&
                    run("asset_refresh").ok && printed_since(0U, "copies: 1") &&
                    printed_since(0U, "copy: assets/pack/coin.gltf") &&
                    printed_since(0U, "copy_of: assets/props/coin.gltf"),
                "asset_refresh names a copied model, and what it is a copy of");
  g_tests.check(settle(pipeline) && exists("pack/coin.mesh") &&
                    (place("pack/coin.gltf") == mesh_id("pack/coin.gltf")) &&
                    (mesh_id("pack/coin.gltf") != mesh_id("props/coin.gltf")) &&
                    (errors.count() == 0U),
                "which is cooked, and placed as itself");
  g_tests.check(run("asset_refresh").ok && printed_since(0U, "copies: 0") &&
                    settle(pipeline),
                "and is no copy any more the next time");
}

/// A folder of files that are not cooked, and one of them put over another.
void check_copied_pictures(engine::EnginePipeline &pipeline) {
  g_tests.check(
      copy_picture("looks/gold.png") &&
          write_bytes("looks/gold.mat", "{\"version\": 4}") &&
          write_bytes("looks/iron.png",
                      read_bytes(in_project("looks/gold.png")) + "iron") &&
          come_back(pipeline),
      "two textures and a material are copied in");
  const engine::core::AssetGuid gold = guid_of("looks/gold.png");
  const engine::core::AssetGuid iron = guid_of("looks/iron.png");
  LogWatch told(engine::core::LogLevel::Info, "an identity of its own");
  std::error_code ec{};
  fs::copy(in_project("looks"), in_project("a look"),
           fs::copy_options::recursive, ec);
  g_tests.check(!ec && come_back(pipeline) && (told.count() == 1U) &&
                    told.says("assets/a look/gold.mat: this copy of "
                              "assets/looks/gold.mat has") &&
                    told.says("(3 copies in all)"),
                "their folder is copied, and the first of three is named");
  char path[512] = {};
  g_tests.check(
      referable("a look/gold.png") && referable("a look/gold.mat") &&
          (guid_of("looks/gold.png") == gold) &&
          engine::runtime::editor_asset_display_path(
              engine::runtime::editor_asset_id({gold, 0U}), path,
              sizeof(path)) &&
          (std::string(path) == "assets/looks/gold.png"),
      "a document can name either, and one that did finds the original");

  g_tests.check(
      write_bytes("looks/iron.png", read_bytes(in_project("looks/gold.png"))) &&
          write_bytes("looks/iron.png.meta",
                      read_bytes(in_project("looks/gold.png.meta"))) &&
          come_back(pipeline),
      "one is copied over another, .meta and all");
  g_tests.check(
      (guid_of("looks/iron.png") == iron) &&
          (guid_of("looks/gold.png") == gold) && referable("looks/iron.png") &&
          (told.count() == 2U) &&
          told.is(said_of("looks/iron.png", "looks/gold.png").c_str()),
      "and is found by what named the one it replaced");
}

void check_first_run(engine::EnginePipeline &pipeline) {
  check_copied_beside(pipeline);
  check_copied_folder(pipeline);
  check_copied_sources(pipeline);
  check_copied_pictures(pipeline);
}

/// The project again, a folder of it copied since under a name before its own.
void check_copied_while_closed(engine::EnginePipeline &pipeline) {
  const engine::core::AssetGuid copy = guid_of("a copy/coin.gltf");
  g_tests.check(engine::core::asset_guid_is_valid(copy) && !(copy == g_coin) &&
                    (guid_of("props/coin.gltf") == g_coin),
                "opening the project gives the copy an identity of its own");
  LogWatch errors(engine::core::LogLevel::Error, "");
  g_tests.check(
      settle(pipeline) &&
          (place("a copy/coin.gltf") == mesh_id("a copy/coin.gltf")) &&
          (mesh_id("a copy/coin.gltf") != 0U) &&
          (path_of("props/coin.gltf", "mesh") == "assets/props/coin.mesh") &&
          (path_of("a copy/coin.gltf", "mesh") == "assets/a copy/coin.mesh") &&
          (errors.count() == 0U),
      "and its first frames cook it");
}

} // namespace

int main() {
  static_cast<void>(engine::tests::set_environment("ENGINE_ASSET_PACKER",
                                                   ENGINE_TEST_ASSET_PACKER));
  g_project = "editor_asset_copies_project";
  std::error_code ec{};
  fs::remove_all(g_project, ec);
  fs::create_directories(g_project, ec);
  // What an earlier run of the suite left may name the same paths.
  if (ec || !forget_identities()) {
    g_tests.fail("write the project");
    return g_tests.finish("editor asset copies tests");
  }
  run_engine(&check_first_run);
  fs::copy(in_project("props"), in_project("a copy"),
           fs::copy_options::recursive, ec);
  g_tests.check(!ec, "copy a folder whole while no editor is open");
  run_engine(&check_copied_while_closed);
  fs::remove_all(g_project, ec);
  return g_tests.finish("editor asset copies tests");
}
