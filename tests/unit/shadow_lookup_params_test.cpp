// Verifies what a lighting program is told about the shadow maps
// (shadow_lookup_params.h), against a fake render device and the text of the
// shader that reads it (shadow_lookup.sh): every parameter the shader
// declares is set, each map sits on the texture unit its sampler names, the
// matrices, splits, places and light indices go up in the order of the
// slots, a family that is switched off leaves a stand-in on its units, and
// the sizes the shader writes out are the maps' own.

#include "command_buffer_context.h"
#include "shadow_lookup_params.h"
#include "texture_units.h"

#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/math/vec4.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/scene_lights.h"
#include "engine/renderer/shadow_map.h"

#include "../fake_render_device.h"
#include "../test_harness.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace engine::renderer;
using engine::math::Mat4;
using engine::math::Vec3;
using engine::math::Vec4;

/// The unit of a parameter that is no sampler.
constexpr std::int32_t kNoUnit = -1;

/// One parameter shadow_lookup.sh declares, and what the program under test
/// was last given for it.
struct Declared final {
  std::string name;
  std::int32_t unit = kNoUnit;
  bool resolved = false;
  std::int32_t number = -1;
  std::vector<float> values{};
};

std::vector<Declared> g_declared;
/// Names asked for that the shader does not declare.
int g_unknownNames = 0;
std::array<std::uint32_t, 16> g_bound{};

