// Verifies that the editor imports a source again once it, or anything its
// import read or made, has changed outside the editor (#150: stale cooked data
// is found for every type the editor imports), with the production pipeline
// running headless, the editor's asset work done once a frame as its frame does
// it, and the real asset packer behind it:
// - a model is cooked again when its file, the buffer it reads, its own
//   settings or those of its folder changed, for an older file in the place of
//   a newer one too, and its tile shows another picture; what else is in the
//   project is not asked about;
// - one that was only saved again, or given a label, is asked about once and
//   left as it is, without a word;
// - one whose image comes after it is cooked again with it, and without it once
//   it is gone;
// - one that no longer reads keeps what it was cooked to, the Log says why once
//   and that the last output is kept, and it is well again with its file;
// - what a cook made and somebody deleted, or put another file over, is made
//   again;
// - one that a generator of files lists is not imported once it was edited; the
//   Log says what to do, and doing it is enough;
// - one that changes while it is cooked is cooked once more, not over and over;
// - a texture that changed has another picture;
// - what changed while the project was closed is found when it is opened, and
//   nothing else is asked about; with what the editor remembers of the last
//   session lost or damaged, all is asked about and nothing is cooked;
// - without an asset packer what was imported before is left alone, without a
//   word, and a change made meanwhile is found once there is one.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include "../environment.h"
#include "editor_import_models.h"

#ifndef ENGINE_TEST_ASSET_PACKER
#error "ENGINE_TEST_ASSET_PACKER names the asset packer"
#endif

