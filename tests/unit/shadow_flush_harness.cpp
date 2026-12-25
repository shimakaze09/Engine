// Implements the shadow-flush suites' harness (shadow_flush_harness.h):
// the recording fake device, the backend and casters every case starts
// from, and the link seams the shadow flush reaches in place of the
// profiler, the mesh registry, skinning and texture loading.

#include "shadow_flush_harness.h"

#include "../fake_render_device.h"

#include "engine/core/cvar.h"
#include "engine/math/quat.h"
#include "engine/math/transform.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/pass_resources.h"

namespace engine::renderer {

FakeDeviceLog g_log{};
GpuMesh g_mesh{};
int g_failures = 0;

namespace {

void fake_bind_render_target(RenderTargetHandle target) noexcept {
  if (g_log.bindCount < FakeDeviceLog::kMaxBinds) {
    g_log.boundTargets[g_log.bindCount] = target.value;
  }
  ++g_log.bindCount;
  g_log.currentTarget = target.value;
}
void fake_set_viewport(std::int32_t x, std::int32_t y, std::int32_t w,
                       std::int32_t h) noexcept {
  if ((g_log.currentTarget != 0U) &&
      (g_log.viewportCount < FakeDeviceLog::kMaxBinds)) {
    g_log.viewports[g_log.viewportCount] =
        FakeDeviceLog::Viewport{g_log.currentTarget, x, y, w, h};
    ++g_log.viewportCount;
  }
}
void fake_clear(ClearFlags, float, float, float, float) noexcept {
  if (g_log.currentTarget != 0U) {
    ++g_log.clearsOnTargets;
  }
}

void fake_draw(DeviceGeometryHandle, PrimitiveTopology, std::int32_t,
               std::int32_t) noexcept {
  if (g_dropDraws) {
    ++g_droppedOperations;
  }
  if (g_log.currentTarget != 0U) {
    if (g_log.drawsOnTargets < FakeDeviceLog::kMaxDraws) {
      g_log.drawTargets[g_log.drawsOnTargets] = g_log.currentTarget;
      g_log.drawCulls[g_log.drawsOnTargets] = g_log.currentCull;
      g_log.drawPrograms[g_log.drawsOnTargets] = g_log.currentProgram;
      g_log.drawMasks[g_log.drawsOnTargets] = g_log.unit0Texture;
      g_log.drawCutoffs[g_log.drawsOnTargets] = g_log.cutoff;
      g_log.drawWinds[g_log.drawsOnTargets] = g_log.wind;
      g_log.drawPalettes[g_log.drawsOnTargets] = g_log.palette;
    }
    ++g_log.drawsOnTargets;
  } else {
    ++g_log.drawsOnBackBuffer;
  }
}
void fake_draw_indexed(DeviceGeometryHandle, std::int32_t,
                       std::int32_t) noexcept {
  fake_draw(DeviceGeometryHandle{}, PrimitiveTopology::Triangles, 0, 0);
}
void fake_bind_program(DeviceProgramHandle program) noexcept {
  g_log.currentProgram = program.value;
}
void fake_apply_render_state(const RenderState &state) noexcept {
  g_log.currentCull = state.cull;
}
void fake_bind_texture_slot(std::uint32_t slot,
                            DeviceTextureHandle texture) noexcept {
  if (slot == 0U) {
    g_log.unit0Texture = texture.value;
  }
}
void fake_set_param_f32(ShaderParam param, float value) noexcept {
  if (param == kCutoffParam) {
    g_log.cutoff = value;
  }
}
void fake_set_param_vec3(ShaderParam param, const float *value) noexcept {
  if (param == kWindParam) {
    g_log.wind = math::Vec3(value[0], value[1], value[2]);
  }
}

} // namespace

std::uint64_t g_droppedOperations = 0U;
bool g_dropDraws = false;
DeviceDebugStats fake_debug_stats() noexcept {
  DeviceDebugStats stats{};
  stats.droppedOperations = g_droppedOperations;
  return stats;
}
bool g_resetFrame = false;
bool fake_frame_applies_reset() noexcept { return g_resetFrame; }

void reset_fake_device() noexcept {
  g_log = FakeDeviceLog{};
  tests::reset_fake_device();
  RenderDevice &device = tests::fake_device();
  device.bind_render_target = &fake_bind_render_target;
  device.clear = &fake_clear;
  device.draw = &fake_draw;
  device.draw_indexed = &fake_draw_indexed;
  device.bind_program = &fake_bind_program;
  device.bind_texture_slot = &fake_bind_texture_slot;
  device.set_param_f32 = &fake_set_param_f32;
  device.set_param_i32 = &tests::fake::set_param_i32;
  device.set_param_vec2 = &tests::fake::set_param_vec2;
  device.set_param_mat4 = &tests::fake::set_param_mat4;
  device.set_param_vec3 = &fake_set_param_vec3;
  device.set_viewport = &fake_set_viewport;
  device.apply_render_state = &fake_apply_render_state;
}

// Link seams for the shadow flush TU: the profiler, the mesh registry
// lookup (every handle resolves to one mesh, unskinned until a case says
// otherwise) and the skinning helpers.
void gpu_profiler_begin_pass(GpuPassId) noexcept {}
void gpu_profiler_end_pass(GpuPassId) noexcept {}
bool g_meshResolves = true;
const GpuMesh *lookup_gpu_mesh(const GpuMeshRegistry *, MeshHandle) noexcept {
  return g_meshResolves ? &g_mesh : nullptr;
}
bool g_paletteUploads = false;
bool upload_bone_palette(const RenderDevice *, std::uint32_t paletteIndex,
                         ShaderParam, std::uint32_t *lastUploaded) noexcept {
  if (g_paletteUploads && (*lastUploaded != paletteIndex)) {
    *lastUploaded = paletteIndex;
    g_log.palette = paletteIndex;
  }
  return g_paletteUploads;
}
std::size_t skin_palette_count() noexcept { return 0U; }
/// Every live texture handle maps to a device texture 1000 above its id,
/// or to none while the textures are still loading.
bool g_texturesResolve = true;
DeviceTextureHandle texture_device_handle(TextureHandle handle) noexcept {
  return ((handle.id == 0U) || !g_texturesResolve)
             ? kInvalidDeviceTexture
             : DeviceTextureHandle{1000U + handle.id};
}

BackendState g_backend{};
ShadowPrograms g_shadow{};

void reset_backend() noexcept {
  g_backend = BackendState{};
  g_shadow = ShadowPrograms{};
  g_shadow.depth.available = true;
  g_shadow.point.available = true;
  g_backend.spotShadowState.initialized = true;
  g_backend.pointShadowState.initialized = true;
  g_shadow.depth.plain = fake_caster_program(1U);
  g_shadow.point.plain = fake_caster_program(2U);
  g_backend.spotShadowState.atlasTarget = RenderTargetHandle{kSpotAtlasTarget};
  g_backend.shadowState.atlases[0].target =
      RenderTargetHandle{kCascadeAtlasTarget};
  for (std::size_t s = 0U; s < kMaxPointShadowLights; ++s) {
    for (std::uint32_t face = 0U; face < 6U; ++face) {
      g_backend.pointShadowState.slots[s].faceTargets[face] =
          RenderTargetHandle{kPointTargetBase +
                             (static_cast<std::uint32_t>(s) * 6U) + face};
    }
  }
}

DrawCommand g_draws[2] = {};

FrameFlushContext make_context(const SceneLightData &lights) noexcept {
  return FrameFlushContext{.backend = g_backend,
                           .dev = render_device(),
                           .commandBufferView = {g_draws, 2U},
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
                           .opaqueCount = 2U,
                           .totalCount = 2U,
                           .opaqueBatchCount = 0U,
                           .gbufferDebugMode = 0};
}

bool bound(std::uint32_t target) noexcept {
  const std::size_t count = (g_log.bindCount < FakeDeviceLog::kMaxBinds)
                                ? g_log.bindCount
                                : FakeDeviceLog::kMaxBinds;
  for (std::size_t i = 0U; i < count; ++i) {
    if (g_log.boundTargets[i] == target) {
      return true;
    }
  }
  return false;
}

bool tile_rendered(std::uint32_t target, std::size_t index,
                   int tileResolution) noexcept {
  const ShadowAtlasTile tile = shadow_atlas_tile(index, tileResolution);
  for (std::size_t i = 0U; i < g_log.viewportCount; ++i) {
    const FakeDeviceLog::Viewport &viewport = g_log.viewports[i];
    if ((viewport.target == target) && (viewport.x == tile.x) &&
        (viewport.y == tile.y) && (viewport.w == tileResolution) &&
        (viewport.h == tileResolution)) {
      return true;
    }
  }
  return false;
}

ShadowCasterProgram fake_caster_program(std::uint32_t program) noexcept {
  ShadowCasterProgram caster{};
  caster.program = DeviceProgramHandle{program};
  caster.viewProjection = ShaderParam{41};
  caster.model = ShaderParam{42};
  caster.lightPosition = ShaderParam{43};
  caster.farPlane = ShaderParam{44};
  caster.wind = kWindParam;
  return caster;
}

ShadowCasterProgram fake_masked_program(std::uint32_t program) noexcept {
  ShadowCasterProgram masked = fake_caster_program(program);
  masked.opacityMask = ShaderParam{45};
  masked.alphaCutoff = kCutoffParam;
  masked.uvTiling = ShaderParam{46};
  masked.uvOffset = ShaderParam{47};
  return masked;
}

math::Mat4 at(const math::Vec3 &position) noexcept {
  return math::compose_trs(position, math::Quat(),
                           math::Vec3(1.0F, 1.0F, 1.0F));
}

void init_shadow_flush_harness() noexcept {
  core::cvar_register_bool("r_spot_shadows", true, "test");
  core::cvar_register_bool("r_point_shadows", true, "test");
  g_mesh.geometry = DeviceGeometryHandle{7U};
  g_mesh.vertexCount = 3U;
  g_mesh.indexCount = 3U;
  // A caster spanning the scene, so every pass's culling keeps it and the
  // cases see the passes they assert. A box of no size at the point light
  // itself would sit inside every face's near plane, where the GPU clips
  // it and the culling rightly drops it (#920).
  g_mesh.boundsHalfExtents = math::Vec3(1000.0F, 1000.0F, 1000.0F);
  g_draws[0].mesh = MeshHandle{1U};
  g_draws[1].mesh = MeshHandle{2U};
}

} // namespace engine::renderer
