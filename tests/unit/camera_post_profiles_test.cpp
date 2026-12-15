// Verifies the camera Post Profile runtime (camera_post_profiles.h) against
// a World and a catalog naming two Post Profiles, a LUT texture, and a
// texture catalogued as something that is no profile:
//
// - a camera that names no profile finishes with the cvars (no settings),
//   and one that names a catalogued profile finishes with its operator,
//   exposure, strength and loaded LUT;
// - a profile loads, and its LUT with it, once however many frames or
//   cameras use it, and clear() releases the LUT it loaded;
// - a profile that names nothing catalogued, names an asset of another
//   type, or does not load finishes with the cvars, and is tried once,
//   not every frame; a LUT that does not load grades nothing while the
//   rest of the profile applies;
// - a World whose content is replaced starts over, so a profile that
//   failed is tried again;
// - the game view takes the highest-priority camera's profile;
// - a Post Volume's profile finishes the game view while its camera is in
//   the box, half of it halfway through the blend distance (blended in
//   stops), none past it; volumes apply in ascending priority, over the
//   cvars when the camera names no profile;
// - when the camera manager hands over to another camera, the view blends
//   from the last camera's settings to the new one's by the new camera's
//   blend weight, holds that blend while the weight holds, and finishes
//   as the new camera does once the weight reaches 1.

#include "../test_harness.h"

#include "engine/content/asset_catalog.h"
#include "engine/core/vfs.h"
#include "engine/runtime/camera_component_update.h"
#include "engine/runtime/camera_post_profiles.h"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <new>
#include <system_error>

