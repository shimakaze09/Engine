// Verifies the forward path's light selection against a fake render
// device (#565 row 2): the fixed point/spot arrays receive the lights
// nearest the active camera (ties by index), not the first eight by
// index, and the shadow-slot indices the forward shader compares against
// its loop position are remapped to positions in that selection (or -1
// for a light that was not selected). A light whose culling mask shares
// no bit with a draw's render layers is never selected for it, and a
// directional one is uploaded unreaching (#1492).

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shadow_map.h"
#include "forward_programs_state.h"

#include "../fake_render_device.h"

#include <cmath>
#include <cstdint>
#include <cstdio>

namespace engine::renderer {

namespace {

constexpr std::int32_t kPointPosRadiusParam = 11;
constexpr std::int32_t kSpotPosRadiusParam = 12;
constexpr std::int32_t kPointCountParam = 13;
constexpr std::int32_t kPointShadowIdxParam = 14;
constexpr std::int32_t kSpotShadowIdxParam = 15;
constexpr std::int32_t kDirDirectionParam = 16;

/// What the fake device records from the light and shadow uploads.
struct Uploads final {
  float pointPosRadius[kForwardMaxPointLights * 4U] = {};
  std::int32_t pointCount = -1;
  float spotPosRadius[kForwardMaxSpotLights * 4U] = {};
  std::int32_t spotCount = -1;
  float pointShadowIdx[4] = {-2.0F, -2.0F, -2.0F, -2.0F};
  float spotShadowIdx[4] = {-2.0F, -2.0F, -2.0F, -2.0F};
  float dirDirection[kMaxDirectionalLights * 4U] = {};
  std::int32_t dirCount = -1;
};

Uploads g_uploads{};

void fake_set_param_vec4_array(ShaderParam param, const float *values,
                               std::int32_t count) noexcept {
  if (param.value == kPointPosRadiusParam) {
    g_uploads.pointCount = count;
    for (std::int32_t i = 0; i < count * 4; ++i) {
      g_uploads.pointPosRadius[i] = values[i];
    }
  } else if (param.value == kSpotPosRadiusParam) {
    g_uploads.spotCount = count;
    for (std::int32_t i = 0; i < count * 4; ++i) {
      g_uploads.spotPosRadius[i] = values[i];
    }
  } else if (param.value == kDirDirectionParam) {
    g_uploads.dirCount = count;
    for (std::int32_t i = 0; i < count * 4; ++i) {
      g_uploads.dirDirection[i] = values[i];
    }
  }
}
void fake_set_param_vec4(ShaderParam param, const float *values) noexcept {
  if (param.value == kPointShadowIdxParam) {
    for (int i = 0; i < 4; ++i) {
      g_uploads.pointShadowIdx[i] = values[i];
    }
  } else if (param.value == kSpotShadowIdxParam) {
    for (int i = 0; i < 4; ++i) {
      g_uploads.spotShadowIdx[i] = values[i];
    }
  }
}
void reset_fake_device() noexcept {
  g_uploads = Uploads{};
  tests::reset_fake_device();
  RenderDevice &device = tests::fake_device();
  device.set_param_vec4_array = &fake_set_param_vec4_array;
  device.set_param_vec4 = &fake_set_param_vec4;
  device.set_param_i32 = &tests::fake::set_param_i32;
  device.set_param_f32 = &tests::fake::set_param_f32;
  device.set_param_vec3 = &tests::fake::set_param_vec3;
  device.set_param_mat4 = &tests::fake::set_param_mat4;
  device.set_param_mat4_array = &tests::fake::set_param_mat4_array;
  device.bind_texture_slot = &tests::fake::bind_texture_slot;
}

} // namespace

// Link seam: material textures, which these uploads never touch.
DeviceTextureHandle texture_device_handle(TextureHandle) noexcept {
  return kInvalidDeviceTexture;
}

} // namespace engine::renderer

namespace {

using namespace engine::renderer;

int g_failures = 0;

#define CHECK(cond, msg)                                                       \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__);           \
      ++g_failures;                                                            \
    }                                                                          \
  } while (false)

BackendState g_backend{};
ForwardPrograms g_programs{};

void reset_backend() noexcept {
  g_backend = BackendState{};
  g_programs = ForwardPrograms{};
  g_programs.pointLightPosRadiusParam = ShaderParam{kPointPosRadiusParam};
  g_programs.spotLightPosRadiusParam = ShaderParam{kSpotPosRadiusParam};
  g_programs.pointLightCountLocation = ShaderParam{kPointCountParam};
  g_programs.shadows.pointLightIndices = ShaderParam{kPointShadowIdxParam};
  g_programs.shadows.spotLightIndices = ShaderParam{kSpotShadowIdxParam};
  g_programs.dirLightDirectionParam = ShaderParam{kDirDirectionParam};
  // Lights are selected nearest the camera of the view being rendered.
  g_backend.view().camera.position = engine::math::Vec3(0.0F, 0.0F, 0.0F);
}

