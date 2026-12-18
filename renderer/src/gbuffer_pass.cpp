// Implements the G-buffer pass's flush declared in gbuffer_pass.h: the
// deferred path's opaque, physically based batches drawn into the
// G-buffer's targets, a batch at a time, instanced where the batch allows
// it and posed through the skinned program where a command carries a
// palette. The static and the skinned program read the same parameters
// (GBufferProgram), so one set of uploads serves both.

#include "gbuffer_pass.h"
#include "instance_set_pass.h"
#include "instance_set_reveal.h"

#include "pass_target.h"
#include "target_formats.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "command_buffer_math.h"
#include "mesh_draw.h"

#include "engine/math/mat4.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/texture_loader.h"

#include <cstddef>
#include <cstdint>

namespace engine::renderer {

namespace {

/// The G-buffer starts from zero in every channel and the far plane; the
/// lighting reads them all.
constexpr PassAttachments kGBufferClear{.colorLoad = LoadOp::Clear,
                                        .depthLoad = LoadOp::Clear,
                                        .formats = &kGBufferFormats};

/// What every draw of one G-buffer pass reads, and the textures it last
/// bound, so a run of draws sharing a texture binds it once.
struct GBufferDraw final {
  FrameFlushContext &ctx;
  GBufferPassResources &pass;
  DeviceTextureHandle boundAlbedo{};
  DeviceTextureHandle boundMaterial[4] = {};
};

/// Draws `command`'s section of `mesh` once, and counts it.
void draw_mesh(const RenderDevice *dev, const GpuMesh &mesh,
               const DrawCommand &command, RendererFrameStats &stats) noexcept {
  ++stats.drawCalls;
  stats.triangleCount += draw_mesh_section(dev, mesh, command.section);
}

/// Uploads what every draw of the view shares to the bound `program`: the
/// camera, the time, and the albedo sampler's unit.
void upload_view(const FrameFlushContext &ctx,
                 const GBufferProgram &program) noexcept {
  const RenderDevice *dev = ctx.dev;
  if (program.view.valid()) {
    dev->set_param_mat4(program.view, &ctx.viewMat.columns[0].x);
  }
  if (program.projection.valid()) {
    dev->set_param_mat4(program.projection, &ctx.projMat.columns[0].x);
  }
  if (program.time.valid()) {
    dev->set_param_f32(program.time, ctx.timeSeconds);
  }
  if (program.albedoTexture.valid()) {
    dev->set_param_i32(program.albedoTexture, 0);
  }
}

/// Binds `command`'s albedo texture on unit 0, or the fallback, which
/// WebGL needs rather than nothing: it rejects draws whose declared
/// samplers still reference the pass's render target.
void bind_albedo(GBufferDraw &draw, const GBufferProgram &program,
                 const DrawCommand &command) noexcept {
  const RenderDevice *dev = draw.ctx.dev;
  const DeviceTextureHandle albedoTex =
      texture_device_handle(command.material.albedoTexture);
  const bool hasAlbedoTex =
      (command.material.albedoTexture != kInvalidTextureHandle) &&
      (albedoTex != kInvalidDeviceTexture);
  if (program.hasAlbedoTexture.valid()) {
    dev->set_param_i32(program.hasAlbedoTexture, hasAlbedoTex ? 1 : 0);
  }
  const DeviceTextureHandle wanted =
      hasAlbedoTex ? albedoTex : draw.ctx.backend.fallbackTexture2D;
  if (wanted != draw.boundAlbedo) {
    dev->bind_texture_slot(0U, wanted);
    draw.boundAlbedo = wanted;
  }
}

/// Uploads `command`'s foliage wind.
void upload_foliage(const RenderDevice *dev, const GBufferProgram &program,
                    const DrawCommand &command) noexcept {
  if (program.foliageWindStrength.valid()) {
    dev->set_param_f32(program.foliageWindStrength,
                       command.foliageWindStrength);
  }
  if (program.foliageWindFrequency.valid()) {
    dev->set_param_f32(program.foliageWindFrequency,
                       command.foliageWindFrequency);
  }
  if (program.foliagePhase.valid()) {
    dev->set_param_f32(program.foliagePhase, command.foliageWindPhase);
  }
}

/// Uploads `command`'s material, its textures and its foliage wind to the
/// bound `program`.
void upload_material(GBufferDraw &draw, const GBufferProgram &program,
                     const DrawCommand &command) noexcept {
  const RenderDevice *dev = draw.ctx.dev;
  const Material &material = command.material;
  if (program.albedo.valid()) {
    dev->set_param_vec3(program.albedo, &material.albedo.x);
  }
  if (program.metallic.valid()) {
    dev->set_param_f32(program.metallic, material.metallic);
  }
  if (program.roughness.valid()) {
    dev->set_param_f32(program.roughness, material.roughness);
  }
  if (program.ambientOcclusion.valid()) {
    dev->set_param_f32(program.ambientOcclusion, 1.0F);
  }
  if (program.emissive.valid()) {
    dev->set_param_vec3(program.emissive, &material.emissive.x);
  }
  // Batches share one draw's layers and flags: commands that differ in
  // them never instance together (draw_commands_instance_compatible).
  const float layers[4] = {static_cast<float>(command.layers & 0xFFFFU),
                           static_cast<float>(command.layers >> 16U), 0.0F,
                           0.0F};
  dev->set_param_vec4(program.renderLayers, layers);
  dev->set_param_f32(program.surfaceFlags,
                     command.receiveShadows ? 1.0F : 0.0F);
  bind_albedo(draw, program, command);
  upload_material_texture_slots(program.material, dev, material,
                                draw.ctx.backend.fallbackTexture2D,
                                draw.boundMaterial);
  upload_foliage(dev, program, command);
}

/// Uploads one draw's model and normal matrices to the bound `program`.
void upload_model(const RenderDevice *dev, const GBufferProgram &program,
                  const math::Mat4 &model, const float *normalMatrix) noexcept {
  if (program.model.valid()) {
    dev->set_param_mat4(program.model, &model.columns[0].x);
  }
  if (program.normalMatrix.valid()) {
    dev->set_param_mat3(program.normalMatrix, normalMatrix);
  }
}

/// Draws all of `batch` in one instanced draw, through the shader's
/// runtime toggle (GL) or the INSTANCED sibling program (bgfx, whose ports
/// carry no toggle); false, drawing nothing, when neither is there or the
/// batch cannot be instanced, so the caller draws it a command at a time.
bool draw_batch_instanced(GBufferDraw &draw, const StaticMeshBatch &batch,
                          const GpuMesh &mesh) noexcept {
  const GBufferPassResources &pass = draw.pass;
  const RenderDevice *dev = draw.ctx.dev;
  const bool viaProgram = !pass.base.useInstancing.valid() &&
                          (pass.instancedProgram != kInvalidDeviceProgram);
  if ((batch.count <= 1U) || mesh.hasSkin || (mesh.indexCount == 0U) ||
      !(pass.base.useInstancing.valid() || viaProgram) ||
      !upload_instance_matrices(draw.ctx.backend, dev, mesh,
                                draw.ctx.commandBufferView, batch)) {
    return false;
  }
  if (viaProgram) {
    dev->bind_program(pass.instancedProgram);
  } else {
    dev->set_param_i32(pass.base.useInstancing, 1);
  }
  RendererFrameStats &stats = draw.ctx.frameStats;
  ++stats.drawCalls;
  stats.triangleCount += draw_mesh_section_instanced(
      dev, mesh, draw.ctx.commandBufferView.data[batch.first].section,
      batch.count);
  if (viaProgram) {
    dev->bind_program(pass.base.program);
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
  GBufferPassResources &pass = draw.pass;
  const RenderDevice *dev = draw.ctx.dev;
  if (!mesh.hasSkin || (command.skinPalette == kInvalidSkinPalette) ||
      !pass.skinnedAvailable) {
    return false;
  }
  const GBufferProgram &skinned = pass.skinned;
  dev->bind_program(skinned.program);
  if (!upload_bone_palette(dev, command.skinPalette, skinned.bones,
                           &pass.lastBonePalette)) {
    dev->bind_program(pass.base.program);
    return false;
  }
  upload_view(draw.ctx, skinned);
  if (skinned.useInstancing.valid()) {
    dev->set_param_i32(skinned.useInstancing, 0);
  }
  upload_model(dev, skinned, model, normalMatrix);
  upload_material(draw, skinned, command);
  draw_mesh(dev, mesh, command, draw.ctx.frameStats);
  dev->bind_program(pass.base.program);
  return true;
}

/// Draws one command of a batch with its own model matrix.
void draw_gbuffer_command(GBufferDraw &draw, const DrawCommand &command,
                          const GpuMesh &mesh) noexcept {
  const RenderDevice *dev = draw.ctx.dev;
  const math::Mat4 model = compute_model_matrix(command);
  float normalMatrix[9] = {};
  extract_normal_matrix(model, normalMatrix);
  if (draw_skinned(draw, command, mesh, model, normalMatrix)) {
    return;
  }
  upload_foliage(dev, draw.pass.base, command);
  upload_model(dev, draw.pass.base, model, normalMatrix);
  draw_mesh(dev, mesh, command, draw.ctx.frameStats);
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
  upload_material(draw, draw.pass.base, command);
  // Parameter tokens are global-registry indices, so this reaches the
  // instanced and skinned programs too.
  upload_mesh_streams(ctx.dev, draw.pass.base.streams, *mesh);
  if (draw_batch_instanced(draw, batch, *mesh)) {
    return;
  }
  if (draw.pass.base.useInstancing.valid()) {
    ctx.dev->set_param_i32(draw.pass.base.useInstancing, 0);
  }
  for (std::uint32_t local = 0U; local < batch.count; ++local) {
    draw_gbuffer_command(
        draw,
        ctx.commandBufferView
            .data[static_cast<std::size_t>(batch.first) + local],
        *mesh);
  }
}

/// Draws the view's instance sets the set pass culled, each with one
/// indirect draw through the instance-list program, which fetches each
/// instance through the camera's list: the first phase's, or with
/// `revealed` the second phase's (instance_set_reveal.h). A set the pass
/// did not cull is not drawn.
void draw_instance_sets(GBufferDraw &draw, const InstanceSetResources &sets,
                        bool revealed) noexcept {
  const FrameFlushContext &ctx = draw.ctx;
  const InstanceSetList *list = ctx.viewDesc->instanceSets;
  const RenderDevice *dev = ctx.dev;
  if ((draw.pass.listProgram == kInvalidDeviceProgram) ||
      (sets.storage == nullptr) || !instance_set_list_draws(list)) {
    return;
  }
  const InstanceSetStorage &storage = *sets.storage;
  for (std::size_t i = 0U; (i < storage.viewCount) && (i < list->count); ++i) {
    const InstanceCullDraw &culled =
        revealed ? storage.revealDraws[i] : storage.viewDraws[i];
    const InstanceSetDraw &set = list->sets[i];
    const GpuMesh *mesh = lookup_gpu_mesh(ctx.registry, set.mesh);
    if ((culled.instanceCount == 0U) || (mesh == nullptr)) {
      continue;
    }
    DrawCommand command{};
    command.mesh = set.mesh;
    command.material = set.material;
    command.layers = set.layers;
    command.receiveShadows = set.receiveShadows;
    upload_material(draw, draw.pass.base, command);
    upload_mesh_streams(dev, draw.pass.base.streams, *mesh);
    dev->bind_program(draw.pass.listProgram);
    draw_listed_instances(dev, mesh->geometry, culled, draw.pass.listParam);
    dev->bind_program(draw.pass.base.program);
    ++draw.ctx.frameStats.drawCalls;
    ++(revealed ? draw.ctx.frameStats.instanceSetRevealDraws
                : draw.ctx.frameStats.instanceSetDraws);
  }
}

} // namespace

/// Binds the G-buffer with `ops` and the base program with the view's
/// parameters, for draws into it.
void begin_gbuffer_draws(FrameFlushContext &ctx, GBufferPassResources &pass,
                         const PassAttachments &ops) noexcept {
  bind_pass_target(
      ctx.dev, pass_resource_target(ctx.passRes.gbufferAlbedo),
      {0, 0, ctx.drawableWidth, ctx.drawableHeight}, ops,
      RenderState{DepthTest::Less, true, BlendMode::Disabled, CullMode::Back});
  ctx.dev->bind_program(pass.base.program);
  upload_view(ctx, pass.base);
}

void flush_gbuffer_pass(FrameFlushContext &ctx, GBufferPassResources &pass,
                        const InstanceSetResources *sets) noexcept {
  const RenderDevice *dev = ctx.dev;
  gpu_profiler_begin_pass(GpuPassId::GBuffer);
  // Palette contents are the frame's, so this view's pass uploads afresh.
  pass.lastBonePalette = 0xFFFFFFFFU;
  begin_gbuffer_draws(ctx, pass, kGBufferClear);
  GBufferDraw draw{ctx, pass};
  for (std::size_t i = 0U; i < ctx.opaqueBatchCount; ++i) {
    draw_gbuffer_batch(draw, ctx.backend.staticMeshBatches[i]);
  }
  if ((sets != nullptr) && (ctx.viewDesc != nullptr)) {
    draw_instance_sets(draw, *sets, false);
    // The second phase reads the depth drawn so far, outside the target,
    // then draws what it reveals into the G-buffer as it stands.
    if (reveal_instance_sets(ctx)) {
      begin_gbuffer_draws(ctx, pass, with_formats(kDrawOver, kGBufferFormats));
      GBufferDraw revealed{ctx, pass};
      draw_instance_sets(revealed, *sets, true);
    }
  }
  dev->bind_program(kInvalidDeviceProgram);
  gpu_profiler_end_pass(GpuPassId::GBuffer);
}

} // namespace engine::renderer
