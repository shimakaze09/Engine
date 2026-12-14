// Verifies the production scene-capture pass (flush_scene_captures) against
// a fake render device: a mesh whose albedo is the capture being rendered
// (a monitor that its own capture camera can see) is drawn with the
// fallback texture instead of sampling that capture's colour target while
// the pass renders into it, and a mesh with an ordinary texture, or showing
// another capture, still samples it. Each draw is shaded with its own
// material's program, as the main view shades it: a Toon draw in a capture
// is issued with the Toon program, not the physically-based one. Past the
// eight point lights the program holds, each draw is lit by the lights
// that reach it, not by the ones nearest the camera.

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/texture_loader.h"
#include "forward_programs_state.h"

#include "../fake_render_device.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace engine::renderer {

namespace {

/// The texture handles the capture targets register as, one per slot, and
/// the ordinary texture a material names.
constexpr std::uint32_t kCaptureHandleBase = 500U;
constexpr TextureHandle kOrdinaryTexture{7U};
constexpr DeviceTextureHandle kOrdinaryDeviceTexture{7007U};

GpuMesh g_mesh{};

/// What slot 0 held at each draw, and the target the draw landed on.
struct DrawRecord final {
  std::uint32_t albedo = 0U;
  std::uint32_t target = 0U;
  std::uint32_t program = 0U;
};
constexpr std::size_t kMaxDraws = 16U;
DrawRecord g_drawLog[kMaxDraws] = {};
std::size_t g_drawCount = 0U;
std::uint32_t g_slot0 = 0U;
std::uint32_t g_boundTarget = 0U;
std::uint32_t g_boundProgram = 0U;

void record_bind_texture_slot(std::uint32_t slot,
                              DeviceTextureHandle texture) noexcept {
  if (slot == 0U) {
    g_slot0 = texture.value;
  }
}

void record_bind_render_target(RenderTargetHandle target) noexcept {
  g_boundTarget = target.value;
}

/// The point-light positions uploaded last, and those in effect at each
/// draw.
constexpr ShaderParam kPointPosRadiusParam{40};
float g_pointPositions[8U * 4U] = {};
std::int32_t g_pointCount = 0;
struct DrawLights final {
  float positions[8U * 4U] = {};
  std::int32_t count = 0;
};
DrawLights g_drawLights[kMaxDraws] = {};

constexpr ShaderParam kPointCountParam{41};

void record_vec4_array(ShaderParam param, const float *values,
                       std::int32_t count) noexcept {
  if ((param == kPointPosRadiusParam) && (count >= 0) && (count <= 8)) {
    std::memcpy(g_pointPositions, values,
                sizeof(float) * 4U * static_cast<std::size_t>(count));
  }
}

/// The shader reads only as many lights as the count says.
void record_i32(ShaderParam param, std::int32_t value) noexcept {
  if (param == kPointCountParam) {
    g_pointCount = value;
  }
}

void record_bind_program(DeviceProgramHandle program) noexcept {
  g_boundProgram = program.value;
}

void record_draw_indexed(DeviceGeometryHandle, std::int32_t,
                         std::int32_t) noexcept {
  if (g_drawCount < kMaxDraws) {
    g_drawLog[g_drawCount] = DrawRecord{g_slot0, g_boundTarget, g_boundProgram};
    std::memcpy(g_drawLights[g_drawCount].positions, g_pointPositions,
                sizeof(g_pointPositions));
    g_drawLights[g_drawCount].count = g_pointCount;
  }
  ++g_drawCount;
}

void reset_fake_device() noexcept {
  tests::reset_fake_device();
  RenderDevice &device = tests::fake_device();
  device.create_texture = &tests::fake::create_texture;
  device.destroy_texture = &tests::fake::destroy_texture;
  device.create_render_target = &tests::fake::create_render_target;
  device.destroy_render_target = &tests::fake::destroy_render_target;
  device.bind_render_target = &record_bind_render_target;
  device.bind_texture_slot = &record_bind_texture_slot;
  device.bind_program = &record_bind_program;
  device.draw_indexed = &record_draw_indexed;
  device.set_param_f32 = &tests::fake::set_param_f32;
  device.set_param_i32 = &record_i32;
  device.set_param_vec2 = &tests::fake::set_param_vec2;
  device.set_param_vec3 = &tests::fake::set_param_vec3;
  device.set_param_vec4 = &tests::fake::set_param_vec4;
  device.set_param_mat3 = &tests::fake::set_param_mat3;
  device.set_param_mat4 = &tests::fake::set_param_mat4;
  device.set_param_vec4_array = &record_vec4_array;
  device.set_param_mat4_array = &tests::fake::set_param_mat4_array;
  device.set_viewport = &tests::fake::set_viewport;
  device.apply_render_state = &tests::fake::apply_render_state;
  device.clear = &tests::fake::clear;
  g_drawCount = 0U;
  g_slot0 = 0U;
  g_boundTarget = 0U;
  g_boundProgram = 0U;
  g_pointCount = 0;
}

} // namespace