std::string shader_text() {
  std::ifstream file(ENGINE_TEST_SOURCE_DIR
                     "/engine_assets/shaders/bgfx/shadow_lookup.sh",
                     std::ios::binary);
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

/// The parameters `text` declares, each `uniform <type> <name>...` or
/// `SAMPLER...(<name>, <unit>)` at the start of a line.
std::vector<Declared> declared_parameters(const std::string &text) {
  std::vector<Declared> declared;
  for (std::size_t start = 0U; start < text.size();) {
    std::size_t end = text.find('\n', start);
    end = (end == std::string::npos) ? text.size() : end;
    const std::string line = text.substr(start, end - start);
    start = end + 1U;
    if (line.starts_with("uniform ")) {
      const std::size_t name = line.find(' ', 8U) + 1U;
      declared.push_back(
          {.name = line.substr(name, line.find_first_of("[;", name) - name)});
    } else if (line.starts_with("SAMPLER")) {
      const std::size_t name = line.find('(') + 1U;
      const std::size_t comma = line.find(',', name);
      declared.push_back({.name = line.substr(name, comma - name),
                          .unit = static_cast<std::int32_t>(std::strtol(
                              line.c_str() + comma + 1U, nullptr, 10))});
    }
  }
  return declared;
}

/// The number that follows `before` in `text`; 0 when `text` lacks it.
double number_after(const std::string &text, std::string_view before) {
  const std::size_t at = text.find(before);
  return (at == std::string::npos)
             ? 0.0
             : std::strtod(text.c_str() + at + before.size(), nullptr);
}

Declared *find(std::string_view name) noexcept {
  for (Declared &parameter : g_declared) {
    if (parameter.name == name) {
      return &parameter;
    }
  }
  return nullptr;
}

ShaderParam named_param(DeviceProgramHandle, const char *name) noexcept {
  Declared *const parameter = find(name);
  if (parameter == nullptr) {
    std::fprintf(stderr, "the shader declares no %s\n", name);
    ++g_unknownNames;
    return kInvalidShaderParam;
  }
  parameter->resolved = true;
  return ShaderParam{static_cast<std::int32_t>(parameter - g_declared.data())};
}

void set_number(ShaderParam param, std::int32_t number) noexcept {
  g_declared[static_cast<std::size_t>(param.value)].number = number;
}

void set_values(ShaderParam param, const float *values, std::int32_t count) {
  g_declared[static_cast<std::size_t>(param.value)].values.assign(
      values, values + count);
}

void set_vec4(ShaderParam param, const float *value) noexcept {
  set_values(param, value, 4);
}
void set_vec4_array(ShaderParam param, const float *values,
                    std::int32_t count) noexcept {
  set_values(param, values, count * 4);
}
void set_mat4_array(ShaderParam param, const float *values,
                    std::int32_t count) noexcept {
  set_values(param, values, count * 16);
}

void bind_texture(std::uint32_t unit, DeviceTextureHandle texture) noexcept {
  if (unit < g_bound.size()) {
    g_bound[unit] = texture.value;
  }
}

constexpr std::uint32_t kStandIn2D = 90U;
constexpr std::uint32_t kStandInCube = 91U;
constexpr std::uint32_t kCascadeAtlas = 71U;
constexpr std::uint32_t kSpotAtlas = 72U;
constexpr std::uint32_t kFirstCube = 80U;
/// What each unit holds before an upload, to tell a unit left alone.
constexpr std::uint32_t kUntouched = 1000U;

/// A matrix no other slot has.
Mat4 numbered_matrix(float number) noexcept {
  Mat4 matrix{};
  matrix.columns[3] = Vec4(number, number + 0.25F, number + 0.5F, 1.0F);
  return matrix;
}

BackendState g_backend{};
SceneLightData g_lights{};
ShadowLookupParams g_params{};

/// A backend whose shadow passes drew every map, each slot told from the
/// next, with the point light of slot s at (s, 2 s, 3 s).
void prepare() {
  g_bound.fill(kUntouched);
  g_declared = declared_parameters(shader_text());
  g_unknownNames = 0;
  engine::tests::reset_fake_device();
  RenderDevice &device = engine::tests::fake_device();
  device.shader_param = &named_param;
  device.set_param_i32 = &set_number;
  device.set_param_vec4 = &set_vec4;
  device.set_param_vec4_array = &set_vec4_array;
  device.set_param_mat4_array = &set_mat4_array;
  device.bind_texture_slot = &bind_texture;

  g_backend.fallbackTexture2D = DeviceTextureHandle{kStandIn2D};
  g_backend.fallbackCubemap = DeviceTextureHandle{kStandInCube};
  g_backend.shadowState.atlases[g_backend.currentView].depthTexture =
      DeviceTextureHandle{kCascadeAtlas};
  g_backend.spotShadowState.depthAtlasTexture = DeviceTextureHandle{kSpotAtlas};
  for (std::size_t c = 0U; c < kShadowCascadeCount; ++c) {
    CascadeData &cascade = g_backend.shadowState.cascades[c];
    cascade.lightViewProjection = numbered_matrix(static_cast<float>(c));
    cascade.splitDistance = 10.0F * static_cast<float>(c + 1U);
  }
  for (std::size_t s = 0U; s < kMaxSpotShadowLights; ++s) {
    g_backend.spotShadowState.slots[s].lightViewProjection =
        numbered_matrix(100.0F + static_cast<float>(s));
  }
  g_lights.pointLightCount = kMaxPointShadowLights;
  for (std::size_t s = 0U; s < kMaxPointShadowLights; ++s) {
    const auto place = static_cast<float>(s);
    PointShadowData &slot = g_backend.pointShadowState.slots[s];
    slot.depthCubemap =
        DeviceTextureHandle{kFirstCube + static_cast<std::uint32_t>(s)};
    slot.lightIndex = static_cast<int>(s);
    slot.farPlane = 7.0F + place;
    g_lights.pointLights[s].position = Vec3(place, 2.0F * place, 3.0F * place);
  }
  g_params = ShadowLookupParams{};
  resolve_shadow_lookup(g_params, &device, DeviceProgramHandle{5U});
}

/// Whether the parameter `name` was given exactly `expected`.
bool given(std::string_view name, const std::vector<float> &expected) {
  const Declared *const parameter = find(name);
  return (parameter != nullptr) && (parameter->values == expected);
}

/// Whether the sampler `name` points at the unit the shader names, and that
/// unit holds `texture`.
bool sampler_reads(std::string_view name, std::uint32_t texture) {
  const Declared *const sampler = find(name);
  return (sampler != nullptr) && (sampler->unit != kNoUnit) &&
         (sampler->number == sampler->unit) &&
         (g_bound[static_cast<std::size_t>(sampler->unit)] == texture);
}

/// Whether the switch `name` was last set to `on`.
bool switched(std::string_view name, bool on) {
  const Declared *const parameter = find(name);
  return (parameter != nullptr) && (parameter->number == (on ? 1 : 0));
}

/// The sixteen numbers of each matrix, one after another.
template <typename Slots> std::vector<float> matrix_values(const Slots &slots) {
  std::vector<float> values;
  for (const auto &slot : slots) {
    for (const Vec4 &column : slot.lightViewProjection.columns) {
      values.insert(values.end(), {column.x, column.y, column.z, column.w});
    }
  }
  return values;
}

/// Whether nothing was bound outside the shadow maps' units.
bool other_units_untouched() noexcept {
  for (std::size_t unit = 0U; unit < g_bound.size(); ++unit) {
    const bool shadowUnit =
        (unit >= static_cast<std::size_t>(kShadowCascadeAtlasUnit)) &&
        (unit < (static_cast<std::size_t>(kPointShadowUnitBase) +
                 kMaxPointShadowLights));
    if (!shadowUnit && (g_bound[unit] != kUntouched)) {
      return false;
    }
  }
  return true;
}

void test_every_declared_parameter_is_resolved(engine::tests::TestContext &t) {
  prepare();
  t.check(!g_declared.empty(), "the shader's declarations were read");
  t.check(g_unknownNames == 0, "no name is asked for that the shader lacks");
  for (const Declared &parameter : g_declared) {
    if (!parameter.resolved) {
      std::fprintf(stderr, "%s is never looked up\n", parameter.name.c_str());
    }
    t.check(parameter.resolved, "a parameter the shader declares is looked up");
  }
}

void test_maps_go_up_in_slot_order(engine::tests::TestContext &t) {
  prepare();
  upload_shadow_lookup(g_params, g_backend, &engine::tests::fake_device(),
                       g_lights, ShadowFamilies{true, true, true});
  t.check(sampler_reads("uShadowAtlas", kCascadeAtlas),
          "the cascades' atlas is on its sampler's unit");
  t.check(sampler_reads("uSpotShadowAtlas", kSpotAtlas),
          "the spot lights' atlas is on its sampler's unit");
  std::vector<float> places;
  for (std::size_t s = 0U; s < kMaxPointShadowLights; ++s) {
    t.check(sampler_reads("uPointShadowMap" + std::to_string(s),
                          kFirstCube + static_cast<std::uint32_t>(s)),
            "a point light's cube is on its sampler's unit");
    const auto place = static_cast<float>(s);
    places.insert(places.end(),
                  {place, 2.0F * place, 3.0F * place, 7.0F + place});
  }
  t.check(other_units_untouched(), "no other unit is bound");
  t.check(given("uShadowMatrix", matrix_values(g_backend.shadowState.cascades)),
          "the cascades' matrices go up in order");
  t.check(given("uCascadeSplits", {10.0F, 20.0F, 30.0F, 40.0F}),
          "the cascades' ends go up in order");
  t.check(given("uSpotShadowMatrix",
                matrix_values(g_backend.spotShadowState.slots)),
          "the spot lights' matrices go up in order");
  t.check(given("uPointShadowPosFar", places),
          "the point lights' places and reaches go up in order");
  t.check(switched("uShadowEnabled", true) &&
              switched("uSpotShadowEnabled", true) &&
              switched("uPointShadowEnabled", true),
          "every family is switched on");
}

void test_family_switched_off_leaves_stand_ins(engine::tests::TestContext &t) {
  prepare();
  upload_shadow_lookup(g_params, g_backend, &engine::tests::fake_device(),
                       g_lights, ShadowFamilies{});
  t.check(sampler_reads("uShadowAtlas", kStandIn2D) &&
              sampler_reads("uSpotShadowAtlas", kStandIn2D),
          "an atlas that is off has the flat stand-in");
  for (std::size_t s = 0U; s < kMaxPointShadowLights; ++s) {
    t.check(sampler_reads("uPointShadowMap" + std::to_string(s), kStandInCube),
            "a cube that is off has the cube stand-in");
  }
  t.check(switched("uShadowEnabled", false) &&
              switched("uSpotShadowEnabled", false) &&
              switched("uPointShadowEnabled", false),
          "every family is switched off");
}

void test_families_are_told_apart(engine::tests::TestContext &t) {
  prepare();
  upload_shadow_lookup(g_params, g_backend, &engine::tests::fake_device(),
                       g_lights, ShadowFamilies{.spot = true});
  t.check(switched("uShadowEnabled", false) &&
              switched("uSpotShadowEnabled", true) &&
              switched("uPointShadowEnabled", false),
          "only the spot lights' maps are switched on");
  t.check(sampler_reads("uShadowAtlas", kStandIn2D) &&
              sampler_reads("uSpotShadowAtlas", kSpotAtlas) &&
              sampler_reads("uPointShadowMap0", kStandInCube),
          "only the spot lights' maps are bound");
}

void test_light_indices(engine::tests::TestContext &t) {
  prepare();
  upload_shadow_light_indices(g_params, &engine::tests::fake_device(),
                              ShadowLightIndices{});
  t.check(given("uSpotShadowLightIdxVec", {-1.0F, -1.0F, -1.0F, -1.0F}) &&
              given("uPointShadowLightIdxVec", {-1.0F, -1.0F, -1.0F, -1.0F}),
          "a slot belongs to no light until it is given one");
  upload_shadow_light_indices(
      g_params, &engine::tests::fake_device(),
      ShadowLightIndices{.spot = {3.0F, -1.0F, 0.0F, 6.0F},
                         .point = {-1.0F, 5.0F, 2.0F, 1.0F}});
  t.check(given("uSpotShadowLightIdxVec", {3.0F, -1.0F, 0.0F, 6.0F}),
          "the spot slots' lights go up in order");
  t.check(given("uPointShadowLightIdxVec", {-1.0F, 5.0F, 2.0F, 1.0F}),
          "the point slots' lights go up in order");
}

void test_units_are_let_go_of(engine::tests::TestContext &t) {
  prepare();
  upload_shadow_lookup(g_params, g_backend, &engine::tests::fake_device(),
                       g_lights, ShadowFamilies{true, true, true});
  unbind_shadow_maps(&engine::tests::fake_device());
  for (const Declared &parameter : g_declared) {
    t.check((parameter.unit == kNoUnit) ||
                (g_bound[static_cast<std::size_t>(parameter.unit)] ==
                 kInvalidDeviceTexture.value),
            "a map's unit is empty after the pass");
  }
  t.check(other_units_untouched(), "no other unit is let go of");
}

/// A program built without shadows declares none of the parameters.
void test_program_without_shadows(engine::tests::TestContext &t) {
  prepare();
  upload_shadow_lookup(ShadowLookupParams{}, g_backend,
                       &engine::tests::fake_device(), g_lights,
                       ShadowFamilies{true, true, true});
  upload_shadow_light_indices(ShadowLookupParams{},
                              &engine::tests::fake_device(),
                              ShadowLightIndices{});
  bool untouched = true;
  for (const Declared &parameter : g_declared) {
    untouched =
        untouched && (parameter.number == -1) && parameter.values.empty();
  }
  t.check(untouched, "nothing is set on a program that declares nothing");
}

/// The sizes the shader writes out are the maps' own.
void test_sizes_agree(engine::tests::TestContext &t) {
  const std::string text = shader_text();
  t.check(number_after(text, "#define SHADOW_CASCADE_COUNT ") ==
              static_cast<double>(kShadowCascadeCount),
          "the cascades are as many as the engine draws");
  t.check(number_after(text, "#define MAX_SPOT_SHADOW_LIGHTS ") ==
              static_cast<double>(kMaxSpotShadowLights),
          "the spot slots are as many as the engine draws");
  t.check(number_after(text, "#define MAX_POINT_SHADOW_LIGHTS ") ==
              static_cast<double>(kMaxPointShadowLights),
          "the point slots are as many as the engine draws");
  t.check(number_after(text, "#define CASCADE_SHADOW_TEXEL (1.0 / ") ==
              static_cast<double>(kShadowMapResolution),
          "a cascade's texel is that of the map drawn");
  t.check(number_after(text, "#define SPOT_SHADOW_TEXEL (1.0 / ") ==
              static_cast<double>(kSpotShadowMapResolution),
          "a spot map's texel is that of the map drawn");
}

} // namespace

int main() {
  engine::tests::TestContext t;
  test_every_declared_parameter_is_resolved(t);
  test_maps_go_up_in_slot_order(t);
  test_family_switched_off_leaves_stand_ins(t);
  test_families_are_told_apart(t);
  test_light_indices(t);
  test_units_are_let_go_of(t);
  test_program_without_shadows(t);
  test_sizes_agree(t);
  return t.finish("shadow_lookup_params_test");
}
