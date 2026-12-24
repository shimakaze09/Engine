// Verifies the editor's import loop once through and over a restart, for a
// mesh, a texture and a sound (#150), with the production pipeline running
// headless and the real asset packer behind the editor:
// - a model, a picture and a sound that a file manager copied into the project
//   are found and get an identity each;
// - the Inspector's Import Settings show each at its type's defaults, and what
//   is chosen there is kept beside the source;
// - the model is cooked again with its settings through an agent's
//   asset_reimport, and the mesh in use follows; the texture and the sound
//   take theirs when they next load;
// - a scene and a material that name the three by their identities are saved,
//   and the project is opened again: nothing is imported again, each has the
//   identity and the settings it had, and the scene and the material find each
//   and get it as its settings say.

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>

#include "../clean_report.h"
#include "../environment.h"
#include "audio_test_hooks.h"
#include "editor_import_models.h"
#include "editor_import_settings.h"
#include "engine/audio/audio.h"
#include "engine/core/validation_report.h"
#include "engine/renderer/texture_loader.h"
#include "engine/runtime/scene_serializer.h"

#ifndef ENGINE_TEST_ASSET_PACKER
#error "ENGINE_TEST_ASSET_PACKER names the asset packer"
#endif

namespace {

using namespace engine::tests::import_project;
using engine::content::ImportSettingsOrigin;
using engine::editor::ImportSettingsDocument;

constexpr const char *kCoin = "props/coin.gltf";
constexpr const char *kGold = "looks/gold.png";
constexpr const char *kAlarm = "sounds/alarm.wav";
constexpr const char *kMaterial = "looks/gold.mat";
constexpr const char *kMaterialPath = "assets/looks/gold.mat";
constexpr const char *kScene = "assets/level.scene";
constexpr float kScale = 2.0F;
/// What the sound is recorded at, and what its settings ask for, in Hz.
constexpr std::uint32_t kRecordedRate = 22050U;
constexpr std::uint32_t kRate = 16000U;

/// What the first session leaves for the second to find.
struct Before final {
  engine::core::AssetGuid coin{};
  engine::core::AssetGuid gold{};
  engine::core::AssetGuid alarm{};
  /// The coin's half extents at its default settings.
  engine::math::Vec3 extents{};
};
Before g_before{};

/// What the Inspector shows of the import settings of the project's file at
/// `relative`; nullptr unless it can edit them.
const ImportSettingsDocument *inspected(const char *relative) {
  const ImportSettingsDocument *document =
      engine::editor::import_settings_for_asset(
          in_project(relative).string().c_str());
  return ((document != nullptr) && document->resolvedReadable &&
          (document->state == ImportSettingsDocument::State::Valid))
             ? document
             : nullptr;
}

/// Whether it says that those of the file at `relative` come from `origin`.
bool comes_from(const char *relative, ImportSettingsOrigin origin) {
  const ImportSettingsDocument *document = inspected(relative);
  return (document != nullptr) && (document->resolved.origin == origin);
}

std::string text_of(const engine::core::AssetGuid &guid) {
  char text[engine::content::kAssetGuidTextLength + 1U] = {};
  static_cast<void>(
      engine::content::format_asset_guid(guid, text, sizeof(text)));
  return text;
}

/// The path the asset with the identity `guid` has now; "" when none has it.
std::string found(const engine::core::AssetGuid &guid) {
  char path[512] = {};
  return engine::runtime::editor_asset_display_path(
             engine::runtime::editor_asset_id(
                 engine::core::asset_ref_primary(guid)),
             path, sizeof(path))
             ? std::string(path)
             : std::string();
}

/// The mesh cooked from the model with the identity `guid`.
engine::core::AssetRef mesh_of(const engine::core::AssetGuid &guid) {
  return engine::core::AssetRef{guid, engine::content::asset_local_id("mesh")};
}

/// Loads the mesh of the model with the identity `guid` and waits for its half
/// extents to be `scale` times those of the first session.
bool mesh_is(engine::EnginePipeline &pipeline,
             const engine::core::AssetGuid &guid, float scale) {
  const engine::content::AssetId id =
      engine::runtime::editor_asset_id(mesh_of(guid));
  char path[512] = {};
  if (!engine::runtime::editor_asset_display_path(id, path, sizeof(path)) ||
      (engine::runtime::editor_request_mesh_asset(path) != id)) {
    return false;
  }
  const engine::math::Vec3 &first = g_before.extents;
  return engine::tests::run_frames_until(pipeline, [&]() {
    engine::math::Vec3 center{};
    engine::math::Vec3 half{};
    return engine::runtime::editor_mesh_local_bounds(id, &center, &half) &&
           (half.x == scale * first.x) && (half.y == scale * first.y) &&
           (half.z == scale * first.z);
  });
}

/// The rate in Hz that the sound with the identity `guid` has once it was
/// loaded afresh; 0 when it does not load.
std::uint32_t loaded_rate(const engine::core::AssetGuid &guid) {
  std::uint32_t rate = 0U;
  const engine::audio::SoundHandle sound =
      engine::audio::load_sound(found(guid).c_str());
  const bool known =
      engine::audio::audio_sound_format(sound, nullptr, &rate, nullptr);
  engine::audio::unload_sound(sound);
  return known ? rate : 0U;
}

/// Waits for the texture that the material shows; invalid when it shows none.
engine::renderer::TextureHandle
shown_texture(engine::EnginePipeline &pipeline) {
  engine::renderer::TextureHandle texture{};
  static_cast<void>(engine::tests::run_frames_until(pipeline, [&texture]() {
    texture = engine::runtime::editor_load_material(kMaterialPath)
                  .params.albedoTexture;
    return texture != engine::renderer::kInvalidTextureHandle;
  }));
  return texture;
}

void check_discovered(engine::EnginePipeline &pipeline) {
  g_tests.check(
      copy_model("props/coin") && copy_picture(kGold) &&
          write_bytes(kAlarm, read_bytes(ENGINE_TEST_SOUND)) &&
          come_back(pipeline) && mesh_is_referable(kCoin) && referable(kGold) &&
          referable(kAlarm),
      "a model, a texture and a sound that were copied in can be used");
  g_before.coin = guid_of(kCoin);
  g_before.gold = guid_of(kGold);
  g_before.alarm = guid_of(kAlarm);
}

/// The scene and the material as an author saves them, before any setting was
/// changed.
void check_used() {
  g_tests.check(
      write_bytes(kMaterial, "{\"version\":4,\"textures\":{\"albedo\":\"" +
                                 text_of(g_before.gold) + "\"}}"),
      "a material names the texture by its identity");
  engine::runtime::World &world = *editor_session().world;
  engine::runtime::AudioSourceComponent source{};
  source.soundRef = engine::core::asset_ref_primary(g_before.alarm);
  const bool saved =
      (place(kCoin) == mesh_id(kCoin)) &&
      world.add_audio_source(world.create_scene_object(), source) &&
      engine::runtime::save_scene(world, kScene);
  const std::string scene = read_bytes(in_project("level.scene"));
  g_tests.check(saved &&
                    (scene.find(text_of(g_before.coin)) != std::string::npos) &&
                    (scene.find(text_of(g_before.alarm)) != std::string::npos),
                "and a scene names the model and the sound by theirs");
}

/// What each is with the settings of its type's defaults, which the Inspector
/// says it has.
void check_defaults(engine::EnginePipeline &pipeline) {
  g_tests.check(comes_from(kCoin, ImportSettingsOrigin::Defaults) &&
                    comes_from(kGold, ImportSettingsOrigin::Defaults) &&
                    comes_from(kAlarm, ImportSettingsOrigin::Defaults),
                "the Inspector shows each at the defaults");
  const engine::content::AssetId coin = mesh_id(kCoin);
  engine::math::Vec3 center{};
  g_tests.check((engine::runtime::editor_request_mesh_asset(
                     "assets/props/coin.mesh") == coin) &&
                    engine::tests::run_frames_until(
                        pipeline,
                        [&]() {
                          return engine::runtime::editor_mesh_local_bounds(
                              coin, &center, &g_before.extents);
                        }) &&
                    (g_before.extents.x > 0.0F),
                "the model's mesh is in use");
  const engine::renderer::TextureHandle texture = shown_texture(pipeline);
  g_tests.check((texture != engine::renderer::kInvalidTextureHandle) &&
                    !engine::renderer::texture_color_space_authored(texture),
                "the texture is read as the material's slot asks");
  g_tests.check(loaded_rate(g_before.alarm) == kRecordedRate,
                "and the sound has the rate of its file");
}

/// Other settings, saved as the Inspector saves them.
void check_edited() {
  using engine::editor::save_import_settings;
  engine::content::MeshImportSettings mesh{};
  mesh.scaleFactor = kScale;
  engine::content::TextureImportSettings texture{};
  texture.colorSpace = engine::content::TextureColorSpaceSetting::Linear;
  engine::content::AudioImportSettings sound{};
  sound.sampleRate = kRate;
  g_tests.check(
      save_import_settings(in_project(kCoin).string().c_str(), mesh) &&
          save_import_settings(in_project(kGold).string().c_str(), texture) &&
          save_import_settings(in_project(kAlarm).string().c_str(), sound),
      "each is given a setting of its own");
}

/// Whether the Inspector shows the settings that check_edited chose.
bool shows_edits() {
  const ImportSettingsDocument *document = inspected(kCoin);
  bool shown = (document != nullptr) && document->hasSettings &&
               (document->resolved.mesh.scaleFactor == kScale);
  document = inspected(kGold);
  shown = shown && (document != nullptr) && document->hasTextureSettings &&
          (document->resolved.texture.colorSpace ==
           engine::content::TextureColorSpaceSetting::Linear);
  document = inspected(kAlarm);
  return shown && (document != nullptr) && document->hasAudioSettings &&
         (document->resolved.audio.sampleRate == kRate);
}

/// The model cooked again as an agent has it done.
void check_reimported(engine::EnginePipeline &pipeline) {
  const engine::core::ConsoleResult job =
      run("asset_reimport assets/props/coin.gltf");
  g_tests.check(job.ok && settle(pipeline), "the model is reimported");
  const engine::core::ConsoleResult status =
      run(("asset_reimport_status " + std::to_string(job.integer)).c_str());
  g_tests.check(status.ok && (std::strcmp(status.text, "succeeded") == 0),
                "and the packer says that it worked");
  g_tests.check(mesh_is(pipeline, g_before.coin, kScale),
                "the mesh in use is as large as its settings say");
  g_tests.check(loaded_rate(g_before.alarm) == kRate,
                "the sound, loaded again, has the rate its settings ask for");
}

void check_first_session(engine::EnginePipeline &pipeline) {
  g_tests.check(
      engine::editor::register_reimport_commands(&editor_session().reimport),
      "register the reimport commands");
  check_discovered(pipeline);
  check_used();
  g_tests.check(come_back(pipeline), "both are taken in");
  check_defaults(pipeline);
  check_edited();
  g_tests.check(shows_edits(), "and the Inspector shows those settings");
  check_reimported(pipeline);
}

/// The scene as it was saved, with what it names looked up again.
void check_scene(engine::EnginePipeline &pipeline) {
  engine::runtime::World &world = *editor_session().world;
  engine::core::ValidationReport report{};
  g_tests.check(engine::runtime::load_scene(world, kScene, nullptr, &report) &&
                    engine::tests::is_clean(report),
                "the scene loads, and names nothing that is gone");
  engine::core::AssetRef shown{};
  world.for_each<engine::runtime::MeshComponent>(
      [&shown](engine::runtime::Entity,
               const engine::runtime::MeshComponent &mesh) noexcept {
        shown = mesh.meshRef;
      });
  engine::core::AssetRef played{};
  world.for_each<engine::runtime::AudioSourceComponent>(
      [&played](engine::runtime::Entity,
                const engine::runtime::AudioSourceComponent &source) noexcept {
        played = source.soundRef;
      });
  g_tests.check((shown == mesh_of(g_before.coin)) &&
                    (played == engine::core::asset_ref_primary(g_before.alarm)),
                "it shows the model and plays the sound");
  g_tests.check(mesh_is(pipeline, g_before.coin, kScale),
                "the model's mesh is as large as its settings say");
  g_tests.check((found(g_before.alarm) == "assets/sounds/alarm.wav") &&
                    (loaded_rate(g_before.alarm) == kRate),
                "the sound has the rate its settings ask for");
}

void check_restarted(engine::EnginePipeline &pipeline) {
  g_tests.check(settle(pipeline) &&
                    (editor_session().reimport.latest_for(
                         in_project(kCoin).string().c_str()) == nullptr) &&
                    (editor_session().imports.status().imported == 0U),
                "the project is opened again, and nothing is imported again");
  g_tests.check((guid_of(kCoin) == g_before.coin) &&
                    (guid_of(kGold) == g_before.gold) &&
                    (guid_of(kAlarm) == g_before.alarm),
                "each has the identity it had");
  g_tests.check(shows_edits(), "and the settings it was given");
  check_scene(pipeline);
  const engine::renderer::TextureHandle texture = shown_texture(pipeline);
  g_tests.check((found(g_before.gold) == "assets/looks/gold.png") &&
                    (texture != engine::renderer::kInvalidTextureHandle) &&
                    engine::renderer::texture_color_space_authored(texture),
                "the material shows the texture, read as its settings say");
}

} // namespace

/// Runs the suite.
int main() {
  g_tests.check(engine::tests::set_environment("ENGINE_ASSET_PACKER",
                                               ENGINE_TEST_ASSET_PACKER),
                "name the packer");
  g_project = "editor_import_restart_project";
  std::error_code ec{};
  fs::remove_all(g_project, ec);
  fs::create_directories(g_project, ec);
  run_engine(&check_first_session);
  run_engine(&check_restarted);
  fs::remove_all(g_project, ec);
  return g_tests.finish("editor import restart tests");
}
