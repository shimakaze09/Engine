// Verifies when the editor takes in what changed in the open project's asset
// folder (#1637), with the production pipeline running headless and the real
// asset packer behind it:
// - a model copied in is left alone until its folder has been still for a
//   moment, so a sidecar that arrives after it keeps the identity it has;
// - a folder that is never still is taken in after a minute all the same;
// - a file another program still has open to write waits until it is closed,
//   and nobody has to ask again, not even when closing it changes nothing,
//   where the system can tell;
// - what is copied in while imports are left is taken in before the next of
//   them starts;
// - what an import made is listed as soon as it is done, not when the folder
//   is next taken in, but while others are left at most for a twentieth of the
//   time;
// - Refresh, asset_refresh and new settings for its folder each try a model
//   again that did not cook, and what another cook is about to put in place
//   beside it does not;
// - a texture costs one walk of the folder, and any number of models two, so
//   what the editor writes there itself is not taken for a change.

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>

#include "engine/content/content_signature.h"
#include "engine/core/vfs.h"

#include "../environment.h"
#include "editor_import_project.h"

#ifndef ENGINE_TEST_ASSET_PACKER
#error "ENGINE_TEST_ASSET_PACKER names the asset packer"
#endif

namespace {

using namespace engine::tests::import_project;

const engine::editor::AssetImports &imports() {
  return editor_session().imports;
}

bool run_frame(engine::EnginePipeline &pipeline) {
  advance();
  return pipeline.execute_frame();
}

/// The editor's frame without its clock moving on.
void stand_still() { engine::editor::update_project_assets(g_nowNs); }

/// Runs frames, at least one, without the editor's clock moving on until
/// `count` sources were imported since the project was opened.
bool run_until_imported(engine::EnginePipeline &pipeline, std::size_t count) {
  return engine::tests::run_frames_until(pipeline, &stand_still, [count]() {
    return imports().status().imported >= count;
  });
}

/// Runs `frames` frames, a file of the project written again before each.
bool run_busy_frames(engine::EnginePipeline &pipeline, int frames) {
  static std::string bytes{};
  for (int i = 0; i < frames; ++i) {
    bytes += '.';
    if (!write_bytes("busy/log.txt", bytes) || !run_frame(pipeline)) {
      return false;
    }
  }
  return true;
}

/// A model whose sidecar is copied after it, as a file manager copies them.
void check_copy_under_way(engine::EnginePipeline &pipeline) {
  const fs::path source = fs::path(ENGINE_TEST_PROPS) / "coin.gltf";
  engine::content::AssetSidecar own{};
  g_tests.check(
      engine::content::read_asset_sidecar(source.string().c_str(), &own) ==
          engine::content::SidecarReadResult::Ok,
      "the sample's coin has an identity");
  g_tests.check(copy_model("props/coin"), "a model is copied in");
  engine::editor::look_for_asset_changes();
  g_tests.check(run_frame(pipeline) && !exists("props/coin.gltf.meta"),
                "the editor does not take it in as soon as it sees it");
  g_tests.check(write_bytes("props/coin.gltf.meta",
                            read_bytes(source.string() + ".meta")) &&
                    settle(pipeline),
                "its sidecar follows");
  g_tests.check((guid_of("props/coin.gltf") == own.guid) &&
                    mesh_is_referable("props/coin.gltf"),
                "and the model is imported under the identity it came with");
}

/// Something in the folder is written all the time.
void check_folder_that_is_never_still(engine::EnginePipeline &pipeline) {
  constexpr std::uint64_t kSecondNs = 1000000000ULL;
  g_tests.check(copy_picture("looks/gold.png"), "a texture is copied in");
  engine::editor::look_for_asset_changes();
  bool ran = run_busy_frames(pipeline, 8);
  g_nowNs += 55ULL * kSecondNs;
  ran = run_busy_frames(pipeline, 8) && ran;
  g_tests.check(ran && !exists("looks/gold.png.meta"),
                "a folder that changes is left alone for most of a minute");
  g_tests.check(run_busy_frames(pipeline, 12) && referable("looks/gold.png"),
                "after a minute it is taken in as it is");
  g_tests.check(settle(pipeline) && exists("looks/.thumbnails/gold.png.png"),
                "and the import goes on");
}

/// A file that a program is still writing has one that does not end in it.
void check_file_being_written(engine::EnginePipeline &pipeline) {
  const std::string bytes =
      read_bytes(fs::path(ENGINE_TEST_PROPS) / ".thumbnails" / "coin.mesh.png");
  const std::size_t half = bytes.size() / 2U;
  const std::string path = in_project("looks/held.png").string();
  LogWatch errors(engine::core::LogLevel::Error, "");
  std::ofstream copying(path, std::ios::binary);
  copying << bytes.substr(0U, half);
  copying.flush();
  const bool tells = engine::core::os_file_is_being_written(path.c_str());
  if (tells) {
    engine::editor::look_for_asset_changes();
    g_tests.check(run_some_frames(pipeline) && !exists("looks/held.png.meta"),
                  "a file still being written is left alone, however still "
                  "the folder is");
    const std::size_t from = engine::core::console_output_line_count();
    g_tests.check(run("asset_refresh").ok &&
                      printed_since(from, "being_written: 1") &&
                      !exists("looks/held.png.meta"),
                  "asset_refresh says that it waits");
  } else {
    std::printf("no program can tell here that a file is being written; the "
                "wait for one is not checked\n");
  }
  copying << bytes.substr(half);
  copying.close();
  g_tests.check(copying.good() &&
                    (tells ? settle(pipeline) : come_back(pipeline)) &&
                    referable("looks/held.png") &&
                    exists("looks/.thumbnails/held.png.png"),
                "it is imported once it is whole, without being asked for");
  g_tests.check(errors.count() == 0U, "and none of it is an error");
}

/// A whole file that a program still has open to write: once it is closed,
/// the folder is as it was.
void check_file_left_open(engine::EnginePipeline &pipeline) {
  g_tests.check(copy_picture("looks/open.png"), "a texture is copied in");
  const std::string path = in_project("looks/open.png").string();
  std::fstream open(path, std::ios::in | std::ios::out | std::ios::binary);
  if (!engine::core::os_file_is_being_written(path.c_str())) {
    g_tests.check(open.good() && come_back(pipeline) &&
                      referable("looks/open.png"),
                  "where no program can tell that, it is taken in as it is");
    return;
  }
  const std::optional<std::uint64_t> before =
      engine::content::content_signature(g_project);
  engine::editor::look_for_asset_changes();
  g_tests.check(open.good() && run_some_frames(pipeline) &&
                    !exists("looks/open.png.meta"),
                "a program that has it open keeps it waiting");
  open.close();
  g_tests.check(engine::content::content_signature(g_project) == before,
                "closing it changes nothing in the folder");
  g_tests.check(settle(pipeline) && referable("looks/open.png"),
                "and it is taken in all the same");
}

/// A texture copied in while three models wait for their cooks.
void check_copied_during_imports(engine::EnginePipeline &pipeline) {
  const std::size_t before = imports().status().imported;
  g_tests.check(copy_model("kit/a") && copy_model("kit/b") &&
                    copy_model("kit/c"),
                "three models are copied in");
  engine::editor::look_for_asset_changes();
  g_tests.check(engine::tests::run_frames_until(
                    pipeline, &advance,
                    []() { return imports().status().running[0] != '\0'; }) &&
                    copy_picture("looks/late.png"),
                "a texture follows while the first is being imported");
  engine::editor::look_for_asset_changes();
  g_tests.check(
      engine::tests::run_frames_until(
          pipeline, &advance, []() { return referable("looks/late.png"); }) &&
          (imports().status().imported == before + 1U) &&
          (imports().status().left >= 2U),
      "it can be used before the next model's import");
  g_tests.check(
      settle(pipeline) && (imports().status().imported == before + 4U) &&
          mesh_is_referable("kit/a.gltf") && mesh_is_referable("kit/b.gltf") &&
          mesh_is_referable("kit/c.gltf"),
      "and the others follow");
}

/// The parts and the picture of a model just imported, which its tile has only
/// once the Assets panel lists what the cook made. Listing the folder takes a
/// moment, so none has passed for it while the clock stands still.
void check_listed_at_once(engine::EnginePipeline &pipeline) {
  const std::size_t before = imports().status().imported;
  LogWatch walks(engine::core::LogLevel::Trace, "refused from 'assets'");
  g_tests.check(copy_model("pair/a") && copy_model("pair/b"),
                "two models are copied in");
  engine::editor::look_for_asset_changes();
  g_tests.check(engine::tests::run_frames_until(
                    pipeline, &advance,
                    []() { return imports().status().running[0] != '\0'; }) &&
                    run_until_imported(pipeline, before + 1U) &&
                    (parts_of("pair/a.gltf") == 0U),
                "while one is left, the folder is not listed again at once");
  g_nowNs += 60ULL * 1000000000ULL;
  g_tests.check(run_until_imported(pipeline, before + 1U) &&
                    (parts_of("pair/a.gltf") > 0U),
                "after a while it is, with the parts of the first");
  g_tests.check(run_until_imported(pipeline, before + 2U) &&
                    (parts_of("pair/b.gltf") > 0U) && (walks.count() == 1U),
                "those of the last are listed as soon as its import is done");
  g_tests.check(settle(pipeline) && (walks.count() == 2U) &&
                    (parts_of("pair/b.gltf") > 0U),
                "and the folder is taken in after it all the same");
}

/// What tries a model again that did not cook, its own files as they were.
void check_tried_again(engine::EnginePipeline &pipeline) {
  LogWatch failures(engine::core::LogLevel::Error, "could not import");
  g_tests.check(write_bytes("wip/ring.gltf", "{ not a glTF") &&
                    come_back(pipeline) && (failures.count() == 1U),
                "a model that does not cook is reported");
  g_tests.check(write_bytes("wip/gem.mesh.new.4321.0", "half a mesh") &&
                    come_back(pipeline) && (failures.count() == 1U),
                "what a cook beside it has yet to put in place does not have "
                "it tried again");
  engine::editor::request_asset_refresh();
  g_tests.check(settle(pipeline) && (failures.count() == 2U),
                "Refresh tries it again");
  const engine::core::ConsoleResult refresh = run("asset_refresh");
  g_tests.check(refresh.ok && (refresh.integer == 1) && settle(pipeline) &&
                    (failures.count() == 3U),
                "so does asset_refresh");
  const std::string folder = in_project("wip").string();
  engine::content::AssetSidecar settings{};
  bool written =
      engine::content::read_asset_sidecar(folder.c_str(), &settings) ==
      engine::content::SidecarReadResult::Ok;
  settings.hasMeshImport = true;
  settings.meshImport.scaleFactor = 2.0F;
  written =
      written && engine::content::write_asset_sidecar(folder.c_str(), settings);
  g_tests.check(written && come_back(pipeline) && (failures.count() == 4U),
                "and so do new import settings for its folder");
}

/// How often the folder is catalogued for what the editor writes there; what
/// a cook made is catalogued from its stamp.
void check_walks(engine::EnginePipeline &pipeline) {
  LogWatch walks(engine::core::LogLevel::Trace, "refused from 'assets'");
  g_tests.check(copy_picture("looks/plain.png") && come_back(pipeline) &&
                    exists("looks/.thumbnails/plain.png.png") &&
                    (walks.count() == 1U),
                "a texture's sidecar and picture are no change");
  g_tests.check(copy_model("pack/a") && copy_model("pack/b") &&
                    come_back(pipeline) && mesh_is_referable("pack/b.gltf") &&
                    (walks.count() == 3U),
                "what two models were cooked to is taken in at once");
  g_tests.check(come_back(pipeline) && (walks.count() == 3U),
                "and coming back to nothing new costs none");
}

void check_all(engine::EnginePipeline &pipeline) {
  check_copy_under_way(pipeline);
  check_folder_that_is_never_still(pipeline);
  check_file_being_written(pipeline);
  check_file_left_open(pipeline);
  check_copied_during_imports(pipeline);
  check_listed_at_once(pipeline);
  check_tried_again(pipeline);
  check_walks(pipeline);
}

} // namespace

int main() {
  static_cast<void>(engine::tests::set_environment("ENGINE_ASSET_PACKER",
                                                   ENGINE_TEST_ASSET_PACKER));
  g_project = "editor_asset_settle_project";
  std::error_code ec{};
  fs::remove_all(g_project, ec);
  fs::create_directories(g_project, ec);
  if (ec) {
    g_tests.fail("make an empty project");
    return g_tests.finish("editor asset settle tests");
  }
  run_engine(&check_all);
  fs::remove_all(g_project, ec);
  return g_tests.finish("editor asset settle tests");
}
