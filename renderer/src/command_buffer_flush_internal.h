// Declares the frame-flush pass surface: the per-frame context threaded
// through the pass TUs and the shared uniform-upload helpers every geometry
// pass binds.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "command_buffer_context.h"
#include "engine/math/frustum.h"
#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/math/vec4.h"
#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/render_settings.h"
#include "engine/renderer/renderer_frame_stats.h"
#include "engine/renderer/scene_lights.h"
#include "engine/renderer/view_post.h"
#include "program_parameter_upload.h"
#include "velocity_pass_state.h"

namespace engine::renderer {

// Scene clear color shared by the forward path and scene captures.
constexpr float kClearRed = 0.18F;
constexpr float kClearGreen = 0.28F;
constexpr float kClearBlue = 0.60F;

// Shared texture unit map: the whole forward/deferred set fits
// in 16 sampler registers (DXBC's hard cap, also WebGL2's floor).
// Units 0-4 are per-pass (forward material maps / deferred G-buffer +
// tile), 5 the deferred SSAO input, then the shared tail below. The
// cascade and spot shadow sets each collapse into one depth atlas, so
// four maps cost one register.
constexpr int kDeferredLightDataUnit = 6;
constexpr int kShadowCascadeAtlasUnit = 7;
constexpr int kSpotShadowAtlasUnit = 8;
constexpr int kPointShadowUnitBase = 9; // 9-12: four cube slots
constexpr int kIblIrradianceUnit = 13;
constexpr int kIblPrefilteredUnit = 14;
constexpr int kIblBrdfLutUnit = 15;

/// The image-based light one view's geometry samples, and the prefilter
/// chain length its roughness lookup spans; unavailable means the constant
/// ambient fallback.
struct IblSelection final {
  DeviceTextureHandle prefiltered{};
  DeviceTextureHandle irradiance{};
  int prefilteredMipLevels = 0;
  bool available = false;
  // The probe lighting the view, for the shaders' box projection and
  // scale: probeBoxMin.w is 1 when reflections are box-projected and
  // probeBoxMax.w is the intensity. The sky leaves projection off at
  // intensity 1.
  math::Vec4 probeBoxMin = math::Vec4(0.0F, 0.0F, 0.0F, 0.0F);
  math::Vec4 probeBoxMax = math::Vec4(0.0F, 0.0F, 0.0F, 1.0F);
  math::Vec4 probeCenter = math::Vec4(0.0F, 0.0F, 0.0F, 0.0F);
};

struct RenderViewDesc;

/// Everything flush_renderer computes once per frame and the pass functions
/// share: targets, camera matrices, partition counts, feature toggles, and
/// the accumulated frame stats. Shadow toggles are written by
/// flush_shadow_passes and read by the lighting binds downstream.
struct FrameFlushContext final {
  BackendState &backend;
  const RenderDevice *dev;
  CommandBufferView commandBufferView;
  const GpuMeshRegistry *registry;
  const SceneLightData &lights;
  float timeSeconds;
  const PassResources &passRes;
  int drawableWidth;
  int drawableHeight;
  DistanceFogSettings fogSettings;
  HeightFogSettings heightFogSettings;
  DeviceTextureHandle envSkyboxTexture;
  IblSelection ibl;
  math::Mat4 viewMat;
  math::Mat4 projMat;
  math::Mat4 viewProjection;
  float nearP;
  float farP;
  std::size_t opaqueCount;
  std::size_t totalCount;
  std::size_t opaqueBatchCount;
  int gbufferDebugMode;
  // Full-size back buffer dims: scene passes render at drawableWidth/
  // Height (already render-scale-scaled), the final present upsamples.
  int backbufferWidth = 0;
  int backbufferHeight = 0;
  bool shadowEnabled = false;
  bool doSpotShadows = false;
  bool doPointShadows = false;
  RendererFrameStats frameStats{};
  // Camera-culled commands the shadow and capture passes still draw,
  // sorted like the main list (opaque first) and tagged by passMask.
  CommandBufferView auxiliaryView{};
  std::size_t auxiliaryOpaqueCount = 0U;
  // Whether this view clears and presents the back buffer (the Game view).
  bool ownsBackBuffer = true;
  // Whether the frame drew the deferred path, whose opaque depth is the
  // G-buffer's.
  bool deferred = false;
  // Whether the deferred path carried its opaque depth into the scene
  // target this frame (for the sky, forward runs or transparents), which
  // then holds every surface's depth; otherwise the scene depth is stale
  // and only the G-buffer's is current. A forward frame always draws
  // into the scene depth.
  bool sceneDepthSeeded = false;
  // The view-projection without this frame's sub-pixel jitter (equal to
  // viewProjection while temporal AA is off).
  math::Mat4 unjitteredViewProjection{};
  // What the post chain reads in place of sceneColor: the temporal
  // resolve, depth of field and motion blur, each while it runs; invalid
  // reads sceneColor (post_chain_input).
  DeviceTextureHandle postInput{};
  // Whether temporal AA resolved this frame, which anti-aliased it, so
  // FXAA over it would only soften it.
  bool temporallyResolved = false;
  // The ambient occlusion the deferred lighting reads
  // (FrameResource::AmbientOcclusion): the SSAO pass's blurred result
  // while it ran this frame, else invalid.
  DeviceTextureHandle ambientOcclusion{};
  // The bloom the tonemap composites (FrameResource::Bloom): the top of
  // the bloom pass's chain while it ran this frame, else invalid.
  DeviceTextureHandle bloom{};
  // The adapted exposure the tonemap applies (FrameResource::Exposure):
  // the auto exposure pass's 1x1 result while it adapted this frame, else
  // invalid for the manual exposure.
  DeviceTextureHandle exposure{};
  // The view being flushed: its particles, overlays and post settings.
  const RenderViewDesc *viewDesc = nullptr;
  // The state the running pass owns (frame_pass_state), and its state for
  // this view, while a pass set runs it; null for a pass that keeps none.
  void *passState = nullptr;
  void *passViewState = nullptr;
  // What the passes that run after the running one read this frame, so a
  // producer draws only what something will read.
  FrameResourceSet readLater = 0U;
  // The view's motion: the velocity target, when a pass reads it, and the
  // camera's reprojection (FrameResource::Velocity).
  ViewMotion motion{};
};

/// The scene depth that holds every surface the frame drew: the scene
/// target's, unless the deferred path left it stale (sceneDepthSeeded
/// false), when only its G-buffer's is current.
inline PassResourceId
current_scene_depth(const FrameFlushContext &ctx) noexcept {
  return (ctx.deferred && !ctx.sceneDepthSeeded) ? ctx.passRes.gbufferDepth
                                                 : ctx.passRes.sceneDepth;
}

/// Binds the window's back buffer at its full size and clears it.
void clear_back_buffer(const RenderDevice *dev) noexcept;

/// Whether a caster's world box (its mesh's bounds under its model
/// matrix, widened for foliage sway) can reach a shadow map whose casters
/// cull by `frustum`. Conservative: false only when the box lies wholly
/// outside one plane, so culling never takes a shadow away.
bool shadow_caster_reaches(const math::Frustum &frustum, const GpuMesh &mesh,
                           const DrawCommand &command) noexcept;

/// The frustum a spot map or a point face culls its casters by: its
/// view-projection's. Planes are unit-length from any invertible matrix;
/// when one is not (a light with no direction), no plane excludes anything
/// and the pass draws every caster, as it would with no culling.
math::Frustum shadow_caster_frustum(const math::Mat4 &viewProjection) noexcept;

/// The frustum a directional cascade culls its casters by: `lightVP`'s,
/// with the near plane made inert, since a caster between the light and
/// the cascade still shadows it. Spot maps and point faces cull by their
/// whole frustum.
math::Frustum cascade_caster_frustum(const math::Mat4 &lightVP) noexcept;

/// Visits every opaque shadow caster of the frame: the camera-visible
/// opaque range, then the auxiliary opaque commands flagged as casters.
template <typename Fn>
void for_each_shadow_caster(const FrameFlushContext &ctx, Fn &&fn) noexcept {
  if (ctx.commandBufferView.data != nullptr) {
    for (std::size_t i = 0U; i < ctx.opaqueCount; ++i) {
      fn(ctx.commandBufferView.data[i]);
    }
  }
  if (ctx.auxiliaryView.data != nullptr) {
    for (std::size_t i = 0U; i < ctx.auxiliaryOpaqueCount; ++i) {
      const DrawCommand &command = ctx.auxiliaryView.data[i];
      if ((command.passMask & kPassShadowCaster) != 0U) {
        fn(command);
      }
    }
  }
}

/// What an offscreen scene render draws: the frame's draw lists and the
/// lighting they are shaded with. Scene captures and reflection-probe
/// faces both render through draw_offscreen_scene.
struct OffscreenSceneInputs final {
  BackendState *backend = nullptr;
  const RenderDevice *dev = nullptr;
  const GpuMeshRegistry *registry = nullptr;
  CommandBufferView mainView{};
  std::size_t mainOpaqueCount = 0U;
  std::size_t mainTotalCount = 0U;
  CommandBufferView auxiliaryView{};
  std::size_t auxiliaryOpaqueCount = 0U;
  const SceneLightData *lights = nullptr;
  float timeSeconds = 0.0F;
  DistanceFogSettings fogSettings{};
  HeightFogSettings heightFogSettings{};
  RendererFrameStats *frameStats = nullptr;
};

/// One offscreen camera: its matrices and position, which auxiliary draws
/// it takes (the main list is always drawn), the colour texture it renders
/// into, which no draw may sample, and the face culling its target's
/// orientation calls for.
struct OffscreenCamera final {
  math::Mat4 view{};
  math::Mat4 projection{};
  math::Vec3 position{};
  std::uint16_t auxiliaryMask = 0U;
  DeviceTextureHandle renderTarget{};
  CullMode cull = CullMode::Back;
};

/// The offscreen inputs `ctx` carries for this frame.
OffscreenSceneInputs offscreen_scene_inputs(FrameFlushContext &ctx) noexcept;

/// Forward-draws the opaque then the transparent commands for `camera` into
/// the bound target with the PBR program, lit by the scene lights and `ibl`,
/// without shadows. Leaves the program and texture unit 0 unbound.
void draw_offscreen_scene(const OffscreenSceneInputs &inputs,
                          const OffscreenCamera &camera,
                          const IblSelection &ibl) noexcept;

/// Cascade, spot, and point shadow-map passes; writes the shadow feature
/// toggles into the context.
void flush_shadow_passes(FrameFlushContext &ctx) noexcept;

/// Scene-capture render-to-texture passes (forward-lit, no sky/shadow/post
/// by design; they run before the main passes so they cannot disturb the
/// shadow/tile state computed for the active camera).
void flush_scene_captures(FrameFlushContext &ctx) noexcept;

/// G-buffer pass: the deferred path's opaque, physically based batches
/// into the G-buffer's targets, instanced where a batch allows it and
/// posed where a command carries a palette. Render thread.
void flush_gbuffer_pass(FrameFlushContext &ctx) noexcept;

/// Deferred path, over the G-buffer and the SSAO pass's occlusion (where
/// it ran): CPU tile light culling and data-texture uploads, then G-Buffer
/// debug or deferred lighting into the scene colour.
void flush_deferred_path(FrameFlushContext &ctx) noexcept;

/// Forward path: the scene target cleared and its opaque surfaces drawn.
void flush_forward_path(FrameFlushContext &ctx) noexcept;

/// Seeds the scene target's depth with the deferred path's G-buffer depth,
/// once a frame (ctx.sceneDepthSeeded), for what draws into the scene
/// target after the deferred lighting and must be hidden by its opaque
/// surfaces: by a depth blit, or else a fullscreen depth-only draw. False
/// when the device can do neither. The seed is a pass of its own, as the
/// blit is: the caller binds the scene target after it, opening a fresh
/// view. On bgfx's Direct3D 12 backend a sky drawn in the seed's view took
/// none of its own uniforms and came out one fixed colour whatever the
/// turbidity, on WARP and reported on hardware; in a view of its own it
/// draws as the forward path does (engine_integration_deferred_sky_gpu).
/// Render thread.
bool seed_scene_depth(FrameFlushContext &ctx) noexcept;

/// The Game view's present: clears the back buffer for the editor overlay
/// and, in player mode (r_present_scene), draws the view's image, the
/// final target or the scene colour the FXAA pass drew it into, onto it.
/// Render thread.
void present_view(const FrameFlushContext &ctx) noexcept;

/// What the post passes read as the scene: the temporal, depth-of-field
/// and motion-blur resolve while one ran this frame, else the scene colour.
inline DeviceTextureHandle
post_chain_input(const FrameFlushContext &ctx) noexcept {
  return (ctx.postInput != kInvalidDeviceTexture)
             ? ctx.postInput
             : pass_resource_texture(ctx.passRes.sceneColor);
}

/// The state every fullscreen post draw uses: no depth, colour written,
/// nothing blended.
inline RenderState fullscreen_post_state() noexcept {
  return RenderState{DepthTest::Disabled, true, BlendMode::Disabled,
                     CullMode::Back};
}

/// One step down or up a mip chain: the bound program reads `input`, a
/// texture `inputWidth` x `inputHeight` texels, into `target`.
struct MipStep final {
  RenderTargetHandle target{};
  int width = 0;
  int height = 0;
  DeviceTextureHandle input{};
  int inputWidth = 0;
  int inputHeight = 0;
};

/// Draws `step` as one fullscreen triangle of `geometry` with the bound
/// program, whose input sampler and texel-size parameters are `inputLoc`
/// and `texelLoc` (either may be absent). Render thread.
void draw_mip_step(const RenderDevice *dev, DeviceGeometryHandle geometry,
                   const MipStep &step, const ShaderParam &inputLoc,
                   const ShaderParam &texelLoc) noexcept;

/// Reads the distance fog settings through the flush's cvar handles; the
/// two string cvars come from the backend's stamp-gated parse cache, so a
/// steady-state call takes no lock.
DistanceFogSettings
distance_fog_settings_from_cvars(BackendState &backend) noexcept;

/// Reads the height fog settings through the flush's cvar handles.
HeightFogSettings
height_fog_settings_from_cvars(const FlushCVars &cvars) noexcept;

/// Uploads `ibl`'s probe box, centre and intensity to one program's probe
/// uniforms; an invalid location is skipped.
void upload_probe_uniforms(const RenderDevice *dev, ShaderParam boxMinLoc,
                           ShaderParam boxMaxLoc, ShaderParam centerLoc,
                           const IblSelection &ibl) noexcept;

/// Uploads the environment IBL uniforms for the forward PBR program and
/// binds its textures when enabled; every pbrProgram pass must call this so
/// stale program state never leaks between passes. The sampler units are
/// assigned even when IBL is off: a samplerCube uniform left at its default
/// unit 0 aliases the sampler2D albedo there, which is a draw-time
/// GL_INVALID_OPERATION that corrupts every draw.
void apply_pbr_ibl_uniforms(const BackendState &backend,
                            const RenderDevice *dev,
                            const IblSelection &ibl) noexcept;

/// Which scene lights fill the forward program's fixed arrays, as
/// indices into the scene arrays. The program holds kForwardMax* of each
/// kind, so a scene with more picks per draw (see
/// select_forward_lights_for_bounds).
struct ForwardLightSelection final {
  std::array<std::uint32_t, kForwardMaxPointLights> point{};
  std::size_t pointCount = 0U;
  std::array<std::uint32_t, kForwardMaxSpotLights> spot{};
  std::size_t spotCount = 0U;
};

/// Same lights, same order.
bool operator==(const ForwardLightSelection &a,
                const ForwardLightSelection &b) noexcept;

/// The lights a forward draw bounded by the sphere (`center`, `radius`)
/// is shaded with, per object as Unity's forward path picks them. A kind
/// with no more lights than the program holds takes all of them, in scene
/// order, so a scene within the limit uploads one set for every draw.
/// Past the limit, a draw takes the lights whose range reaches its
/// bounds, nearest its centre first (ties by index), so a surface is lit
/// by the lights beside it wherever the camera is.
ForwardLightSelection
select_forward_lights_for_bounds(const SceneLightData &lights,
                                 const math::Vec3 &center,
                                 float radius) noexcept;

/// Uploads a selection's point and spot arrays and counts, and the
/// positions the shadow slots' lights hold in them.
void upload_forward_light_selection(
    const BackendState &backend, const RenderDevice *dev,
    const SceneLightData &lights,
    const ForwardLightSelection &selection) noexcept;

/// Uploads the forward PBR light arrays and counts: the directional
/// lights, and the local lights nearest the view's camera, which a pass
/// that selects per draw replaces draw by draw.
void upload_pbr_lighting_uniforms(const BackendState &backend,
                                  const RenderDevice *dev,
                                  const SceneLightData &lights) noexcept;

/// Returns lights with point/spot counts clamped to the fixed array
/// capacities: valid counts pass the original through untouched, while
/// oversized public counts fill and return `storage` so no flush pass can
/// index the light arrays out of bounds.
const SceneLightData &
sanitize_scene_light_counts(const SceneLightData &lights,
                            SceneLightData &storage) noexcept;

/// Uploads distance fog settings to the forward PBR program.
void upload_pbr_distance_fog_uniforms(
    const BackendState &backend, const RenderDevice *dev,
    const DistanceFogSettings &settings) noexcept;

/// Uploads height fog settings to the forward PBR program.
void upload_pbr_height_fog_uniforms(const BackendState &backend,
                                    const RenderDevice *dev,
                                    const HeightFogSettings &settings) noexcept;

/// Uploads per-draw foliage wind uniforms to the forward PBR program.
void upload_pbr_foliage_uniforms(const BackendState &backend,
                                 const RenderDevice *dev,
                                 const DrawCommand &command) noexcept;

/// Uploads per-draw foliage wind uniforms to the G-Buffer program.
void upload_gbuffer_foliage_uniforms(const BackendState &backend,
                                     const RenderDevice *dev,
                                     const DrawCommand &command) noexcept;

/// Cached uniform locations for one program variant's texture-backed PBR
/// material slots: metallicRoughness/emissive/occlusion/
/// opacity samplers plus alpha-mode/cutoff and the UV transform. Albedo
/// keeps its own pre-existing per-program loc pair (every program already
/// had it before this issue).
struct MaterialTextureUniformLocs final {
  ShaderParam hasMetallicRoughness{};
  ShaderParam metallicRoughnessMap{};
  ShaderParam hasEmissive{};
  ShaderParam emissiveMap{};
  ShaderParam hasOcclusion{};
  ShaderParam occlusionMap{};
  ShaderParam hasOpacity{};
  ShaderParam opacityMap{};
  ShaderParam alphaMode{};
  ShaderParam alphaCutoff{};
  ShaderParam uvTiling{};
  ShaderParam uvOffset{};
};

/// Uploads the four texture-backed material slots adds (bound
/// to texture slots 1-4; slot 0 stays each program's pre-existing albedo
/// slot) plus the UV transform and alpha-mode/cutoff uniforms.
/// boundMaterialTex[0..3] tracks the last-bound device texture per slot
/// (metallicRoughness/emissive/occlusion/opacity) so a batch reusing the
/// same material does not redundantly rebind — mirrors the existing
/// per-batch albedo dedupe each flush loop already does.
void upload_material_texture_slots(
    const MaterialTextureUniformLocs &locs, const RenderDevice *dev,
    const Material &material, DeviceTextureHandle fallbackTex,
    DeviceTextureHandle boundMaterialTex[4]) noexcept;

/// Uploads distance fog settings to the deferred lighting program.
void upload_deferred_distance_fog_uniforms(
    const BackendState &backend, const RenderDevice *dev,
    const DistanceFogSettings &settings) noexcept;

/// Uploads height fog settings to the deferred lighting program.
void upload_deferred_height_fog_uniforms(
    const BackendState &backend, const RenderDevice *dev,
    const HeightFogSettings &settings) noexcept;

/// Binds the cascade/spot/point shadow maps and matrices for the forward
/// PBR program (or their disabled state when a family is off).
void bind_pbr_shadow_uniforms(const BackendState &backend,
                              const RenderDevice *dev,
                              const SceneLightData &lights, bool shadowEnabled,
                              bool spotShadowsEnabled,
                              bool pointShadowsEnabled) noexcept;

/// Unbinds every shadow texture unit the forward PBR pass bound.
void unbind_pbr_shadow_textures(const RenderDevice *dev) noexcept;

/// Unbinds the IBL texture units the forward PBR pass bound.
void unbind_pbr_ibl_textures(const RenderDevice *dev) noexcept;

/// Uploads a batch's per-instance model/foliage attributes; false when the
/// device or mesh cannot support instanced draws.
bool upload_instance_matrices(BackendState &backend, const RenderDevice *dev,
                              const GpuMesh &mesh,
                              CommandBufferView commandBufferView,
                              const StaticMeshBatch &batch) noexcept;

/// Uploads the frame palette at paletteIndex into `bonesParam`, skipping
/// the upload when `*lastUploaded` says that palette is already resident;
/// false when the param or the device's array upload is missing, or the
/// index is out of range or names an empty palette (the caller then draws
/// the mesh in bind pose). Whether a skinned program exists is the
/// caller's to know: it has bound one before asking.
bool upload_bone_palette(const RenderDevice *dev, std::uint32_t paletteIndex,
                         ShaderParam bonesParam,
                         std::uint32_t *lastUploaded) noexcept;

/// Uploads every uniform the bound skinned G-buffer program needs for one
/// draw (camera, material, model) and rebinds unit 0 plus units 1-4 (the
/// texture-backed material slots) to the command's textures,
/// keeping the caller's binding caches in sync.
void upload_skinned_gbuffer_uniforms(
    const BackendState &backend, const RenderDevice *dev,
    const math::Mat4 &view, const math::Mat4 &projection, float timeSeconds,
    const DrawCommand &command, const math::Mat4 &model,
    const float *normalMatrix, DeviceTextureHandle *inOutBoundAlbedoTex,
    DeviceTextureHandle inOutBoundMaterialTex[4]) noexcept;

/// The sky is direction-only; an orthographic camera's parallel rays
/// would all sample one sky direction, so the sky pass keeps perspective
/// directional sampling (the camera's fov lens) while geometry renders
/// orthographically.
math::Mat4 sky_projection_matrix(const CameraState &camera,
                                 float aspect) noexcept;

// --- One forward draw -----------------------------------------------------

/// Every uniform location one forward-shaded draw needs from the program
/// it is drawn with. The forward pass, the deferred path's transparent
/// pass and each scene capture each used to name the same backend members
/// inline, so a uniform added to one draw could be forgotten in the other
/// two; naming the set once makes the three passes provably identical.
///
/// It is a parameter rather than a lookup because it is the seam a
/// second shading model plugs into: one of these per program, chosen per
/// draw run, is what binding a program per shading model needs.
struct ForwardDrawProgram final {
  ShaderParam albedo{};
  ShaderParam roughness{};
  ShaderParam metallic{};
  ShaderParam opacity{};
  ShaderParam emissive{};
  ShaderParam hasAlbedoTexture{};
  ShaderParam model{};
  ShaderParam mvp{};
  ShaderParam normalMatrix{};
  /// Set to 0 per draw where the program carries the runtime instancing
  /// toggle; invalid where the pass never instances.
  ShaderParam useInstancing{};
  MaterialTextureUniformLocs materialTextures{};
};

/// The physically-based program's forward-draw locations. The one place
/// the pbr* members are read for a per-draw upload.
ForwardDrawProgram pbr_forward_draw_program(const BackendState &backend) noexcept;

/// The device textures a range of draws last bound, so consecutive draws
/// sharing a material do not rebind. One instance per range, never
/// shared across passes.
struct ForwardDrawBindings final {
  DeviceTextureHandle albedo{};
  DeviceTextureHandle materialSlots[4] = {};
  /// The colour texture the pass renders into, when a material can name
  /// it: a scene capture drawing a mesh that displays that same capture.
  /// An albedo resolving to it binds the fallback instead, since sampling
  /// a texture while rendering into it is undefined on GL and Vulkan and a
  /// dropped draw on WebGL.
  DeviceTextureHandle passTarget{};
  /// The scene's lights, when the pass selects local lights per draw;
  /// null keeps the pass-wide set. The selection last uploaded rides
  /// along, so a draw lit by the same lights as the one before uploads
  /// nothing.
  const SceneLightData *lights = nullptr;
  ForwardLightSelection uploadedLights{};
  bool lightsUploaded = false;
  /// The device tokens of the declared parameters of the program the
  /// pass drew last (upload_program_parameters).
  ProgramParameterTokens programParameters{};
};

/// The world-space bounding sphere of `command` drawing `mesh`.
void forward_draw_bounds(const DrawCommand &command, const GpuMesh &mesh,
                         math::Vec3 *outCenter, float *outRadius) noexcept;

/// Selects and, when it differs from the last, uploads the local lights
/// for a draw bounded by (`center`, `radius`). Does nothing when the
/// bindings carry no lights.
void select_forward_draw_lights(const BackendState &backend,
                                const RenderDevice *dev,
                                const math::Vec3 &center, float radius,
                                ForwardDrawBindings *bindings) noexcept;

/// select_forward_draw_lights for one command's bounds: what every
/// forward pass calls before drawing a command on its own.
void select_forward_command_lights(const BackendState &backend,
                                   const RenderDevice *dev,
                                   const DrawCommand &command,
                                   const GpuMesh &mesh,
                                   ForwardDrawBindings *bindings) noexcept;

/// One maximal run of consecutive draws sharing a shading program.
/// Render prep sorts the program id directly below the transparency bit,
/// so in the opaque half each program occupies exactly one run and
/// finding them is a scan rather than a sort. The transparent half sorts
/// by depth first, so a program there can recur in many runs.
struct ShadingProgramRun final {
  std::size_t first = 0U;
  std::size_t count = 0U;
  /// The raw key field. A key can name a program nothing registered, so
  /// callers resolve it through shading_program rather than indexing.
  std::uint8_t programId = 0U;
};

/// Finds the program run that starts at `*cursor` within [*cursor, end)
/// of `view`, writes it to `run` and moves the cursor past it. False once
/// the range (clamped to the view) is used up. A caller walks a range
/// with `for (cursor = start; next_program_run(...);)` and binds each
/// run as it comes: no storage, so no capacity, and a transparent range
/// whose programs alternate any number of times draws every run with its
/// own program.
bool next_program_run(const CommandBufferView &view, std::size_t *cursor,
                      std::size_t end, ShadingProgramRun *run) noexcept;

/// The program registered for `programId`. Falls back to the
/// physically-based program when nothing is registered there, saying so
/// once per process rather than per draw or not at all: an author who
/// picks a program and sees a physically-lit surface is owed the reason.
DeviceProgramHandle shading_program(const BackendState &backend,
                                    std::uint8_t programId) noexcept;

/// Uploads everything about a draw that does not depend on its
/// transform: the material scalars, its foliage wind, its albedo texture
/// (falling back to the opaque placeholder rather than leaving the
/// pass's own render target bound, which WebGL rejects, and in place of
/// the bindings' passTarget) and the four
/// texture-backed slots. Split from the draw below because the opaque
/// batching path uploads a batch's material once and then decides
/// whether to issue it instanced.
void upload_forward_material(const ForwardDrawProgram &program,
                             const BackendState &backend,
                             const RenderDevice *dev,
                             const DrawCommand &command,
                             ForwardDrawBindings *bindings) noexcept;

/// Uploads one draw's transform through `program` and issues it,
/// accumulating draw and triangle counts. The caller has already
/// uploaded the material and bound `programId`'s program.
///
/// A skinned mesh whose command names a palette is posed: the draw binds
/// `programId`'s skinned sibling, uploads the palette to it, and rebinds
/// the run's program after. Posing therefore follows the mesh on every
/// forward path -- every shading model, transparency, a device without
/// the deferred path, and captures -- rather than only the G-buffer. A
/// model with no skinned sibling draws the mesh in bind pose and says so
/// once.
///
/// Together with upload_forward_material this is the whole per-draw
/// forward path. The three passes that used to carry a copy of it now
/// differ only in which range they walk, which program they pass, and
/// their render state.
void draw_forward_command(const ForwardDrawProgram &program,
                          const BackendState &backend, const RenderDevice *dev,
                          std::uint8_t programId, const DrawCommand &command,
                          const GpuMesh &mesh, const math::Mat4 &viewProjection,
                          RendererFrameStats *frameStats) noexcept;

} // namespace engine::renderer
