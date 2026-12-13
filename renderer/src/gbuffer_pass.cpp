// Implements the G-buffer pass declared in command_buffer_flush_internal.h:
// the deferred path's opaque, physically based batches drawn into the
// G-buffer's targets, a batch at a time, instanced where the batch allows
// it and posed through the skinned program where a command carries a
// palette.

#include "pass_target.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "command_buffer_math.h"

#include "engine/math/mat4.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/texture_loader.h"

#include <cstddef>
#include <cstdint>

namespace engine::renderer {

namespace {

/// What every draw of one G-buffer pass reads, and the textures it last
/// bound, so a run of draws sharing a texture binds it once.
struct GBufferDraw final {
  FrameFlushContext &ctx;
  MaterialTextureUniformLocs materialLocs{};
  DeviceTextureHandle boundAlbedo{};
  DeviceTextureHandle boundMaterial[4] = {};
};

MaterialTextureUniformLocs
gbuffer_material_locs(const BackendState &backend) noexcept {
  return MaterialTextureUniformLocs{backend.gbufHasMetallicRoughnessTextureLoc,
                                    backend.gbufMetallicRoughnessTextureLoc,
                                    backend.gbufHasEmissiveTextureLoc,
                                    backend.gbufEmissiveTextureLoc,
                                    backend.gbufHasOcclusionTextureLoc,
                                    backend.gbufOcclusionTextureLoc,
                                    backend.gbufHasOpacityTextureLoc,
                                    backend.gbufOpacityTextureLoc,
                                    backend.gbufAlphaModeLoc,
                                    backend.gbufAlphaCutoffLoc,
                                    backend.gbufUvTilingLoc,
                                    backend.gbufUvOffsetLoc};
}

/// Draws `mesh` once, indexed when it has indices, and counts it.
void draw_mesh(const RenderDevice *dev, const GpuMesh &mesh,
               RendererFrameStats &stats) noexcept {
  ++stats.drawCalls;
  if (mesh.indexCount > 0U) {
    stats.triangleCount += (mesh.indexCount / 3U);
    dev->draw_indexed(mesh.geometry,
                      static_cast<std::int32_t>(mesh.indexCount));
    return;
  }
  stats.triangleCount += (mesh.vertexCount / 3U);
  dev->draw(mesh.geometry, PrimitiveTopology::Triangles, 0,
            static_cast<std::int32_t>(mesh.vertexCount));
}

/// Binds `command`'s albedo texture on unit 0, or the fallback, which
/// WebGL needs rather than nothing: it rejects draws whose declared
/// samplers still reference the pass's render target.
void bind_albedo(GBufferDraw &draw, const DrawCommand &command) noexcept {
  const BackendState &backend = draw.ctx.backend;
  const RenderDevice *dev = draw.ctx.dev;
  const DeviceTextureHandle albedoTex =
      texture_device_handle(command.material.albedoTexture);
  const bool hasAlbedoTex =
      (command.material.albedoTexture != kInvalidTextureHandle) &&
      (albedoTex != kInvalidDeviceTexture);
  if (backend.gbufHasAlbedoTextureLoc.valid()) {
    dev->set_param_i32(backend.gbufHasAlbedoTextureLoc, hasAlbedoTex ? 1 : 0);
  }
  const DeviceTextureHandle wanted =
      hasAlbedoTex ? albedoTex : backend.fallbackTexture2D;
  if (wanted != draw.boundAlbedo) {
    dev->bind_texture_slot(0U, wanted);
    draw.boundAlbedo = wanted;
  }
}

/// Uploads the values and textures every command of a batch shares, from
/// its first command.
void upload_batch_material(GBufferDraw &draw,
                           const DrawCommand &command) noexcept {
  const BackendState &backend = draw.ctx.backend;
  const RenderDevice *dev = draw.ctx.dev;
  const Material &material = command.material;
  if (backend.gbufAlbedoLoc.valid()) {
    dev->set_param_vec3(backend.gbufAlbedoLoc, &material.albedo.x);
  }
  if (backend.gbufMetallicLoc.valid()) {
    dev->set_param_f32(backend.gbufMetallicLoc, material.metallic);
  }
  if (backend.gbufRoughnessLoc.valid()) {
    dev->set_param_f32(backend.gbufRoughnessLoc, material.roughness);
  }
  if (backend.gbufAOLoc.valid()) {
    dev->set_param_f32(backend.gbufAOLoc, 1.0F);
  }
  if (backend.gbufEmissiveLoc.valid()) {
    dev->set_param_vec3(backend.gbufEmissiveLoc, &material.emissive.x);
  }
  bind_albedo(draw, command);
  upload_material_texture_slots(draw.materialLocs, dev, material,
                                backend.fallbackTexture2D, draw.boundMaterial);
  upload_gbuffer_foliage_uniforms(backend, dev, command);
}

/// Draws all of `batch` in one instanced draw, through the shader's
/// runtime toggle (GL) or the INSTANCED sibling program (bgfx, whose ports
/// carry no toggle); false, drawing nothing, when neither is there or the
/// batch cannot be instanced, so the caller draws it a command at a time.
bool draw_batch_instanced(GBufferDraw &draw, const StaticMeshBatch &batch,
                          const GpuMesh &mesh) noexcept {
  BackendState &backend = draw.ctx.backend;
  const RenderDevice *dev = draw.ctx.dev;
  const bool viaProgram =
      !backend.gbufUseInstancingLoc.valid() &&
      (backend.gbufferInstancedProgram != kInvalidDeviceProgram);
  if ((batch.count <= 1U) || mesh.hasSkin || (mesh.indexCount == 0U) ||
      !(backend.gbufUseInstancingLoc.valid() || viaProgram) ||
      !upload_instance_matrices(backend, dev, mesh, draw.ctx.commandBufferView,
                                batch)) {
    return false;
  }
  if (viaProgram) {
    dev->bind_program(backend.gbufferInstancedProgram);
  } else {
    dev->set_param_i32(backend.gbufUseInstancingLoc, 1);
  }
  RendererFrameStats &stats = draw.ctx.frameStats;
  ++stats.drawCalls;
  stats.triangleCount +=
      (mesh.indexCount / 3U) * static_cast<std::uint64_t>(batch.count);
  dev->draw_indexed_instanced(mesh.geometry,
                              static_cast<std::int32_t>(mesh.indexCount),
                              static_cast<std::int32_t>(batch.count));
  if (viaProgram) {
    dev->bind_program(backend.gbufferProgram);
  }
  return true;
}

/// Draws `command` posed through the skinned program; false, with the
/// static program bound again, when the program or its palette is not
/// there, so the caller draws it in bind pose. Param tokens resolve
/// against the bound program on both backends, so the skinned program is
/// bound before its palette uploads.
bool draw_skinned(GBufferDraw &draw, const DrawCommand &command,
                  const GpuMesh &mesh, const math::Mat4 &model,
                  const float *normalMatrix) noexcept {
  BackendState &backend = draw.ctx.backend;
  const RenderDevice *dev = draw.ctx.dev;
  if (!mesh.hasSkin || (command.skinPalette == kInvalidSkinPalette) ||
      (backend.gbufferSkinnedProgram == kInvalidDeviceProgram)) {
    return false;
  }
  dev->bind_program(backend.gbufferSkinnedProgram);
  if (!upload_bone_palette(dev, command.skinPalette,
                           backend.gbufSkinnedBonesParam,
                           &backend.lastGbufferBonePalette)) {
    dev->bind_program(backend.gbufferProgram);
    return false;
  }
  const FrameFlushContext &ctx = draw.ctx;
  upload_skinned_gbuffer_uniforms(backend, dev, ctx.viewMat, ctx.projMat,
                                  ctx.timeSeconds, command, model, normalMatrix,
                                  &draw.boundAlbedo, draw.boundMaterial);
  draw_mesh(dev, mesh, draw.ctx.frameStats);
  dev->bind_program(backend.gbufferProgram);
  return true;
}

/// Draws one command of a batch with its own model matrix.
void draw_gbuffer_command(GBufferDraw &draw, const DrawCommand &command,
                          const GpuMesh &mesh) noexcept {
  const BackendState &backend = draw.ctx.backend;
  const RenderDevice *dev = draw.ctx.dev;
  const math::Mat4 model = compute_model_matrix(command);
  float normalMatrix[9] = {};
  extract_normal_matrix(model, normalMatrix);
  if (draw_skinned(draw, command, mesh, model, normalMatrix)) {
    return;
  }
  upload_gbuffer_foliage_uniforms(backend, dev, command);
  if (backend.gbufModelLoc.valid()) {
    dev->set_param_mat4(backend.gbufModelLoc, &model.columns[0].x);
  }
  if (backend.gbufNormalMatrixLoc.valid()) {
    dev->set_param_mat3(backend.gbufNormalMatrixLoc, normalMatrix);
  }
  draw_mesh(dev, mesh, draw.ctx.frameStats);
}

/// Draws one batch. The G-buffer's three targets are fully assigned, so it
/// carries no channel saying which model lit a pixel and the deferred
/// lighting could only shade one; a batch of another shading model is
/// left out here and drawn forward over this pass's depth, which is what
/// keeps a toon character in the same frame as a physically lit
/// environment.
void draw_gbuffer_batch(GBufferDraw &draw,
                        const StaticMeshBatch &batch) noexcept {
  const FrameFlushContext &ctx = draw.ctx;
  const DrawCommand &command = ctx.commandBufferView.data[batch.first];
  if (draw_key_shading_model(command.sortKey) !=
      static_cast<std::uint8_t>(ShadingModel::Pbr)) {
    return;
  }
  const GpuMesh *mesh = lookup_gpu_mesh(ctx.registry, command.mesh);
  if ((mesh == nullptr) || (mesh->geometry == kInvalidDeviceGeometry) ||
      (mesh->vertexCount == 0U)) {
    return;
  }
  upload_batch_material(draw, command);
  if (draw_batch_instanced(draw, batch, *mesh)) {
    return;
  }
  if (ctx.backend.gbufUseInstancingLoc.valid()) {
    ctx.dev->set_param_i32(ctx.backend.gbufUseInstancingLoc, 0);
  }
  for (std::uint32_t local = 0U; local < batch.count; ++local) {
    draw_gbuffer_command(
        draw,
        ctx.commandBufferView
            .data[static_cast<std::size_t>(batch.first) + local],
        *mesh);
  }
}

} // namespace

void flush_gbuffer_pass(FrameFlushContext &ctx) noexcept {
  BackendState &backend = ctx.backend;
  const RenderDevice *dev = ctx.dev;
  gpu_profiler_begin_pass(GpuPassId::GBuffer);
  bind_pass_target(
      dev, pass_resource_target(ctx.passRes.gbufferAlbedo),
      {0, 0, ctx.drawableWidth, ctx.drawableHeight},
      RenderState{DepthTest::Less, true, BlendMode::Disabled, CullMode::Back});
  dev->clear(ClearFlags::ColorDepth, 0.0F, 0.0F, 0.0F, 0.0F);
  dev->bind_program(backend.gbufferProgram);
  if (backend.gbufViewLoc.valid()) {
    dev->set_param_mat4(backend.gbufViewLoc, &ctx.viewMat.columns[0].x);
  }
  if (backend.gbufProjectionLoc.valid()) {
    dev->set_param_mat4(backend.gbufProjectionLoc, &ctx.projMat.columns[0].x);
  }
  if (backend.gbufTimeLoc.valid()) {
    dev->set_param_f32(backend.gbufTimeLoc, ctx.timeSeconds);
  }
  if (backend.gbufAlbedoTextureLoc.valid()) {
    dev->set_param_i32(backend.gbufAlbedoTextureLoc, 0);
  }
  GBufferDraw draw{ctx, gbuffer_material_locs(backend)};
  for (std::size_t i = 0U; i < ctx.opaqueBatchCount; ++i) {
    draw_gbuffer_batch(draw, backend.staticMeshBatches[i]);
  }
  dev->bind_program(kInvalidDeviceProgram);
  gpu_profiler_end_pass(GpuPassId::GBuffer);
}

} // namespace engine::renderer
