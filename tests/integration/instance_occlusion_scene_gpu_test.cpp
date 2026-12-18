// Verifies on a real render device that the engine's frames cull Mesh
// Scatter instance sets against the view's previous frame of depth
// (#1260): a scatter of 3,000 red cubes over a white floor, seen from
// above with a slab hovering over half of it, covers the same pixels,
// every one, with r_instance_occlusion on as off, on the deferred and the
// forward path, and the frame with it on counts the camera's cull of the set as
// one that tested the depth pyramid, while the frame with it off counts
// none. And the frame right after the slab goes still culls by the depth
// of the frame before, which held the slab: it differs from the same
// frame with occlusion off, where the cubes beneath the slab are drawn.
// That one frame's lag is the cost of testing against the frame before's
// depth; it is what shows that the engine's cull reads that depth and
// drops what it hides. A device without sets is a stated skip.

#include "../gpu_scene_fixture.h"

#include "engine/content/asset_identity.h"
#include "engine/core/cvar.h"
#include "engine/renderer/instance_set.h"
#include "engine/renderer/renderer_frame_stats.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace {

using engine::runtime::Entity;
using engine::runtime::kInvalidEntity;
using engine::runtime::World;
using engine::tests::CapturedFrame;

constexpr const char *kRedPath = "assets/materials/occlusion_red.mat";
constexpr const char *kRedGuid = "8e2b4f61-3a7c-4d95-b0e1-6c2f9a7d4b13";

/// The scatter's red material, written beside the scene's assets.
bool write_material() {
  std::error_code ec{};
  std::filesystem::create_directories("assets/materials", ec);
  std::ofstream meta(std::string(kRedPath) + ".meta",
                     std::ios::binary | std::ios::trunc);
  meta << "{\"schemaVersion\": 1, \"guid\": \"" << kRedGuid << "\"}\n";
  meta.close();
  std::ofstream material(kRedPath, std::ios::binary | std::ios::trunc);
  material << "{\"version\":4,\"shadingModel\":\"pbr\",\"albedo\":[1,0,0],"
              "\"metallic\":0,\"roughness\":1}";
  material.close();
  return !ec && !meta.fail() && !material.fail();
}

void remove_material() {
  std::error_code ec{};
  std::filesystem::remove(kRedPath, ec);
  std::filesystem::remove(std::string(kRedPath) + ".meta", ec);
}

bool add_cube_mesh(World &world, Entity entity) {
  engine::runtime::MeshComponent mesh{};
  mesh.meshAssetId = engine::content::make_asset_id_from_path("builtin://cube");
  return world.add_mesh_component(entity, mesh);
}

/// A builtin cube of `scale` at `position`; invalid when refused.
Entity add_cube(World &world, const engine::math::Vec3 &position,
                const engine::math::Vec3 &scale) {
  engine::runtime::Transform transform{};
  transform.position = position;
  transform.scale = scale;
  const Entity entity = world.create_scene_object(transform);
  return ((entity != kInvalidEntity) && add_cube_mesh(world, entity))
             ? entity
             : kInvalidEntity;
}