// Link seams: the texture system (each capture slot registers as its own
// handle, which resolves to that slot's current colour target; one other
// handle is an ordinary texture) and the mesh registry (every handle
// resolves to one indexed mesh).
TextureHandle register_external_texture(DeviceTextureHandle) noexcept {
  static std::uint32_t next = kCaptureHandleBase;
  return TextureHandle{next++};
}
bool update_external_texture(TextureHandle, DeviceTextureHandle) noexcept {
  return true;
}
void unload_texture(TextureHandle) noexcept {}
DeviceTextureHandle texture_device_handle(TextureHandle handle) noexcept {
  if (handle == kOrdinaryTexture) {
    return kOrdinaryDeviceTexture;
  }
  for (std::size_t slot = 0U; slot < kMaxSceneCaptures; ++slot) {
    const SceneCaptureTarget &target =
        backend_state().sceneCaptureTargets[slot];
    if ((handle != kInvalidTextureHandle) && (target.textureHandle == handle)) {
      return target.colorTexture;
    }
  }
  return kInvalidDeviceTexture;
}
const GpuMesh *lookup_gpu_mesh(const GpuMeshRegistry *, MeshHandle) noexcept {
  return &g_mesh;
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

constexpr std::size_t kDrawCount = 3U;
DrawCommand g_draws[kDrawCount] = {};

FrameFlushContext make_context(const SceneLightData &lights) noexcept {
  return FrameFlushContext{.backend = backend_state(),
                           .dev = render_device(),
                           .commandBufferView = {g_draws, kDrawCount},
                           .registry = nullptr,
                           .lights = lights,
                           .timeSeconds = 0.0F,
                           .passRes = get_pass_resources(),
                           .drawableWidth = 64,
                           .drawableHeight = 64,
                           .fogSettings = {},
                           .heightFogSettings = {},
                           .envSkyboxTexture = {},
                           .ibl = {},
                           .viewMat = {},
                           .projMat = {},
                           .viewProjection = {},
                           .nearP = 0.1F,
                           .farP = 100.0F,
                           .opaqueCount = kDrawCount,
                           .totalCount = kDrawCount,
                           .opaqueBatchCount = 0U,
                           .gbufferDebugMode = 0};
}

/// EXPECTATION: with two captures, capture 0's pass draws the mesh showing
/// capture 0 with the fallback texture, and the meshes showing capture 1
/// and an ordinary texture with theirs; capture 1's pass likewise refuses
/// only capture 1. No draw ever samples the target it lands on.
void test_capture_never_samples_its_own_target() noexcept {
  reset_fake_device();
  BackendState &backend = backend_state();
  ForwardPrograms programs{};
  programs.program = DeviceProgramHandle{1U};
  backend.fallbackTexture2D = DeviceTextureHandle{9000U};
  g_mesh = GpuMesh{};
  g_mesh.geometry = DeviceGeometryHandle{1U};
  g_mesh.vertexCount = 3U;
  g_mesh.indexCount = 3U;

  SceneCaptureRequest requests[2] = {};
  for (SceneCaptureRequest &request : requests) {
    request.width = 64U;
    request.height = 64U;
    request.camera.position = engine::math::Vec3(0.0F, 0.0F, 5.0F);
    request.camera.target = engine::math::Vec3(0.0F, 0.0F, 0.0F);
  }
  set_scene_capture_requests(requests, 2U);

  for (DrawCommand &draw : g_draws) {
    draw = DrawCommand{};
    draw.mesh = MeshHandle{1U};
    draw.material.opacity = 1.0F;
  }
  g_draws[0].material.albedoTexture = scene_capture_texture_handle(0U);
  g_draws[1].material.albedoTexture = scene_capture_texture_handle(1U);
  g_draws[2].material.albedoTexture = kOrdinaryTexture;

  // Targets are created as each capture first renders, so the first frame
  // creates them and the second is the steady state asserted on.
  SceneLightData lights{};
  FrameFlushContext ctx = make_context(lights);
  flush_scene_captures(ctx, programs);
  g_drawCount = 0U;
  flush_scene_captures(ctx, programs);

  const SceneCaptureTarget &first = backend.sceneCaptureTargets[0];
  const SceneCaptureTarget &second = backend.sceneCaptureTargets[1];
  CHECK((first.colorTexture != kInvalidDeviceTexture) &&
            (second.colorTexture != kInvalidDeviceTexture) &&
            (first.colorTexture != second.colorTexture),
        "both captures created their own colour target");
  CHECK(g_drawCount == 2U * kDrawCount,
        "each capture draws every mesh, the self-referencing one included");
  if (g_drawCount != 2U * kDrawCount) {
    set_scene_capture_requests(nullptr, 0U);
    return;
  }

  const DrawRecord *firstPass = &g_drawLog[0];
  const DrawRecord *secondPass = &g_drawLog[kDrawCount];
  for (std::size_t i = 0U; i < kDrawCount; ++i) {
    CHECK(firstPass[i].target == first.target.value,
          "capture 0's draws land on capture 0's target");
    CHECK(secondPass[i].target == second.target.value,
          "capture 1's draws land on capture 1's target");
  }
  CHECK(firstPass[0].albedo == backend.fallbackTexture2D.value,
        "capture 0 draws the mesh showing capture 0 with the fallback");
  CHECK(firstPass[1].albedo == second.colorTexture.value,
        "capture 0 still samples capture 1");
  CHECK(firstPass[2].albedo == kOrdinaryDeviceTexture.value,
        "capture 0 samples an ordinary texture");
  CHECK(secondPass[0].albedo == first.colorTexture.value,
        "capture 1 still samples capture 0");
  CHECK(secondPass[1].albedo == backend.fallbackTexture2D.value,
        "capture 1 draws the mesh showing capture 1 with the fallback");
  CHECK(secondPass[2].albedo == kOrdinaryDeviceTexture.value,
        "capture 1 samples an ordinary texture");

  set_scene_capture_requests(nullptr, 0U);
}

/// EXPECTATION: a capture seeing a physically-based draw and a Toon draw
/// issues each with its own material's program, and the transparent half
/// binds per run as well.
void test_capture_shades_each_material_with_its_program() noexcept {
  reset_fake_device();
  BackendState &backend = backend_state();
  constexpr DeviceProgramHandle kPbr{1U};
  constexpr DeviceProgramHandle kToon{22U};
  ForwardPrograms programs{};
  programs.program = kPbr;
  programs.shadingPrograms[shading_program_id(ShadingModel::Pbr)] = kPbr;
  programs.shadingPrograms[shading_program_id(ShadingModel::Toon)] = kToon;
  backend.fallbackTexture2D = DeviceTextureHandle{9000U};
  g_mesh = GpuMesh{};
  g_mesh.geometry = DeviceGeometryHandle{1U};
  g_mesh.vertexCount = 3U;
  g_mesh.indexCount = 3U;

  SceneCaptureRequest request{};
  request.width = 64U;
  request.height = 64U;
  request.camera.position = engine::math::Vec3(0.0F, 0.0F, 5.0F);
  request.camera.target = engine::math::Vec3(0.0F, 0.0F, 0.0F);
  set_scene_capture_requests(&request, 1U);

  // Sorted as render prep leaves them: opaque Pbr, opaque Toon, then a
  // transparent Toon draw.
  const ShadingModel models[kDrawCount] = {
      ShadingModel::Pbr, ShadingModel::Toon, ShadingModel::Toon};
  for (std::size_t i = 0U; i < kDrawCount; ++i) {
    g_draws[i] = DrawCommand{};
    g_draws[i].mesh = MeshHandle{1U};
    g_draws[i].material.shadingModel = models[i];
    g_draws[i].material.opacity = (i < 2U) ? 1.0F : 0.5F;
    g_draws[i].sortKey.value = draw_key_shading_model_bits(models[i]) |
                               ((i < 2U) ? 0ULL : kDrawKeyTransparentBit);
  }

  SceneLightData lights{};
  FrameFlushContext ctx = make_context(lights);
  ctx.opaqueCount = 2U;
  flush_scene_captures(ctx, programs);
  g_drawCount = 0U;
  flush_scene_captures(ctx, programs);

  CHECK(g_drawCount == kDrawCount, "the capture draws every mesh");
  if (g_drawCount == kDrawCount) {
    CHECK(g_drawLog[0].program == kPbr.value,
          "the physically-based draw is issued with the PBR program");
    CHECK(g_drawLog[1].program == kToon.value,
          "the opaque Toon draw is issued with the Toon program");
    CHECK(g_drawLog[2].program == kToon.value,
          "the transparent Toon draw is issued with the Toon program");
  }
  set_scene_capture_requests(nullptr, 0U);
}

/// Whether the point light at `x` was among the draw's uploaded lights.
bool draw_lit_by(const DrawLights &lights, float x) noexcept {
  for (std::int32_t i = 0; i < lights.count; ++i) {
    if (lights.positions[static_cast<std::size_t>(i) * 4U] == x) {
      return true;
    }
  }
  return false;
}

/// EXPECTATION: with twelve point lights, ten clustered at the origin and
/// two beside a draw a hundred units away, that far draw is lit by its
/// two, and the near draw by eight of the cluster. The camera's nearest
/// eight are all in the cluster, so a per-camera choice leaves the far
/// draw unlit by the lamps beside it.
void test_capture_lights_each_draw_by_its_bounds() noexcept {
  reset_fake_device();
  BackendState &backend = backend_state();
  constexpr DeviceProgramHandle kPbr{1U};
  ForwardPrograms programs{};
  programs.program = kPbr;
  programs.shadingPrograms[shading_program_id(ShadingModel::Pbr)] = kPbr;
  programs.pointLightPosRadiusParam = kPointPosRadiusParam;
  programs.pointLightCountLocation = kPointCountParam;
  backend.fallbackTexture2D = DeviceTextureHandle{9000U};
  g_mesh = GpuMesh{};
  g_mesh.geometry = DeviceGeometryHandle{1U};
  g_mesh.vertexCount = 3U;
  g_mesh.indexCount = 3U;
  g_mesh.boundsHalfExtents = engine::math::Vec3(0.5F, 0.5F, 0.5F);

  SceneCaptureRequest request{};
  request.width = 64U;
  request.height = 64U;
  request.camera.position = engine::math::Vec3(0.0F, 0.0F, 5.0F);
  request.camera.target = engine::math::Vec3(0.0F, 0.0F, 0.0F);
  set_scene_capture_requests(&request, 1U);

  for (std::size_t i = 0U; i < kDrawCount; ++i) {
    g_draws[i] = DrawCommand{};
    g_draws[i].mesh = MeshHandle{1U};
    g_draws[i].material.opacity = 1.0F;
  }
  g_draws[1].modelMatrix.columns[3] =
      engine::math::Vec4(100.0F, 0.0F, 0.0F, 1.0F);
  g_draws[2].modelMatrix.columns[3] =
      engine::math::Vec4(-100.0F, 0.0F, 0.0F, 1.0F);

  SceneLightData lights{};
  lights.pointLightCount = 12U;
  for (std::size_t i = 0U; i < 10U; ++i) {
    lights.pointLights[i].position =
        engine::math::Vec3(0.1F * static_cast<float>(i), 0.0F, 1.0F);
    lights.pointLights[i].radius = 3.0F;
    lights.pointLights[i].intensity = 1.0F;
  }
  lights.pointLights[10].position = engine::math::Vec3(101.0F, 0.0F, 0.0F);
  lights.pointLights[10].radius = 3.0F;
  lights.pointLights[11].position = engine::math::Vec3(99.0F, 1.0F, 0.0F);
  lights.pointLights[11].radius = 3.0F;

  FrameFlushContext ctx = make_context(lights);
  flush_scene_captures(ctx, programs);
  g_drawCount = 0U;
  flush_scene_captures(ctx, programs);

  CHECK(g_drawCount == kDrawCount, "the capture draws every mesh");
  if (g_drawCount == kDrawCount) {
    CHECK(g_drawLights[0].count == 8,
          "the draw inside the cluster takes eight of its lights");
    CHECK((g_drawLights[1].count == 2) &&
              draw_lit_by(g_drawLights[1], 101.0F) &&
              draw_lit_by(g_drawLights[1], 99.0F),
          "the far draw is lit by the two lights beside it");
    CHECK(g_drawLights[2].count == 0, "a draw no light reaches is lit by none");
  }
  set_scene_capture_requests(nullptr, 0U);
}

} // namespace

int main() {
  test_capture_never_samples_its_own_target();
  test_capture_shades_each_material_with_its_program();
  test_capture_lights_each_draw_by_its_bounds();
  if (g_failures != 0) {
    std::fprintf(stderr, "%d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("scene capture flush checks passed\n");
  return 0;
}