/// Twelve point lights: the four lowest indices sit 100 m away, the
/// eight highest 1..8 m away in reverse index order.
SceneLightData make_lights() noexcept {
  SceneLightData lights{};
  lights.pointLightCount = 12U;
  for (std::size_t i = 0U; i < 4U; ++i) {
    lights.pointLights[i].position = engine::math::Vec3(100.0F + static_cast<float>(i), 0.0F, 0.0F);
    lights.pointLights[i].radius = static_cast<float>(i);
  }
  for (std::size_t i = 4U; i < 12U; ++i) {
    // index 4 -> 8 m, index 11 -> 1 m
    lights.pointLights[i].position =
        engine::math::Vec3(0.0F, static_cast<float>(12U - i), 0.0F);
    lights.pointLights[i].radius = static_cast<float>(i);
  }
  lights.spotLightCount = 10U;
  for (std::size_t i = 0U; i < 10U; ++i) {
    // index 0 farthest (10 m) ... index 9 nearest (1 m)
    lights.spotLights[i].position =
        engine::math::Vec3(0.0F, 0.0F, static_cast<float>(10U - i));
    lights.spotLights[i].radius = static_cast<float>(i);
  }
  return lights;
}

/// EXPECTATION: the eight nearest point lights are uploaded, nearest
/// first, identified through the radius each light carries as its index.
void test_nearest_point_lights_uploaded() noexcept {
  reset_backend();
  reset_fake_device();
  const SceneLightData lights = make_lights();
  upload_pbr_lighting_uniforms(g_programs, g_backend,
                               &engine::tests::fake_device(), lights);
  CHECK(g_uploads.pointCount == 8, "eight point lights uploaded");
  bool nearestFirst = true;
  for (std::size_t i = 0U; i < 8U; ++i) {
    // Nearest is index 11 (1 m), then 10, ... down to index 4 (8 m).
    const float expectedIndex = static_cast<float>(11U - i);
    if (g_uploads.pointPosRadius[i * 4U + 3U] != expectedIndex) {
      nearestFirst = false;
    }
  }
  CHECK(nearestFirst, "uploaded point lights are the nearest, nearest first");
  CHECK(g_uploads.spotCount == 8, "eight spot lights uploaded");
  CHECK(g_uploads.spotPosRadius[3] == 9.0F, "nearest spot light first");
  CHECK(g_uploads.spotPosRadius[7U * 4U + 3U] == 2.0F,
        "eighth-nearest spot light last; the two farthest are left out");
}

/// EXPECTATION: a shadow slot's scene light index is uploaded as the
/// light's position within the selection, or -1 when unselected.
void test_shadow_slots_remap_to_upload_positions() noexcept {
  reset_backend();
  reset_fake_device();
  g_backend.pointShadowState.slots[0].lightIndex = 10; // 2 m: position 1
  g_backend.pointShadowState.slots[1].lightIndex = 0;  // 100 m: unselected
  g_backend.spotShadowState.slots[0].lightIndex = 9;   // nearest: position 0
  g_backend.spotShadowState.slots[1].lightIndex = 1;   // 9 m: unselected
  const SceneLightData lights = make_lights();
  bind_pbr_shadow_uniforms(
      g_programs, g_backend, &engine::tests::fake_device(), lights,
      ShadowFamilies{.directional = false, .spot = true, .point = true});
  CHECK(g_uploads.pointShadowIdx[0] == 1.0F,
        "point slot maps to its upload position");
  CHECK(g_uploads.pointShadowIdx[1] == -1.0F,
        "point slot whose light is not uploaded reads -1");
  CHECK(g_uploads.pointShadowIdx[2] == -1.0F, "unused point slot reads -1");
  CHECK(g_uploads.spotShadowIdx[0] == 0.0F,
        "spot slot maps to its upload position");
  CHECK(g_uploads.spotShadowIdx[1] == -1.0F,
        "spot slot whose light is not uploaded reads -1");
}

/// EXPECTATION: equal distances break ties by index, so the lit set does
/// not depend on creation order.
void test_ties_break_by_index() noexcept {
  reset_backend();
  reset_fake_device();
  SceneLightData lights{};
  lights.pointLightCount = 10U;
  for (std::size_t i = 0U; i < 10U; ++i) {
    lights.pointLights[i].position = engine::math::Vec3(3.0F, 0.0F, 0.0F);
    lights.pointLights[i].radius = static_cast<float>(i);
  }
  upload_pbr_lighting_uniforms(g_programs, g_backend,
                               &engine::tests::fake_device(), lights);
  bool ascending = true;
  for (std::size_t i = 0U; i < 8U; ++i) {
    if (g_uploads.pointPosRadius[i * 4U + 3U] != static_cast<float>(i)) {
      ascending = false;
    }
  }
  CHECK(ascending, "equidistant lights upload in index order");
}