/// The floor, the sun, the slab over the floor's left half, the scatter
/// of cubes over the floor and the camera straight above; the slab.
Entity build_scene(World &world) {
  using engine::math::Vec3;
  const Entity sun = world.create_scene_object();
  engine::runtime::LightComponent light{};
  light.direction = Vec3(0.2F, -1.0F, 0.1F);
  light.intensity = 2.0F;
  // Lifted off the floor, the cubes meet it nowhere, so no pixel where a
  // cube's face and the floor meet at one depth goes to whichever draws
  // first.
  engine::runtime::Transform lifted{};
  lifted.position = Vec3(0.0F, 1.0F, 0.0F);
  const Entity scatterEntity = world.create_scene_object(lifted);
  engine::runtime::MeshScatterComponent scatter{};
  scatter.meshAssetId =
      engine::content::make_asset_id_from_path("builtin://cube");
  scatter.materialAssetId = engine::content::make_asset_id_from_path(kRedPath);
  scatter.count = 3000U;
  scatter.size = Vec3(10.0F, 0.0F, 10.0F);
  scatter.minScale = 0.15F;
  scatter.maxScale = 0.3F;
  const Entity slab =
      add_cube(world, Vec3(-3.0F, 6.0F, 0.0F), Vec3(5.0F, 0.2F, 12.0F));
  const bool built = (add_cube(world, Vec3(0.0F, -0.05F, 0.0F),
                               Vec3(12.0F, 0.1F, 12.0F)) != kInvalidEntity) &&
                     (sun != kInvalidEntity) &&
                     (scatterEntity != kInvalidEntity) &&
                     world.add_light_component(sun, light) &&
                     world.add_mesh_scatter(scatterEntity, scatter) &&
                     engine::tests::look_from(world, Vec3(0.0F, 14.0F, 0.01F),
                                              Vec3(0.0F, 0.0F, 0.0F));
  return built ? slab : kInvalidEntity;
}

/// The frame read with r_instance_occlusion set to `occlusion`, and the
/// camera culls it counted that tested the depth pyramid.
bool read_with_occlusion(engine::EnginePipeline &pipeline, bool occlusion,
                         const char *name, CapturedFrame *frame,
                         std::uint32_t *occludedCulls) {
  engine::tests::checked(
      engine::core::cvar_set_bool("r_instance_occlusion", occlusion),
      "r_instance_occlusion");
  if (!engine::tests::settle_frames(pipeline, 12) ||
      !engine::tests::capture_presented_frame(pipeline, name, frame)) {
    return false;
  }
  *occludedCulls = engine::renderer::renderer_get_last_frame_stats()
                       .instanceSetOccludedCulls;
  return true;
}

/// How far red stands above green in a red cube's pixel, even a face in
/// shadow (about 50 levels there), and never in the grey floor, slab and
/// sky's.
constexpr int kRedOver = 16;

/// Pixels that are a red cube's in one of `a` and `b` and not in the
/// other; every pixel when their sizes differ. Where two
/// cubes meet at one depth, the culled list's order, the dispatch's atomic
/// order, which differs from frame to frame and device to device, decides
/// which face shows; either is a cube's, so this counts only a cube drawn
/// or dropped.
std::size_t differing_pixels(const CapturedFrame &a,
                             const CapturedFrame &b) noexcept {
  if ((a.width != b.width) || (a.height != b.height)) {
    return static_cast<std::size_t>(a.width) * a.height;
  }
  std::size_t differ = 0U;
  for (std::uint32_t y = 0U; y < a.height; ++y) {
    for (std::uint32_t x = 0U; x < a.width; ++x) {
      // CapturedFrame channels are blue, green, red.
      const bool redA = a.channel(x, y, 2U) > (a.channel(x, y, 1U) + kRedOver);
      const bool redB = b.channel(x, y, 2U) > (b.channel(x, y, 1U) + kRedOver);
      if ((redA != redB) && (differ < 4U)) {
        // Where and how they differ, for a failure on another device.
        std::printf("  differs at (%u, %u): %d %d %d against %d %d %d\n", x, y,
                    a.channel(x, y, 2U), a.channel(x, y, 1U),
                    a.channel(x, y, 0U), b.channel(x, y, 2U),
                    b.channel(x, y, 1U), b.channel(x, y, 0U));
      }
      differ += (redA != redB) ? 1U : 0U;
    }
  }
  return differ;
}

