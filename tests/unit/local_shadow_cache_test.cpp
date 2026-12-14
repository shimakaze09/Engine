// Verifies that the spot and point shadow maps belong to the frame rather
// than to a view (#1435): the production shadow flush (flush_shadow_passes)
// draws a local light's map once and every later view's flush, and every
// later frame's, reuses it while a redraw would draw the same, the way the
// directional cascades are cached per view. A light keeps its slot while it
// stays among the nearest casters, whatever order a view's camera puts the
// lights in; a map is drawn again when what it would draw changes, and
// never kept from a frame a swapchain reset applies to, one the device
// dropped part of the draw from, or one a posed skinned caster reaches.
// A local map draws only the casters inside the light's range, which is
// what render prep keeps for every view.

#include "shadow_flush_harness.h"

#include "engine/core/cvar.h"
#include "engine/math/vec3.h"
#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/shadow_map.h"

#include "../fake_render_device.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>

using namespace engine::renderer;

namespace {

using engine::math::Vec3;

/// The clears one flush of `lights` makes, one per map it draws, with the
/// view `view` current at `camera`.
std::size_t maps_drawn(const SceneLightData &lights, std::size_t view,
                       const Vec3 &camera) noexcept {
  reset_fake_device();
  engine::tests::fake_device().debug_stats = &fake_debug_stats;
  engine::tests::fake_device().frame_applies_reset = &fake_frame_applies_reset;
  g_backend.currentView = view;
  g_backend.view().camera.position = camera;
  FrameFlushContext ctx = make_context(lights);
  flush_shadow_passes(ctx, g_shadow);
  g_backend.currentView = 0U;
  return g_log.clearsOnTargets;
}

std::size_t maps_drawn(const SceneLightData &lights) noexcept {
  return maps_drawn(lights, 0U, Vec3(0.0F, 0.0F, 0.0F));
}

/// Two shadowed spot lights, one either side of the origin, and a
/// shadowed point light above it.
SceneLightData two_spots_and_a_point() noexcept {
  SceneLightData lights{};
  lights.spotLightCount = 2U;
  lights.pointLightCount = 1U;
  for (std::size_t i = 0U; i < 2U; ++i) {
    SpotLightData &spot = lights.spotLights[i];
    spot.castShadow = true;
    spot.radius = 12.0F;
    spot.position = Vec3((i == 0U) ? -3.0F : 3.0F, 4.0F, 0.0F);
    spot.direction = Vec3(0.0F, -1.0F, 0.0F);
  }
  lights.pointLights[0].castShadow = true;
  lights.pointLights[0].radius = 8.0F;
  lights.pointLights[0].position = Vec3(0.0F, 3.0F, 0.0F);
  return lights;
}

/// EXPECTATION (#1435): with the editor's two views drawn every frame, the
/// first view's flush draws the spot and point maps and the second view's
/// reuses them, though its camera ranks the two spot lights the other way
/// round and lists the casters in another order, one of them in its
/// auxiliary list under another depth. On base every view's flush drew
/// every map again: 2 spot tiles and 6 point faces per view per frame.
void test_views_share_the_local_maps() noexcept {
  reset_backend();
  const SceneLightData lights = two_spots_and_a_point();
  const Vec3 nearFirst(-6.0F, 4.0F, 0.0F);
  const Vec3 nearSecond(6.0F, 4.0F, 0.0F);
  CHECK(maps_drawn(lights, 0U, nearFirst) == 8U,
        "the first view draws both spot maps and the six point faces");
  const int firstSlot = g_backend.spotShadowState.slots[0].lightIndex;

  // The second view sees one caster and lists the other as culled.
  DrawCommand culled = g_draws[0];
  culled.passMask = kPassShadowCaster;
  culled.sortKey.value = draw_key_state_bits(culled.sortKey) | 0x1234U;
  reset_fake_device();
  g_backend.currentView = 1U;
  g_backend.view().camera.position = nearSecond;
  FrameFlushContext ctx = make_context(lights);
  ctx.commandBufferView = {&g_draws[1], 1U};
  ctx.opaqueCount = 1U;
  ctx.totalCount = 1U;
  ctx.auxiliaryView = {&culled, 1U};
  ctx.auxiliaryOpaqueCount = 1U;
  flush_shadow_passes(ctx, g_shadow);
  g_backend.currentView = 0U;
  CHECK((g_log.bindCount == 0U) && (g_log.drawsOnTargets == 0U),
        "the second view reuses every map the first drew");
  CHECK(ctx.doSpotShadows && ctx.doPointShadows,
        "and still has the lighting sample them");
  CHECK(g_backend.spotShadowState.slots[0].lightIndex == firstSlot,
        "each spot light keeps the slot the first view gave it");
  CHECK(maps_drawn(lights, 0U, nearFirst) == 0U,
        "and the next frame's first view reuses them too");
}

/// EXPECTATION (#1435): a light keeps its slot while it stays among the
/// nearest casters, so a camera that reorders the four nearest draws
/// nothing, and a fifth light that comes nearer than one of them takes
/// that one's slot alone: one map drawn, the other three kept.
void test_lights_keep_their_slots() noexcept {
  reset_backend();
  SceneLightData lights{};
  lights.spotLightCount = 5U;
  for (std::size_t i = 0U; i < 5U; ++i) {
    SpotLightData &spot = lights.spotLights[i];
    spot.castShadow = true;
    spot.radius = 12.0F;
    spot.direction = Vec3(0.0F, -1.0F, 0.0F);
    spot.position = Vec3(10.0F * static_cast<float>(i), 4.0F, 0.0F);
  }
  CHECK(maps_drawn(lights, 0U, Vec3(-5.0F, 0.0F, 0.0F)) == 4U,
        "the four nearest lights take the four slots");
  int before[kMaxSpotShadowLights] = {};
  for (std::size_t s = 0U; s < kMaxSpotShadowLights; ++s) {
    before[s] = g_backend.spotShadowState.slots[s].lightIndex;
  }
  CHECK(maps_drawn(lights, 0U, Vec3(15.0F, 0.0F, 0.0F)) == 0U,
        "a camera that reorders the same four draws nothing");
  bool kept = true;
  for (std::size_t s = 0U; s < kMaxSpotShadowLights; ++s) {
    kept = kept && (g_backend.spotShadowState.slots[s].lightIndex == before[s]);
  }
  CHECK(kept, "and every light stays in its slot");
  CHECK(maps_drawn(lights, 0U, Vec3(45.0F, 0.0F, 0.0F)) == 1U,
        "a fifth light coming nearer than one draws only its own map");
  std::size_t moved = 0U;
  for (std::size_t s = 0U; s < kMaxSpotShadowLights; ++s) {
    const int now = g_backend.spotShadowState.slots[s].lightIndex;
    moved += (now != before[s]) ? 1U : 0U;
    CHECK((now != before[s]) == (before[s] == 0),
          "the farthest light's slot alone changes hands");
  }
  CHECK(moved == 1U, "one slot changes hands");
}

/// EXPECTATION (#1435): a cached spot map is drawn again exactly when what
/// it would draw changes: a caster moving in the light's range, a caster
/// whose geometry arrives, the light moving; and not when a caster moves
/// outside the range. With r_shadow_cache off every flush draws it.
void test_spot_map_redraws_on_change() noexcept {
  const Vec3 sceneBounds = g_mesh.boundsHalfExtents;
  g_mesh.boundsHalfExtents = Vec3(0.5F, 0.5F, 0.5F);
  reset_backend();
  SceneLightData lights{};
  lights.spotLightCount = 1U;
  lights.spotLights[0].castShadow = true;
  lights.spotLights[0].radius = 10.0F;
  lights.spotLights[0].position = Vec3(0.0F, 5.0F, 0.0F);
  lights.spotLights[0].direction = Vec3(0.0F, -1.0F, 0.0F);
  g_draws[0].modelMatrix = at(Vec3(0.0F, 0.0F, 0.0F));
  g_draws[1].modelMatrix = at(Vec3(50.0F, 0.0F, 0.0F));

  CHECK(maps_drawn(lights) == 1U, "the first frame draws the map");
  CHECK(maps_drawn(lights) == 0U, "an unchanged frame reuses it");
  g_draws[1].modelMatrix = at(Vec3(60.0F, 0.0F, 0.0F));
  CHECK(maps_drawn(lights) == 0U,
        "a caster moving outside the light's range changes nothing");
  g_draws[0].modelMatrix = at(Vec3(0.5F, 0.0F, 0.0F));
  CHECK((maps_drawn(lights) == 1U) && (g_log.drawsOnTargets == 1U),
        "a caster moving in the range redraws the map with it alone");
  g_meshResolves = false;
  CHECK(maps_drawn(lights) == 1U, "a caster losing its geometry redraws it");
  g_meshResolves = true;
  CHECK(maps_drawn(lights) == 1U, "and its geometry arriving redraws it");
  lights.spotLights[0].position = Vec3(0.0F, 6.0F, 0.0F);
  CHECK(maps_drawn(lights) == 1U, "the light moving redraws it");
  CHECK(maps_drawn(lights) == 0U, "and the frame after reuses it again");

  engine::core::cvar_set_bool("r_shadow_cache", false);
  CHECK((maps_drawn(lights) == 1U) && (maps_drawn(lights) == 1U),
        "with r_shadow_cache off every frame draws the map");
  engine::core::cvar_set_bool("r_shadow_cache", true);

  g_draws[0].modelMatrix = engine::math::Mat4();
  g_draws[1].modelMatrix = engine::math::Mat4();
  g_mesh.boundsHalfExtents = sceneBounds;
}

/// EXPECTATION (#1435): a point light's faces are cached one by one, so a
/// caster moving beside the light redraws the faces it reaches before or
/// after the move and keeps the rest.
void test_point_faces_redraw_alone() noexcept {
  const Vec3 sceneBounds = g_mesh.boundsHalfExtents;
  g_mesh.boundsHalfExtents = Vec3(0.5F, 0.5F, 0.5F);
  reset_backend();
  SceneLightData lights{};
  lights.pointLightCount = 1U;
  lights.pointLights[0].castShadow = true;
  lights.pointLights[0].radius = 8.0F;
  g_draws[0].modelMatrix = at(Vec3(3.0F, 0.0F, 0.0F));
  g_draws[1].modelMatrix = at(Vec3(50.0F, 0.0F, 0.0F));
  CHECK(maps_drawn(lights) == 6U, "the first frame draws the six faces");
  g_draws[0].modelMatrix = at(Vec3(3.5F, 0.0F, 0.0F));
  const std::size_t redrawn = maps_drawn(lights);
  CHECK((redrawn >= 1U) && (redrawn < 6U),
        "a caster moving beside the light redraws only the faces it reaches");
  CHECK(maps_drawn(lights) == 0U, "and the frame after reuses all six");
  g_draws[0].modelMatrix = engine::math::Mat4();
  g_draws[1].modelMatrix = engine::math::Mat4();
  g_mesh.boundsHalfExtents = sceneBounds;
}

/// EXPECTATION (#1435): a local map drawn on a frame a swapchain reset
/// applies to, or one the device dropped part of the draw from, is drawn
/// again the next frame, and that clean render is kept; a map a posed
/// skinned caster reaches is drawn every frame.
void test_local_maps_keep_only_landed_still_renders() noexcept {
  reset_backend();
  SceneLightData lights{};
  lights.spotLightCount = 1U;
  lights.spotLights[0].castShadow = true;
  lights.spotLights[0].direction = Vec3(0.0F, -1.0F, 0.0F);
  g_resetFrame = true;
  CHECK(maps_drawn(lights) == 1U, "a reset frame draws the map");
  g_resetFrame = false;
  CHECK(maps_drawn(lights) == 1U, "the frame after draws it again");
  CHECK(maps_drawn(lights) == 0U, "and that render is kept");

  lights.spotLights[0].radius = 11.0F;
  g_dropDraws = true;
  CHECK((maps_drawn(lights) == 1U) && (maps_drawn(lights) == 1U),
        "a map the device drops from is drawn again");
  g_dropDraws = false;
  CHECK(maps_drawn(lights) == 1U, "the first clean render is drawn");
  CHECK(maps_drawn(lights) == 0U, "and kept at once");
  g_droppedOperations = 0U;

  g_draws[1].skinPalette = 0U;
  CHECK((maps_drawn(lights) == 1U) && (maps_drawn(lights) == 1U),
        "a map a posed skinned caster reaches is drawn every frame");
  g_draws[1].skinPalette = kInvalidSkinPalette;
}

/// EXPECTATION (#1435): a local map draws only the casters inside the
/// light's range. A caster in the corner of a point face's frustum but
/// beyond the radius shadows nothing the light reaches, and a view whose
/// camera culls it does not list it, so drawing it would make the views'
/// maps differ. On base it was drawn into the faces whose frustum held it.
void test_casters_beyond_the_range_are_culled() noexcept {
  const Vec3 sceneBounds = g_mesh.boundsHalfExtents;
  g_mesh.boundsHalfExtents = Vec3(0.5F, 0.5F, 0.5F);
  reset_backend();
  SceneLightData lights{};
  lights.pointLightCount = 1U;
  lights.pointLights[0].castShadow = true;
  lights.pointLights[0].radius = 5.0F;
  g_draws[0].modelMatrix = at(Vec3(4.5F, 4.5F, 0.0F));
  g_draws[1].modelMatrix = at(Vec3(50.0F, 0.0F, 0.0F));
  CHECK((maps_drawn(lights) == 6U) && (g_log.drawsOnTargets == 0U),
        "a caster beyond the range draws into no face");
  g_draws[0].modelMatrix = at(Vec3(3.0F, 3.0F, 0.0F));
  reset_backend();
  CHECK((maps_drawn(lights) == 6U) && (g_log.drawsOnTargets >= 1U),
        "the same caster inside the range draws into the faces it reaches");
  g_draws[0].modelMatrix = engine::math::Mat4();
  g_draws[1].modelMatrix = engine::math::Mat4();
  g_mesh.boundsHalfExtents = sceneBounds;
}

} // namespace

int main() {
  init_shadow_flush_harness();
  engine::core::cvar_register_bool("r_shadow_cache", true, "test");

  test_views_share_the_local_maps();
  test_lights_keep_their_slots();
  test_spot_map_redraws_on_change();
  test_point_faces_redraw_alone();
  test_local_maps_keep_only_landed_still_renders();
  test_casters_beyond_the_range_are_culled();

  if (g_failures != 0) {
    std::fprintf(stderr, "local_shadow_cache_test: %d failure(s)\n",
                 g_failures);
    return 1;
  }
  std::puts("local_shadow_cache_test passed");
  return 0;
}