namespace {

namespace rt = engine::runtime;
namespace rd = engine::renderer;
using engine::core::AssetGuid;
using engine::core::AssetRef;
using engine::runtime::CameraPostProfiles;
using engine::runtime::Entity;
using engine::runtime::World;

engine::tests::TestContext g_tests;

const AssetRef kNightRef{AssetGuid{0x1a1a1a1a1a1a1a1aULL, 0x2b2b2b2b2b2b2b2bULL},
                         0U};
const AssetRef kBrokenLutRef{
    AssetGuid{0x3c3c3c3c3c3c3c3cULL, 0x4d4d4d4d4d4d4d4dULL}, 0U};
const AssetRef kUnreadableRef{
    AssetGuid{0x5e5e5e5e5e5e5e5eULL, 0x6f6f6f6f6f6f6f6fULL}, 0U};
const AssetRef kLutRef{AssetGuid{0x7a7a7a7a7a7a7a7aULL, 0x8b8b8b8b8b8b8b8bULL},
                       0U};
const AssetRef kMissingRef{
    AssetGuid{0x9c9c9c9c9c9c9c9cULL, 0xadadadadadadadadULL}, 0U};
/// The handle the stand-in loader gives the one LUT it finds.
constexpr rd::TextureHandle kLutTexture{41U};

bool register_asset(engine::content::AssetCatalog *catalog,
                    std::uint64_t assetId, engine::content::AssetTypeTag tag,
                    const AssetRef &ref, const char *path) {
  engine::content::AssetMetadata record{};
  record.assetId = assetId;
  record.typeTag = tag;
  record.ref = ref;
  engine::content::write_metadata_path(&record.filePath, path);
  return engine::content::register_asset_metadata(catalog, record);
}

bool register_assets(engine::content::AssetCatalog *catalog) {
  using engine::content::AssetTypeTag;
  return register_asset(catalog, 7001U, AssetTypeTag::PostProfile, kNightRef,
                        "fx/night.postprofile") &&
         register_asset(catalog, 7002U, AssetTypeTag::PostProfile,
                        kBrokenLutRef, "fx/broken_lut.postprofile") &&
         register_asset(catalog, 7003U, AssetTypeTag::PostProfile,
                        kUnreadableRef, "fx/unreadable.postprofile") &&
         register_asset(catalog, 7004U, AssetTypeTag::Texture, kLutRef,
                        "fx/invert.png");
}

/// Writes the profile documents the catalog names.
bool write_profiles(const std::filesystem::path &dir) {
  rt::PostProfile night{};
  night.tonemap = rd::TonemapOperator::Neutral;
  night.exposure = 0.5F;
  night.gradingLut = kLutRef;
  night.gradingStrength = 0.75F;
  rt::PostProfile brokenLut{};
  brokenLut.gradingLut = kMissingRef;
  brokenLut.exposure = 2.0F;
  std::ofstream unreadable(dir / "unreadable.postprofile", std::ios::binary);
  unreadable << "{\"version\": 9}";
  unreadable.close();
  return rt::save_post_profile("fx/night.postprofile", night) &&
         rt::save_post_profile("fx/broken_lut.postprofile", brokenLut) &&
         !unreadable.fail();
}

/// Counts what the stand-in LUT loader was asked to do.
struct TextureLog final {
  int loads = 0;
  int releases = 0;
  bool releasedTheLoaded = true;
};

rt::TextureLoaderHooks logging_loader(TextureLog *log) {
  rt::TextureLoaderHooks loader{};
  loader.load = [](const char *path, void *user) noexcept {
    ++static_cast<TextureLog *>(user)->loads;
    return (std::strcmp(path, "fx/invert.png") == 0) ? kLutTexture
                                                     : rd::TextureHandle{};
  };
  loader.release = [](rd::TextureHandle texture, void *user) noexcept {
    TextureLog *log = static_cast<TextureLog *>(user);
    ++log->releases;
    log->releasedTheLoaded = log->releasedTheLoaded && (texture == kLutTexture);
  };
  loader.userData = log;
  return loader;
}

Entity make_camera(World &world, const AssetRef &profile,
                   float priority = 0.0F) {
  const Entity entity = world.create_scene_object(rt::Transform{});
  rt::CameraComponent camera{};
  camera.postProfileRef = profile;
  camera.priority = priority;
  return world.add_camera_component(entity, camera) ? entity
                                                    : rt::kInvalidEntity;
}

void check_profiles(const engine::content::AssetCatalog *catalog) {
  std::unique_ptr<World> world(new (std::nothrow) World());
  TextureLog log{};
  CameraPostProfiles profiles(logging_loader(&log));
  const Entity plain = make_camera(*world, AssetRef{});
  const Entity night = make_camera(*world, kNightRef);
  const Entity second = make_camera(*world, kNightRef);
  g_tests.check(profiles.settings_for(*world, catalog, plain) == nullptr,
                "a camera with no profile finishes with the cvars");
  g_tests.check(profiles.settings_for(*world, catalog, rt::kInvalidEntity) ==
                    nullptr,
                "an entity with no camera finishes with the cvars");
  const rd::ViewPostSettings *settings =
      profiles.settings_for(*world, catalog, night);
  g_tests.check((settings != nullptr) &&
                    (settings->tonemap == rd::TonemapOperator::Neutral) &&
                    (settings->exposure == 0.5F) &&
                    (settings->gradingStrength == 0.75F) &&
                    (settings->gradingLut == kLutTexture),
                "a camera's profile finishes its view, LUT and all");
  for (int frame = 0; frame < 4; ++frame) {
    static_cast<void>(profiles.settings_for(*world, catalog, night));
    static_cast<void>(profiles.settings_for(*world, catalog, second));
  }
  g_tests.check(log.loads == 1,
                "a profile and its LUT load once for every camera and frame");
  profiles.clear();
  g_tests.check((log.releases == 1) && log.releasedTheLoaded,
                "clear releases the LUT it loaded");
}

void check_failures(const engine::content::AssetCatalog *catalog) {
  std::unique_ptr<World> world(new (std::nothrow) World());
  TextureLog log{};
  CameraPostProfiles profiles(logging_loader(&log));
  const Entity missing = make_camera(*world, kMissingRef);
  const Entity wrongType = make_camera(*world, kLutRef);
  const Entity unreadable = make_camera(*world, kUnreadableRef);
  const Entity brokenLut = make_camera(*world, kBrokenLutRef);
  for (int frame = 0; frame < 3; ++frame) {
    g_tests.check(
        (profiles.settings_for(*world, catalog, missing) == nullptr) &&
            (profiles.settings_for(*world, catalog, wrongType) == nullptr) &&
            (profiles.settings_for(*world, catalog, unreadable) == nullptr),
        "a profile that is not catalogued, is no profile or will not load "
        "finishes with the cvars");
  }
  g_tests.check((profiles.profile_of(kMissingRef) == nullptr) &&
                    (profiles.profile_of(kUnreadableRef) == nullptr),
                "a profile that failed is held as failed");
  const rd::ViewPostSettings *settings =
      profiles.settings_for(*world, catalog, brokenLut);
  g_tests.check((settings != nullptr) && (settings->exposure == 2.0F) &&
                    (settings->gradingLut == rd::kInvalidTextureHandle),
                "a LUT that will not load grades nothing and the rest "
                "applies");
  g_tests.check(log.loads == 0,
                "a LUT that names nothing catalogued is never loaded");

  // A profile written after it failed is picked up once the World's
  // content is replaced, as a scene load replaces it.
  rt::PostProfile fixed{};
  fixed.exposure = 3.0F;
  static_cast<void>(rt::save_post_profile("fx/unreadable.postprofile", fixed));
  g_tests.check(profiles.settings_for(*world, catalog, unreadable) == nullptr,
                "a failed profile is not retried every frame");
  world->mark_content_replaced(world->content_epoch());
  const Entity again = make_camera(*world, kUnreadableRef);
  settings = profiles.settings_for(*world, catalog, again);
  g_tests.check((settings != nullptr) && (settings->exposure == 3.0F),
                "replaced content tries a failed profile again");
}

/// Publishes the World's cameras and evaluates the camera manager over
/// `dt` seconds, as a frame does.
void step_cameras(World &world, float dt) {
  rt::update_persistent_cameras(world, dt);
  rt::CameraEntry evaluated{};
  world.camera_manager().evaluate(dt, &evaluated);
}

void check_game_view(const engine::content::AssetCatalog *catalog) {
  std::unique_ptr<World> world(new (std::nothrow) World());
  CameraPostProfiles profiles{};
  g_tests.check(profiles.game_view_settings(*world, catalog) == nullptr,
                "with no camera the game view finishes with the cvars");
  static_cast<void>(make_camera(*world, kNightRef, 1.0F));
  rt::update_persistent_cameras(*world, 0.0F);
  const rd::ViewPostSettings *settings =
      profiles.game_view_settings(*world, catalog);
  g_tests.check((settings != nullptr) && (settings->exposure == 0.5F) &&
                    (settings->gradingLut == rd::kInvalidTextureHandle),
                "the game view takes its camera's profile (no loader, no "
                "LUT)");
  static_cast<void>(make_camera(*world, AssetRef{}, 5.0F));
  // Once the hand-over to it is done (a second at the default speed).
  step_cameras(*world, 1.0F);
  g_tests.check(profiles.game_view_settings(*world, catalog) == nullptr,
                "a preferred camera with no profile finishes with the cvars");
}

/// Places the game's one camera at `x` metres along the x axis and
/// composes the World's transforms, as a frame does.
void place_camera(World &world, Entity camera, float x) {
  rt::Transform transform{};
  transform.position = engine::math::Vec3(x, 0.0F, 0.0F);
  static_cast<void>(world.add_transform(camera, transform));
  world.begin_update_phase();
  world.end_frame_phase();
  rt::update_persistent_cameras(world, 0.0F);
}

Entity make_volume(World &world, const AssetRef &profile, float priority,
                   float weight, bool global) {
  const Entity entity = world.create_scene_object(rt::Transform{});
  rt::PostVolumeComponent volume{};
  volume.profileRef = profile;
  volume.halfExtents = engine::math::Vec3(1.0F, 1.0F, 1.0F);
  volume.blendDistance = 2.0F;
  volume.priority = priority;
  volume.weight = weight;
  volume.global = global;
  return world.add_post_volume(entity, volume) ? entity : rt::kInvalidEntity;
}

/// The game view's exposure, or -1 when it finishes with the cvars.
float game_exposure(CameraPostProfiles &profiles, const World &world,
                    const engine::content::AssetCatalog *catalog) {
  const rd::ViewPostSettings *settings =
      profiles.game_view_settings(world, catalog);
  return (settings != nullptr) ? settings->exposure : -1.0F;
}

bool near(float a, float b) { return std::fabs(a - b) <= 1e-5F; }

void check_volumes(const engine::content::AssetCatalog *catalog) {
  std::unique_ptr<World> world(new (std::nothrow) World());
  CameraPostProfiles profiles{};
  const Entity camera = make_camera(*world, AssetRef{});
  // The night profile's exposure is 0.5, one stop under the cvars' 1.
  g_tests.check(make_volume(*world, kNightRef, 0.0F, 1.0F, false) !=
                    rt::kInvalidEntity,
                "a volume is added");
  place_camera(*world, camera, 0.0F);
  g_tests.check(near(game_exposure(profiles, *world, catalog), 0.5F),
                "inside the box the volume's profile finishes the view");
  place_camera(*world, camera, 2.0F);
  g_tests.check(near(game_exposure(profiles, *world, catalog), 0.70710678F),
                "halfway through the blend distance half the stop applies");
  place_camera(*world, camera, 4.0F);
  g_tests.check(game_exposure(profiles, *world, catalog) == -1.0F,
                "past the blend distance the view finishes with the cvars");
  // The broken-LUT profile's exposure is 2, a stop over; a global volume
  // of it at half weight and the higher priority applies over the night
  // volume: half way from -1 stop to +1 stop is 0 stops.
  static_cast<void>(make_volume(*world, kBrokenLutRef, 1.0F, 0.5F, true));
  place_camera(*world, camera, 0.0F);
  g_tests.check(near(game_exposure(profiles, *world, catalog), 1.0F),
                "volumes apply in ascending priority");
}

void check_hand_over(const engine::content::AssetCatalog *catalog) {
  std::unique_ptr<World> world(new (std::nothrow) World());
  CameraPostProfiles profiles{};
  static_cast<void>(make_camera(*world, kNightRef, 1.0F));
  step_cameras(*world, 0.0F);
  g_tests.check(near(game_exposure(profiles, *world, catalog), 0.5F),
                "the first camera finishes the view at once");
  const Entity next = make_camera(*world, AssetRef{}, 5.0F);
  world->get_camera_component_ptr(next)->blendSpeed = 1.0F;
  // Half a second at blend speed 1: the new camera is half way in, half
  // of the night profile's stop under the cvars' exposure of 1.
  step_cameras(*world, 0.5F);
  g_tests.check(near(game_exposure(profiles, *world, catalog), 0.70710678F),
                "half way through a hand-over the exposure is half way");
  step_cameras(*world, 0.0F);
  g_tests.check(near(game_exposure(profiles, *world, catalog), 0.70710678F),
                "the blend holds while the weight holds");
  step_cameras(*world, 1.0F);
  g_tests.check(game_exposure(profiles, *world, catalog) == -1.0F,
                "a finished hand-over finishes as the new camera does");
}

} // namespace

int main() {
  namespace fs = std::filesystem;
  std::error_code ec{};
  const fs::path scratch =
      fs::current_path(ec) / "engine_camera_post_profiles_test";
  fs::remove_all(scratch, ec);
  fs::create_directories(scratch, ec);
  std::unique_ptr<engine::content::AssetCatalog> catalog(
      new (std::nothrow) engine::content::AssetCatalog());
  if (ec || (catalog == nullptr) || !engine::core::initialize_vfs() ||
      !engine::core::mount("fx", scratch.string().c_str()) ||
      !register_assets(catalog.get()) || !write_profiles(scratch)) {
    std::fprintf(stderr, "the camera profile fixture could not be set up\n");
    return 1;
  }
  check_profiles(catalog.get());
  check_failures(catalog.get());
  check_game_view(catalog.get());
  check_volumes(catalog.get());
  check_hand_over(catalog.get());
  engine::core::shutdown_vfs();
  fs::remove_all(scratch, ec);
  return g_tests.finish("camera_post_profiles");
}