/// EXPECTATION: a draw is shaded only by the lights whose culling mask
/// shares a bit with its render layers. Within the program's capacity the
/// candidates keep scene order; past it the nearest candidates win, and an
/// excluded light frees its slot rather than taking it. Every directional
/// light is uploaded, the unreaching ones with a w of 0.
void test_culling_masks_select_per_layers() noexcept {
  reset_backend();
  reset_fake_device();
  SceneLightData lights = make_lights();
  // Odd point lights on layer 1 only, even ones on every layer.
  for (std::size_t i = 0U; i < 12U; ++i) {
    lights.pointLights[i].layers = ((i % 2U) == 1U) ? 0x2U : 0xFFFFFFFFU;
  }
  lights.spotLightCount = 3U;
  lights.spotLights[1].layers = 0x2U;
  lights.directionalLightCount = 2U;
  lights.directionalLights[0].layers = 0x2U;
  lights.directionalLights[1].layers = 0x5U;

  ForwardDrawReach reach{};
  reach.radius = 1000.0F;
  reach.layers = 0x1U;
  const ForwardLightSelection onDefault =
      select_forward_lights_for_bounds(lights, reach);
  // Six even point lights reach layer 0: within capacity, in scene order.
  bool evensInOrder = onDefault.pointCount == 6U;
  for (std::size_t i = 0U; evensInOrder && (i < 6U); ++i) {
    evensInOrder = onDefault.point[i] == (i * 2U);
  }
  CHECK(evensInOrder, "only the lights reaching layer 0, in scene order");
  CHECK((onDefault.spotCount == 2U) && (onDefault.spot[0] == 0U) &&
            (onDefault.spot[1] == 2U),
        "the spot light on layer 1 only is left out");
  CHECK(onDefault.directionalReach == 0x2U,
        "only the second sun reaches layer 0");

  reach.layers = 0x2U;
  const ForwardLightSelection onLayerOne =
      select_forward_lights_for_bounds(lights, reach);
  // All twelve reach layer 1: past capacity, the eight nearest.
  CHECK((onLayerOne.pointCount == 8U) && (onLayerOne.point[0] == 11U) &&
            (onLayerOne.point[7] == 4U),
        "past capacity, the nearest reaching lights");
  CHECK(onLayerOne.directionalReach == 0x1U,
        "only the first sun reaches layer 1");

  reach.layers = 0U;
  const ForwardLightSelection onNoLayer =
      select_forward_lights_for_bounds(lights, reach);
  CHECK((onNoLayer.pointCount == 0U) && (onNoLayer.spotCount == 0U) &&
            (onNoLayer.directionalReach == 0U),
        "a draw on no layer is lit by nothing");

  upload_forward_light_selection(
      g_programs, g_backend, &engine::tests::fake_device(), lights, onDefault);
  CHECK((g_uploads.dirCount == 2) && (g_uploads.dirDirection[3] == 0.0F) &&
            (g_uploads.dirDirection[7] == 1.0F),
        "each sun uploads with its reach in w");
  reset_fake_device();
  upload_pbr_lighting_uniforms(g_programs, g_backend,
                               &engine::tests::fake_device(), lights);
  CHECK((g_uploads.dirDirection[3] == 1.0F) &&
            (g_uploads.dirDirection[7] == 1.0F),
        "the pass-wide upload has every sun reaching");
}

/// EXPECTATION: past the program's capacity a light counts for a draw when
/// its range meets the draw's bounding sphere, touching it included; one
/// that falls short does not, nor one without a range inside the bounds.
void test_range_must_meet_the_bounds() noexcept {
  SceneLightData lights{};
  lights.pointLightCount = 10U;
  for (std::size_t i = 0U; i < 10U; ++i) {
    // The bounds end 3 m from every light, where the range of an even one
    // does too.
    lights.pointLights[i].position = engine::math::Vec3(0.0F, 4.0F, 0.0F);
    lights.pointLights[i].radius = ((i % 2U) == 0U) ? 3.0F : 2.75F;
  }
  lights.pointLights[9].position = engine::math::Vec3(0.0F, 0.0F, 0.0F);
  lights.pointLights[9].radius = 0.0F;
  ForwardDrawReach reach{};
  reach.radius = 1.0F;
  const ForwardLightSelection selection =
      select_forward_lights_for_bounds(lights, reach);
  bool evensInOrder = selection.pointCount == 5U;
  for (std::size_t i = 0U; evensInOrder && (i < 5U); ++i) {
    evensInOrder = selection.point[i] == (i * 2U);
  }
  CHECK(evensInOrder, "only the lights whose range meets the bounds");
}

} // namespace

/// Runs this executable or test program.
int main() {
  test_nearest_point_lights_uploaded();
  test_shadow_slots_remap_to_upload_positions();
  test_ties_break_by_index();
  test_culling_masks_select_per_layers();
  test_range_must_meet_the_bounds();
  if (g_failures != 0) {
    std::fprintf(stderr, "forward_light_selection_test: %d failure(s)\n",
                 g_failures);
    return 1;
  }
  std::puts("forward_light_selection_test passed");
  return 0;
}