/// Compares the frames with occlusion on and off on the current path.
int compare_occlusion(engine::EnginePipeline &pipeline, const char *path,
                      int failure) {
  CapturedFrame on{};
  CapturedFrame off{};
  std::uint32_t onCulls = 0U;
  std::uint32_t offCulls = 0U;
  if (!read_with_occlusion(pipeline, true, "occlusion_on.tga", &on, &onCulls) ||
      !read_with_occlusion(pipeline, false, "occlusion_off.tga", &off,
                           &offCulls)) {
    std::fprintf(stderr, "FAIL: %s: a frame could not be read\n", path);
    return failure;
  }
  const std::size_t differ = differing_pixels(on, off);
  std::printf("instance_occlusion_scene_gpu_test: %s: %u occluding culls "
              "on, %u off, %zu pixels differ\n",
              path, onCulls, offCulls, differ);
  if ((onCulls == 0U) || (offCulls != 0U)) {
    std::fprintf(stderr,
                 "FAIL: %s: the cvar does not decide whether the "
                 "camera's cull tests the depth pyramid\n",
                 path);
    return failure + 1;
  }
  if (differ != 0U) {
    std::fprintf(stderr, "FAIL: %s: occlusion culling changed the frame\n",
                 path);
    return failure + 2;
  }
  return 0;
}

/// The frame right after the slab is taken away, with
/// r_instance_occlusion set to `occlusion`; the slab is put back after.
bool read_after_slab_goes(engine::EnginePipeline &pipeline, World &world,
                          Entity slab, bool occlusion, const char *name,
                          CapturedFrame *frame) {
  engine::tests::checked(
      engine::core::cvar_set_bool("r_instance_occlusion", occlusion),
      "r_instance_occlusion");
  if (!engine::tests::settle_frames(pipeline, 12) ||
      !world.remove_mesh_component(slab)) {
    return false;
  }
  const bool read =
      engine::tests::capture_presented_frame(pipeline, name, frame);
  return add_cube_mesh(world, slab) && read;
}

/// The frame after the slab goes drops, with occlusion on, the cubes the
/// slab hid the frame before.
int check_one_frame_lag(engine::EnginePipeline &pipeline, World &world,
                        Entity slab) {
  CapturedFrame on{};
  CapturedFrame off{};
  if (!read_after_slab_goes(pipeline, world, slab, true, "slab_gone_on.tga",
                            &on) ||
      !read_after_slab_goes(pipeline, world, slab, false, "slab_gone_off.tga",
                            &off)) {
    std::fprintf(stderr, "FAIL: a frame after the slab went could not be "
                         "read\n");
    return 40;
  }
  const std::size_t differ = differing_pixels(on, off);
  std::printf("instance_occlusion_scene_gpu_test: the frame after the slab "
              "goes differs in %zu pixels with occlusion on and off\n",
              differ);
  if (differ == 0U) {
    std::fprintf(stderr, "FAIL: the cull did not drop the cubes the frame "
                         "before's depth hid\n");
    return 41;
  }
  return 0;
}

int run(engine::EnginePipeline &pipeline, World &world) {
  const Entity slab = build_scene(world);
  if (slab == kInvalidEntity) {
    std::fprintf(stderr, "FAIL: the scene could not be built\n");
    return 10;
  }
  // Anti-aliasing blends each edge pixel with its neighbours, so a pixel
  // where two cube faces tie can carry its colour into the next, across
  // the line between a cube's pixel and the floor's.
  engine::tests::checked(engine::core::cvar_set_bool("r_fxaa", false),
                         "r_fxaa");
  engine::tests::checked(engine::core::cvar_set_bool("r_taa", false), "r_taa");
  if (!engine::tests::settle_frames(pipeline, 4)) {
    return 11;
  }
  if (!engine::renderer::renderer_draws_instance_sets()) {
    std::printf("SKIPPED: the device draws no GPU instance sets\n");
    return 0;
  }
  if (const int deferred = compare_occlusion(pipeline, "deferred", 20);
      deferred != 0) {
    return deferred;
  }
  if (const int lag = check_one_frame_lag(pipeline, world, slab); lag != 0) {
    return lag;
  }
  engine::tests::checked(engine::core::cvar_set_bool("r_deferred", false),
                         "r_deferred");
  return compare_occlusion(pipeline, "forward", 30);
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root() || !write_material()) {
    std::fprintf(stderr, "FAIL: could not write the test material\n");
    remove_material();
    return 1;
  }
  const int result = engine::tests::run_gpu_scene_test(
      "instance_occlusion_scene_gpu_test", &run);
  remove_material();
  return result;
}
