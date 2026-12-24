// Verifies that a shadow map is drawn from the casters as the lit passes show
// them, through the production shadow passes (flush_shadow_passes) and a fake
// device: every kind of map, a point light's faces included, draws a posed
// mesh in its pose (#1676), and each of several in its own, whichever
// programs they need (#1678); and a plant that sways in the wind is bent by
// it as in the picture of the same frame (#1674), so that a map one reaches is
// drawn again whenever the wind's clock moves on, and no other map is. A map
// is also drawn again once a shader reload has replaced a program it is drawn
// with.

#include "shadow_flush_harness.h"

#include "engine/math/vec3.h"
#include "engine/renderer/command_buffer.h"

#include "../fake_render_device.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

using namespace engine::renderer;

namespace {

using engine::math::Vec3;

/// What the maps of three_lights are: the sun's cascades, a spot light's one
/// and a point light's six faces.
constexpr std::size_t kPointFaces = 6U;
constexpr std::size_t kDepthMaps = kShadowCascadeCount + 1U;

/// The programs of the kinds of caster: the cascade and spot maps', and ten
/// more for the point maps'.
constexpr std::uint32_t kPlain = 1U;
constexpr std::uint32_t kSkinned = 3U;
constexpr std::uint32_t kMasked = 5U;
constexpr std::uint32_t kSkinnedMasked = 7U;
constexpr std::uint32_t kToPoint = 10U;

/// A sun, a spot light and a point light that all cast shadows.
SceneLightData three_lights() noexcept {
  SceneLightData lights{};
  lights.directionalLightCount = 1U;
  lights.directionalLights[0].direction = Vec3(0.3F, -1.0F, 0.2F);
  lights.directionalLights[0].intensity = 1.0F;
  lights.spotLightCount = 1U;
  lights.spotLights[0].castShadow = true;
  lights.spotLights[0].radius = 12.0F;
  lights.spotLights[0].position = Vec3(0.0F, 4.0F, 0.0F);
  lights.spotLights[0].direction = Vec3(0.0F, -1.0F, 0.0F);
  lights.pointLightCount = 1U;
  lights.pointLights[0].castShadow = true;
  lights.pointLights[0].radius = 8.0F;
  return lights;
}

/// Every map undrawn, every program loaded, and two plain, still casters.
void start_case() noexcept {
  reset_backend();
  g_backend.shadowState.initialized = true;
  for (const bool point : {false, true}) {
    ShadowMapPrograms &family = point ? g_shadow.point : g_shadow.depth;
    const std::uint32_t base = point ? kToPoint : 0U;
    family.plain = fake_caster_program(base + kPlain);
    family.skinned = fake_caster_program(base + kSkinned);
    family.masked = fake_masked_program(base + kMasked);
    family.skinnedMasked = fake_masked_program(base + kSkinnedMasked);
  }
  g_paletteUploads = true;
  g_mesh.hasSkin = false;
  for (DrawCommand &draw : g_draws) {
    const MeshHandle mesh = draw.mesh;
    draw = DrawCommand{};
    draw.mesh = mesh;
  }
}

/// Draws the shadow maps of `lights` at `seconds` on the wind's clock; the
/// maps that were drawn, the others being reused.
std::size_t flush(const SceneLightData &lights, float seconds = 0.0F) noexcept {
  reset_fake_device();
  FrameFlushContext ctx = make_context(lights);
  ctx.timeSeconds = seconds;
  flush_shadow_passes(ctx, g_shadow);
  return g_log.clearsOnTargets;
}

/// Gives a caster an alpha mask.
void mask(DrawCommand &draw) noexcept {
  draw.material.alphaMode = AlphaMode::Mask;
  draw.material.opacityTexture = TextureHandle{5U};
}

/// Whether depth draw `i` went into a point light's face.
bool in_point_face(std::size_t i) noexcept {
  return (g_log.drawTargets[i] >= kPointTargetBase) &&
         (g_log.drawTargets[i] <
          (kPointTargetBase + (kPointFaces * kMaxPointShadowLights)));
}

/// Checks that every map holds both casters, the first drawn through program
/// `first` and the second through `second`, or its point family's sibling.
void check_programs(std::uint32_t first, std::uint32_t second,
                    const char *what) noexcept {
  const std::size_t draws = 2U * (kDepthMaps + kPointFaces);
  CHECK(g_log.drawsOnTargets == draws, "every map draws both casters");
  std::size_t inFaces = 0U;
  for (std::size_t i = 0U; i < std::min(draws, g_log.drawsOnTargets); ++i) {
    const std::uint32_t base = in_point_face(i) ? kToPoint : 0U;
    inFaces += in_point_face(i) ? 1U : 0U;
    CHECK(g_log.drawPrograms[i] == (base + (((i % 2U) == 0U) ? first : second)),
          what);
  }
  CHECK(inFaces == (2U * kPointFaces), "a point light's faces among them");
}

/// EXPECTATION (#1676): in every kind of map a posed caster draws through the
/// skinned program, and one with a mask through the skinned MASKED one;
/// without that, through the skinned program, the pose ahead of the mask; and
/// when no palette uploads, through the program it would take in its rest
/// pose. On base a point light's faces drew every posed mesh in its rest
/// pose.
void test_posed_casters_are_posed_in_every_map() noexcept {
  const SceneLightData lights = three_lights();
  const auto pose_both = []() noexcept {
    start_case();
    g_mesh.hasSkin = true;
    g_draws[0].skinPalette = 0U;
    g_draws[1].skinPalette = 0U;
    mask(g_draws[1]);
  };
  pose_both();
  flush(lights);
  check_programs(kSkinned, kSkinnedMasked, "a posed caster casts its pose");

  pose_both();
  g_shadow.depth.skinnedMasked = ShadowCasterProgram{};
  g_shadow.point.skinnedMasked = ShadowCasterProgram{};
  flush(lights);
  check_programs(kSkinned, kSkinned, "the pose comes ahead of the mask");

  pose_both();
  g_paletteUploads = false;
  flush(lights);
  check_programs(kPlain, kMasked, "without a palette the rest pose is cast");

  pose_both();
  g_mesh.hasSkin = false;
  flush(lights);
  check_programs(kPlain, kMasked, "a mesh without a skin has no pose");
}

/// EXPECTATION: a caster drawn through a program of its own leaves the next
/// one the plain program.
void test_a_plain_caster_follows_any_other() noexcept {
  const SceneLightData lights = three_lights();
  start_case();
  mask(g_draws[0]);
  flush(lights);
  check_programs(kMasked, kPlain, "a plain caster after a masked one");

  start_case();
  g_mesh.hasSkin = true;
  g_draws[0].skinPalette = 0U;
  flush(lights);
  check_programs(kSkinned, kPlain, "a plain caster after a posed one");
}

/// EXPECTATION (#1678): two casters in two poses are each drawn in their own,
/// in every map, whether they share a program or one of them needs the MASKED
/// one. A device holds one palette for all the programs that read its name. On
/// base each of the two programs kept a record of its own, so from the second
/// map on the first caster was drawn in the pose of the second.
void test_every_caster_keeps_its_own_pose() noexcept {
  const SceneLightData lights = three_lights();
  for (const bool masked : {false, true}) {
    start_case();
    g_mesh.hasSkin = true;
    g_draws[0].skinPalette = 0U;
    g_draws[1].skinPalette = 1U;
    if (masked) {
      mask(g_draws[1]);
    }
    CHECK(flush(lights) == (kDepthMaps + kPointFaces), "every map is drawn");
    for (std::size_t i = 0U; i < g_log.drawsOnTargets; ++i) {
      CHECK(g_log.drawPalettes[i] == (i % 2U),
            masked ? "a posed caster beside a masked one keeps its pose"
                   : "two casters of one program keep their poses");
    }
  }
}

/// EXPECTATION (#1674): in every kind of map a swaying caster is drawn with
/// the wind's strength and frequency and the frame's time with the caster's
/// phase added, whichever program it needs, and a still caster beside it with
/// no wind at all. On base the shadow programs read none of them.
void test_swaying_casters_are_bent_by_the_wind() noexcept {
  const SceneLightData lights = three_lights();
  for (const bool masked : {false, true}) {
    for (const bool posed : {false, true}) {
      start_case();
      g_mesh.hasSkin = posed;
      g_draws[1].skinPalette = posed ? 0U : kInvalidSkinPalette;
      if (masked) {
        mask(g_draws[1]);
      }
      g_draws[1].foliageWindStrength = 0.25F;
      g_draws[1].foliageWindFrequency = 1.5F;
      g_draws[1].foliageWindPhase = 0.5F;
      CHECK(flush(lights, 3.0F) == (kDepthMaps + kPointFaces),
            "every map is drawn");
      for (std::size_t i = 0U; i < g_log.drawsOnTargets; ++i) {
        const Vec3 &wind = g_log.drawWinds[i];
        if ((i % 2U) == 0U) {
          CHECK((wind.x == 0.0F) && (wind.y == 0.0F) && (wind.z == 0.0F),
                "no wind for a still caster");
        } else {
          CHECK((wind.x == 0.25F) && (wind.y == 1.5F) && (wind.z == 3.5F),
                "the frame's wind for a swaying one");
        }
      }
    }
  }
}

/// EXPECTATION (#1674): the maps a swaying caster reaches are drawn again when
/// the wind's clock moves on, and kept while it stands still, as in a paused
/// game; a map with only still casters is kept either way. On base every map
/// was kept, whatever the time.
void test_only_the_swaying_maps_follow_the_clock() noexcept {
  start_case();
  const Vec3 bounds = g_mesh.boundsHalfExtents;
  g_mesh.boundsHalfExtents = Vec3(0.5F, 0.5F, 0.5F);
  SceneLightData lights{};
  lights.spotLightCount = 2U;
  for (std::size_t i = 0U; i < 2U; ++i) {
    SpotLightData &spot = lights.spotLights[i];
    spot.castShadow = true;
    spot.radius = 12.0F;
    spot.position = Vec3((i == 0U) ? -20.0F : 20.0F, 4.0F, 0.0F);
    spot.direction = Vec3(0.0F, -1.0F, 0.0F);
    g_draws[i].modelMatrix = at(Vec3(spot.position.x, 0.0F, 0.0F));
  }
  g_draws[0].foliageWindStrength = 0.25F;
  g_draws[0].foliageWindFrequency = 1.5F;

  CHECK(flush(lights, 1.0F) == 2U, "the first frame draws both maps");
  CHECK(flush(lights, 1.0F) == 0U, "both are kept while the clock stands");
  CHECK(flush(lights, 1.1F) == 1U, "one is drawn again when it moves on");
  const std::size_t swaying = static_cast<std::size_t>(
      g_backend.spotShadowState.slots[0].lightIndex == 0 ? 0 : 1);
  CHECK(tile_rendered(kSpotAtlasTarget, swaying, kSpotShadowMapResolution),
        "the one the swaying caster reaches");

  // The sun's cascades hold both casters.
  SceneLightData sun{};
  sun.directionalLightCount = 1U;
  sun.directionalLights[0] = three_lights().directionalLights[0];
  g_mesh.boundsHalfExtents = bounds;
  CHECK(flush(sun, 1.0F) == kShadowCascadeCount, "the cascades are drawn");
  CHECK(flush(sun, 1.0F) == 0U, "kept while the clock stands");
  CHECK(flush(sun, 1.1F) == kShadowCascadeCount, "drawn again as it moves on");
  g_draws[0].foliageWindStrength = 0.0F;
  flush(sun, 1.2F);
  CHECK(flush(sun, 1.3F) == 0U, "and kept once nothing sways");
}

/// EXPECTATION: a program a shader reload replaced redraws the maps of its
/// family, the cascades and spot maps or the point faces, and only those. On
/// base the cascades were kept as the old program had drawn them.
void test_replaced_programs_redraw_their_maps() noexcept {
  start_case();
  const SceneLightData lights = three_lights();
  CHECK(flush(lights) == (kDepthMaps + kPointFaces), "every map is drawn");
  CHECK(flush(lights) == 0U, "and kept");
  std::uint32_t replacement = 31U;
  for (ShadowCasterProgram ShadowMapPrograms::*const kind :
       {&ShadowMapPrograms::plain, &ShadowMapPrograms::skinned,
        &ShadowMapPrograms::masked, &ShadowMapPrograms::skinnedMasked,
        &ShadowMapPrograms::listed}) {
    (g_shadow.depth.*kind).program = DeviceProgramHandle{replacement++};
    CHECK(flush(lights) == kDepthMaps,
          "a new program redraws its family's maps");
    CHECK(flush(lights) == 0U, "once");
    (g_shadow.point.*kind).program = DeviceProgramHandle{replacement++};
    CHECK(flush(lights) == kPointFaces, "and the point family's its own");
    CHECK(flush(lights) == 0U, "once");
  }
}

} // namespace

int main() {
  init_shadow_flush_harness();

  test_posed_casters_are_posed_in_every_map();
  test_a_plain_caster_follows_any_other();
  test_every_caster_keeps_its_own_pose();
  test_swaying_casters_are_bent_by_the_wind();
  test_only_the_swaying_maps_follow_the_clock();
  test_replaced_programs_redraw_their_maps();

  if (g_failures != 0) {
    std::fprintf(stderr, "shadow_caster_motion_test: %d failure(s)\n",
                 g_failures);
    return EXIT_FAILURE;
  }
  std::puts("shadow_caster_motion_test passed");
  return EXIT_SUCCESS;
}