namespace {

using namespace engine::tests::import_project;

constexpr const char *kCoin = "props/coin.gltf";
constexpr const char *kGem = "props/gem.gltf";
constexpr const char *kGold = "looks/gold.png";
constexpr const char *kRecord = "asset_imports.txt";

engine::editor::AssetImportStatus status() {
  return editor_session().imports.status();
}

/// The number of the last run of the packer for the source at `relative`; 0
/// when this session had none.
std::uint32_t last_run(const char *relative) {
  const engine::editor::ReimportJob *job = editor_session().reimport.latest_for(
      in_project(relative).string().c_str());
  return (job != nullptr) ? job->id : 0U;
}

/// The coin's buffer, the coin `wide` times as wide as it is.
std::string coin_buffer(float wide) {
  std::string bytes = read_bytes(fs::path(ENGINE_TEST_PROPS) / "coin.bin");
  // The positions of its 72 corners come first, three floats each.
  constexpr std::size_t kCorner = 3U * sizeof(float);
  for (std::size_t at = 0U; at < 72U * kCorner; at += kCorner) {
    float x = 0.0F;
    std::memcpy(&x, bytes.data() + at, sizeof(x));
    x *= wide;
    std::memcpy(bytes.data() + at, &x, sizeof(x));
  }
  return bytes;
}

/// Replaces `from` by `to` in the project's file at `relative`.
bool replace_in(const char *relative, const char *from, const char *to) {
  std::string text = read_bytes(in_project(relative));
  const std::size_t at = text.find(from);
  return (at != std::string::npos) &&
         write_bytes(relative, text.replace(at, std::strlen(from), to));
}

/// Has the project's file at `relative` last written `hours` from now.
bool date_file(const char *relative, int hours) {
  std::error_code ec{};
  fs::last_write_time(
      in_project(relative),
      fs::file_time_type::clock::now() + std::chrono::hours(hours), ec);
  return !ec;
}

/// Writes the import settings of the project's file or folder at `relative`,
/// which has an identity, as another program does: its size `scale` times the
/// one in the file.
bool write_scale(const char *relative, float scale) {
  const std::string path = in_project(relative).string();
  engine::content::AssetSidecar sidecar{};
  if (engine::content::read_asset_sidecar(path.c_str(), &sidecar) !=
      engine::content::SidecarReadResult::Ok) {
    return false;
  }
  sidecar.hasMeshImport = true;
  sidecar.meshImport.scaleFactor = scale;
  return engine::content::write_asset_sidecar(path.c_str(), sidecar);
}

/// Whether the editor takes the folder in and finds nothing to do.
bool nothing_left() {
  const engine::core::ConsoleResult refresh = run("asset_refresh");
  return refresh.ok && (refresh.integer == 0);
}

void check_first_import(engine::EnginePipeline &pipeline) {
  g_tests.check(copy_model("props/coin") && copy_model("props/gem") &&
                    copy_picture(kGold) && come_back(pipeline) &&
                    (status().imported == 3U) && (status().failed == 0U),
                "two models and a texture are copied in and imported");
  const std::uint32_t coin = last_run(kCoin);
  const std::uint32_t gem = last_run(kGem);
  const std::uint32_t gold = last_run(kGold);
  g_tests.check((coin != 0U) && (gem != 0U) && (gold != 0U) && nothing_left() &&
                    settle(pipeline) && (last_run(kCoin) == coin) &&
                    (last_run(kGem) == gem) && (last_run(kGold) == gold),
                "and while nothing changes none is asked about again");
}

/// Checks that `change` has the coin, and only the coin, cooked again.
template <typename Change>
void check_cooked_again(engine::EnginePipeline &pipeline, const char *name,
                        Change &&change) {
  const std::string cooked = cooked_bytes("props/coin");
  const std::size_t imported = status().imported;
  const std::uint32_t gem = last_run(kGem);
  LogWatch told(engine::core::LogLevel::Info, "imported ");
  g_tests.check(change() && come_back(pipeline) &&
                    (cooked_bytes("props/coin") != cooked) &&
                    (status().imported == imported + 1U) &&
                    (last_run(kGem) == gem),
                name);
  g_tests.check((told.count() == 1U) &&
                    told.is("imported assets/props/coin.gltf") &&
                    nothing_left(),
                "which the Log says once, and it is as it was imported again");
}

void check_changed_model(engine::EnginePipeline &pipeline) {
  const std::string picture =
      read_bytes(in_project("props/.thumbnails/coin.mesh.png"));
  const engine::editor::AssetIndexEntry *mesh = listed("props/coin.mesh");
  const std::uint64_t shown = (mesh != nullptr) ? mesh->pictureState : 0U;
  check_cooked_again(
      pipeline, "a model whose buffer alone changed is cooked again",
      []() { return write_bytes("props/coin.bin", coin_buffer(0.5F)); });
  mesh = listed("props/coin.mesh");
  g_tests.check(
      (shown != 0U) && (mesh != nullptr) && (mesh->pictureState != shown) &&
          (mesh->pictureState ==
           engine::editor::asset_picture_state(mesh->osPath)) &&
          (read_bytes(in_project("props/.thumbnails/coin.mesh.png")) !=
           picture),
      "its tile shows another picture, which is known to be another");
  check_cooked_again(pipeline, "so is one with fewer triangles", []() {
    return replace_in(kCoin, "\"count\": 132", "\"count\": 66");
  });
  check_cooked_again(
      pipeline, "so is one whose buffer is replaced by an older one", []() {
        return write_bytes("props/coin.bin", coin_buffer(0.75F)) &&
               date_file("props/coin.bin", -24 * 365);
      });
}

void check_changed_settings(engine::EnginePipeline &pipeline) {
  check_cooked_again(pipeline, "a model with other settings is cooked again",
                     []() { return write_scale(kCoin, 2.0F); });

  const std::string coin = cooked_bytes("props/coin");
  const std::string gem = cooked_bytes("props/gem");
  g_tests.check(write_scale("props", 3.0F) && come_back(pipeline) &&
                    (cooked_bytes("props/gem") != gem),
                "so is one that gets those of its folder");
  g_tests.check((cooked_bytes("props/coin") == coin) && nothing_left(),
                "and one with its own is not");
}

/// Checks that after `change` the coin is asked about once, and is left as it
/// is.
template <typename Change>
void check_left_alone(engine::EnginePipeline &pipeline, const char *name,
                      Change &&change) {
  const fs::path stamp = in_project("props/coin.mesh.cookstamp");
  std::error_code ec{};
  const fs::file_time_type written = fs::last_write_time(stamp, ec);
  const std::size_t imported = status().imported;
  const std::uint32_t before = last_run(kCoin);
  LogWatch told(engine::core::LogLevel::Info, "imported ");
  LogWatch warnings(engine::core::LogLevel::Warning, "");
  LogWatch errors(engine::core::LogLevel::Error, "");
  g_tests.check(change() && come_back(pipeline) &&
                    (last_run(kCoin) != before) &&
                    (fs::last_write_time(stamp, ec) == written) && !ec &&
                    (status().imported == imported) && (told.count() == 0U) &&
                    (warnings.count() == 0U) && (errors.count() == 0U),
                name);
  const std::uint32_t asked = last_run(kCoin);
  g_tests.check(nothing_left() && settle(pipeline) &&
                    (last_run(kCoin) == asked),
                "and is not asked about again");
}

void check_saved_again(engine::EnginePipeline &pipeline) {
  check_left_alone(
      pipeline, "a model that was only saved again is left alone",
      []() { return date_file(kCoin, 1) && date_file("props/coin.bin", 1); });
  check_left_alone(pipeline, "so is one that was given a label", []() {
    const std::string path = in_project(kCoin).string();
    engine::content::AssetSidecar sidecar{};
    return (engine::content::read_asset_sidecar(path.c_str(), &sidecar) ==
            engine::content::SidecarReadResult::Ok) &&
           engine::content::asset_labels_add(&sidecar.labels, "shiny") &&
           engine::content::write_asset_sidecar(path.c_str(), sidecar);
  });
}

/// A model copied in before the image that its first material shows.
void check_image_that_comes(engine::EnginePipeline &pipeline) {
  constexpr const char *kModel = "hero/hero.gltf";
  constexpr const char *kImage = "hero/textures/skin tone.png";
  g_tests.check(
      copy_model_with_materials("hero/hero",
                                "6b0f2a57-8d1e-4c3a-9f6e-2d7b5c1e8a41") &&
          replace_in(kModel, "\"name\": \"Skin\"",
                     "\"name\": \"Skin\", \"pbrMetallicRoughness\": "
                     "{\"baseColorTexture\": {\"index\": 0}}") &&
          replace_in(kModel, "\"materials\":",
                     "\"textures\": [{\"source\": 0}], \"images\": [{\"uri\": "
                     "\"textures/skin%20tone.png\"}], \"materials\":") &&
          come_back(pipeline) && exists("hero/hero.Skin.mat"),
      "a model is imported without the image it names");
  const auto shows_image = []() {
    const engine::core::AssetGuid image = guid_of(kImage);
    char text[engine::content::kAssetGuidTextLength + 1U] = {};
    return engine::core::asset_guid_is_valid(image) &&
           engine::content::format_asset_guid(image, text, sizeof(text)) &&
           (read_bytes(in_project("hero/hero.Skin.mat")).find(text) !=
            std::string::npos);
  };
  const std::string without = read_bytes(in_project("hero/hero.Skin.mat"));
  g_tests.check(copy_picture(kImage) && come_back(pipeline) && shows_image(),
                "once the image comes its material shows it");
  g_tests.check(remove_from_project(kImage) &&
                    remove_from_project("hero/textures/skin tone.png.meta") &&
                    come_back(pipeline) &&
                    (read_bytes(in_project("hero/hero.Skin.mat")) == without) &&
                    nothing_left(),
                "and no more once it is gone");
}

/// A model that somebody broke, and put right again.
void check_broken_model(engine::EnginePipeline &pipeline) {
  const std::string whole = read_bytes(in_project(kCoin));
  const std::string cooked = cooked_bytes("props/coin");
  const std::size_t imported = status().imported;
  LogWatch errors(engine::core::LogLevel::Error, "could not import");
  g_tests.check(write_bytes(kCoin, "{") && come_back(pipeline) &&
                    (errors.count() == 1U) &&
                    errors.says("could not import assets/props/coin.gltf "
                                "again; the previous output is kept: ") &&
                    (cooked_bytes("props/coin") == cooked),
                "a model that no longer reads keeps what it was cooked to, "
                "and the Log says so");
  const engine::editor::AssetImports &imports = editor_session().imports;
  g_tests.check((imports.failure("assets/props/coin.gltf") != nullptr) &&
                    imports.failed_again("assets/props/coin.gltf") &&
                    !imports.failed_again("assets/props/gem.gltf") &&
                    mesh_is_referable(kCoin) && (parts_of(kCoin) > 0U),
                "the Inspector can say that it was imported before");
  const std::uint32_t tried = last_run(kCoin);
  g_tests.check(copy_picture("looks/copper.png") && come_back(pipeline) &&
                    (last_run(kCoin) == tried) && (errors.count() == 1U),
                "a change elsewhere does not try it again");
  g_tests.check(write_bytes(kCoin, whole) && come_back(pipeline) &&
                    (last_run(kCoin) != tried) && (status().failed == 0U) &&
                    (imports.failure("assets/props/coin.gltf") == nullptr) &&
                    (cooked_bytes("props/coin") == cooked) &&
                    (status().imported == imported + 1U),
                "with its file back it is well again, at no cook");
}

/// What the cook made, or a part of it, was deleted or replaced.
void check_lost_output(engine::EnginePipeline &pipeline) {
  const std::string cooked = cooked_bytes("props/coin");
  for (const char *part : {"props/coin.mesh.hull", "props/coin.mesh"}) {
    g_tests.check(remove_from_project(part) && come_back(pipeline) &&
                      (cooked_bytes("props/coin") == cooked) && nothing_left(),
                  "what the cook made is made again once it was deleted");
  }
  g_tests.check(write_bytes("props/coin.mesh",
                            read_bytes(in_project("props/gem.mesh"))) &&
                    come_back(pipeline) &&
                    (cooked_bytes("props/coin") == cooked) && nothing_left(),
                "so it is once another file lies in its place");
}

/// A buffer that a generator lists and somebody edited since, until it is
/// taken off the list.
void check_generated_model(engine::EnginePipeline &pipeline) {
  constexpr const char *kList = "props/generated.manifest";
  const std::string cooked = cooked_bytes("props/coin");
  LogWatch errors(engine::core::LogLevel::Error, "could not import");
  g_tests.check(
      write_bytes(kList, "{\"schema\": 1, \"files\": {\"coin.bin\": "
                         "{\"bytes\": 1, \"fnv1a64\": "
                         "\"0123456789abcdef\"}}}\n") &&
          write_bytes("props/coin.bin", coin_buffer(0.9F)) &&
          come_back(pipeline) && (errors.count() == 1U) &&
          errors.says("coin.bin is not as generated.manifest beside it") &&
          errors.says("delete its entry there") &&
          (cooked_bytes("props/coin") == cooked),
      "a file that a generator lists is not imported once it was edited, and "
      "the Log says what to do");
  g_tests.check(write_bytes(kList, "{\"schema\": 1, \"files\": {}}\n") &&
                    come_back(pipeline) && (errors.count() == 1U) &&
                    (cooked_bytes("props/coin") != cooked) &&
                    (status().failed == 0U) && nothing_left(),
                "which has it imported");
  g_tests.check(remove_from_project(kList), "the list is taken away");
}

/// A buffer that is written a second time when the cook for the first is done.
void check_changed_meanwhile(engine::EnginePipeline &pipeline) {
  const std::size_t imported = status().imported;
  g_tests.check(write_bytes("props/coin.bin", coin_buffer(0.5F)),
                "a buffer changes");
  engine::editor::look_for_asset_changes();
  g_tests.check(engine::tests::run_frames_until(
                    pipeline, &advance,
                    [imported]() { return status().imported > imported; }),
                "its model is cooked again");
  const std::string first = cooked_bytes("props/coin");
  const std::uint32_t run = last_run(kCoin);
  g_tests.check(write_bytes("props/coin.bin", coin_buffer(0.25F)) &&
                    settle(pipeline) && (cooked_bytes("props/coin") != first) &&
                    (last_run(kCoin) == run + 1U) &&
                    (status().imported == imported + 1U) && nothing_left(),
                "and, as the buffer changed again, once more");
}

void check_changed_texture(engine::EnginePipeline &pipeline) {
  const std::string picture =
      read_bytes(in_project("looks/.thumbnails/gold.png.png"));
  const engine::editor::AssetIndexEntry *gold = listed(kGold);
  const std::uint64_t shown = (gold != nullptr) ? gold->pictureState : 0U;
  g_tests.check(
      write_bytes(kGold, read_bytes(fs::path(ENGINE_TEST_PROPS) /
                                    ".thumbnails" / "barrel.mesh.png")) &&
          come_back(pipeline),
      "a texture is painted over");
  gold = listed(kGold);
  g_tests.check((shown != 0U) && (gold != nullptr) &&
                    (gold->pictureState != shown) &&
                    (gold->pictureState ==
                     engine::editor::asset_picture_state(gold->osPath)) &&
                    (read_bytes(in_project("looks/.thumbnails/gold.png.png")) !=
                     picture) &&
                    nothing_left(),
                "its tile shows another picture, which is known to be another");
}

void check_open_project(engine::EnginePipeline &pipeline) {
  check_first_import(pipeline);
  check_changed_model(pipeline);
  check_changed_settings(pipeline);
  check_saved_again(pipeline);
  check_image_that_comes(pipeline);
  check_broken_model(pipeline);
  check_lost_output(pipeline);
  check_generated_model(pipeline);
  check_changed_meanwhile(pipeline);
  check_changed_texture(pipeline);
}

/// The project again, one buffer of it written meanwhile.
void check_changed_while_closed(engine::EnginePipeline &pipeline) {
  g_tests.check(settle(pipeline) && (last_run(kGem) != 0U) &&
                    (status().imported == 1U) && (status().failed == 0U),
                "a model changed while the project was closed is cooked when "
                "it is opened");
  g_tests.check((last_run(kCoin) == 0U) && (last_run(kGold) == 0U) &&
                    (last_run("hero/hero.gltf") == 0U),
                "and nothing else is asked about");
}

/// And again, with nothing changed.
void check_unchanged(engine::EnginePipeline &pipeline) {
  LogWatch warnings(engine::core::LogLevel::Warning, kRecord);
  g_tests.check(settle(pipeline) && (last_run(kCoin) == 0U) &&
                    (last_run(kGem) == 0U) && (last_run(kGold) == 0U) &&
                    (warnings.count() == 0U),
                "a project in which nothing changed asks about nothing");
}

/// And again, what the last session wrote down gone or damaged.
void check_all_asked_about(engine::EnginePipeline &pipeline) {
  g_tests.check(settle(pipeline) && (last_run(kCoin) != 0U) &&
                    (last_run(kGem) != 0U) && (last_run(kGold) != 0U) &&
                    (status().imported == 0U) && (status().failed == 0U),
                "with nothing known all is asked about, and nothing is "
                "imported");
}

/// And again, without an asset packer.
void check_no_packer(engine::EnginePipeline &pipeline) {
  LogWatch warnings(engine::core::LogLevel::Warning, "no asset packer");
  g_tests.check(settle(pipeline) &&
                    write_bytes("props/gem.bin", coin_buffer(0.5F)) &&
                    come_back(pipeline) && (last_run(kGem) == 0U) &&
                    (last_run(kCoin) == 0U) && (status().left == 0U) &&
                    !status().noPacker && (warnings.count() == 0U),
                "without an asset packer what was imported is left alone");
}

bool use_packer(const char *path) {
  return engine::tests::set_environment("ENGINE_ASSET_PACKER", path);
}

/// The project opened again and again, each time as a reader left it.
void check_openings() {
  g_tests.check(write_bytes("props/gem.bin", coin_buffer(0.6F)),
                "a buffer changes while no editor is open");
  run_engine(&check_changed_while_closed);
  run_engine(&check_unchanged);

  const fs::path record = user_file(kRecord);
  std::error_code ec{};
  g_tests.check(fs::remove(record, ec), "what was written down is removed");
  run_engine(&check_all_asked_about);
  run_engine(&check_unchanged);
  std::ofstream(record, std::ios::binary) << "engine.imports 1 9\n";
  run_engine(&check_all_asked_about);
  run_engine(&check_unchanged);

  g_tests.check(use_packer("no_such_packer"), "the packer is taken away");
  run_engine(&check_no_packer);
  g_tests.check(use_packer(ENGINE_TEST_ASSET_PACKER), "and is there again");
  run_engine(&check_changed_while_closed);
}

} // namespace

/// Runs the suite.
int main() {
  g_tests.check(use_packer(ENGINE_TEST_ASSET_PACKER), "name the packer");
  g_project = "editor_asset_changes_project";
  std::error_code ec{};
  fs::remove_all(g_project, ec);
  fs::create_directories(g_project, ec);
  run_engine(&check_open_project);
  check_openings();
  fs::remove_all(g_project, ec);
  return g_tests.finish("editor asset changes tests");
}
