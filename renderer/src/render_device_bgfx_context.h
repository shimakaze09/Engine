// Private shared state of the bgfx render device backend: the
// resource records, generational slot tables, and device context used by
// the backend's translation units (render_device_bgfx.cpp for resources,
// views, and draws; render_device_bgfx_programs.cpp for cooked program
// linking, shader parameters, and sampler application;
// render_device_bgfx_textures.cpp for textures;
// render_device_bgfx_compute.cpp for compute programs, storage resources
// and dispatch; render_device_bgfx_times.cpp for the passes' labels and
// GPU times). Engine code above the backend never includes this header.

#pragma once

#include "device_slot_table.h"
#include "engine/core/cvar.h"
#include "engine/core/fixed_hash_table.h"
#include "engine/renderer/render_device.h"
#include "gpu_pass_timeline.h"
#include "pipeline_cache.h"
#include "render_device_bgfx_internal.h"

#include <array>
#include <cstdint>

#include "program_capacity.h"

namespace engine::renderer::bgfx_backend {

// Fixed capacities of the device slot tables; the engine registries
// above the device are sized within them.
inline constexpr std::size_t kMaxDeviceBuffers = 8704U;
// bgfx's own texture limit (BGFX_CONFIG_MAX_TEXTURES); the table keeps
// slot 0 as the invalid handle, so it holds one fewer.
inline constexpr std::size_t kMaxDeviceTextures = 4096U;
// bgfx's own program limit (BGFX_CONFIG_MAX_PROGRAMS, fixed by its 9-bit
// sort-key field), which holds every program the renderer may hold.
inline constexpr std::size_t kMaxDevicePrograms = 512U;
static_assert(kMaxPrograms <= kMaxDevicePrograms,
              "the device must hold every program the shader system can");
inline constexpr std::size_t kMaxDeviceGeometries = 4352U;
inline constexpr std::size_t kMaxDeviceTargets = 256U;
static_assert(kMaxDeviceTargets * 2U <= BGFX_CONFIG_MAX_FRAME_BUFFERS,
              "a frame that makes every target anew needs two frame buffers "
              "for each: bgfx frees a destroyed one when the frame ends");
// Views one frame may claim: bgfx's 256 view ids less one, the last, so a
// claim's count fits the 16-bit view id. View 0 holds the frame's state
// calls before its first bind, which leaves passes the other 254.
inline constexpr std::uint16_t kMaxFrameViews = 255U;
// Storage buffers live at once: the two of each of kMaxInstanceSets GPU
// instance sets (its instances and its draw arguments), and as many
// again for whole simulations' state (a particle pool, a cluster list).
// Well inside bgfx's dynamic vertex buffer table, which also holds the
// indirect buffers (4,096 handles each).
inline constexpr std::size_t kMaxDeviceStorageBuffers = 1024U;
// Matches BGFX_CONFIG_MAX_TEXTURE_SAMPLERS=16 set by the build: bgfx's
// D3D11 backend hands that count straight to *SetSamplers (hard 16-slot
// API), so the config must never exceed 16 — and the engine unit map
// tops out at register 15.
inline constexpr std::size_t kMaxTextureSlots = 16U;
// Sized for the largest engine program: the PBR_FULL forward variant
// carries ~50 material/light/fog uniforms plus 15 shadow/IBL samplers
// and their matrices, overflowing the previous 64-entry table.
inline constexpr std::size_t kMaxProgramParams = 96U;
inline constexpr std::size_t kMaxParamNameLength = 44U;

/// bgfx storage behind one engine buffer handle. bgfx requires the
/// vertex layout at buffer creation (stride overrides at draw are
/// rejected), so vertex data stages on the CPU until the first
/// geometry/instance-stream attachment realizes the dynamic buffer at
/// its real stride; indices realize eagerly as resizable 32-bit dynamic
/// index buffers. `staging` is owned by the record and freed at
/// realization or destroy.
struct BgfxBufferRecord final {
  BufferUsage usage = BufferUsage::Vertex;
  BufferAccess access = BufferAccess::Static;
  std::int32_t sizeBytes = 0;
  std::int32_t strideBytes = 0; // realized vertex/instance stride
  void *staging = nullptr;
  // Capacity of `staging`, never less than sizeBytes while staging is
  // set: realization and stream draws read sizeBytes from it.
  std::uint32_t stagingBytes = 0U;
  bgfx::DynamicVertexBufferHandle vertex = BGFX_INVALID_HANDLE;
  bgfx::DynamicIndexBufferHandle index = BGFX_INVALID_HANDLE;
  // Stream-access vertex data never becomes a bgfx dynamic buffer: bgfx
  // applies dynamic-buffer updates once per frame before any submit, so
  // several per-batch updates to one handle would all draw the last one.
  // The CPU copy in `staging` is instead handed to bgfx as
  // transient vertex or instance data at each draw, using the layout
  // recorded at attachment.
  bgfx::VertexLayout streamLayout{};
  bool streamLayoutValid = false;
  /// The bytes its GPU storage takes, counted in the device's stats while
  /// it lives: an index buffer's from creation, a vertex buffer's from
  /// realization, a stream buffer's never, since bgfx copies its data per
  /// draw.
  std::uint64_t gpuBytes = 0U;
};

/// bgfx texture behind one engine texture handle, with the creation
/// shape needed to validate updates and attachments.
struct BgfxTextureRecord final {
  bgfx::TextureHandle handle = BGFX_INVALID_HANDLE;
  TextureKind kind = TextureKind::Tex2D;
  TextureFormat format = TextureFormat::RGBA8;
  TexelData texel = TexelData::U8;
  std::int32_t width = 0;
  std::int32_t height = 0;
  std::int32_t layers = 1; // Tex2DArray layer count; 1 otherwise
  /// Mip levels the texture holds (1 = base level only). An attachment
  /// may address only [0, mipLevels); the descriptor's request is clamped
  /// to the full chain the base extent admits, since bgfx allocates the
  /// whole chain whenever more than one level is asked for.
  std::int32_t mipLevels = 1;
  bool renderTarget = false;
  bool immutable = false; // created with pixels: bgfx rejects updates
  bool storage = false;   // created compute-writable (TextureDesc::storage)
  /// The bytes its storage takes (bgfx::calcTextureSize), counted in the
  /// device's stats while it lives.
  std::uint64_t bytes = 0U;
};

/// bgfx buffer behind one engine storage buffer handle: a dynamic vertex
/// buffer of vec4 float elements, compute-readable, and compute-writable
/// for a GpuWritten buffer (bgfx forbids CPU writes to those); for an
/// IndirectArgs buffer, an indirect buffer in `indirect` instead.
struct BgfxStorageBufferRecord final {
  bgfx::DynamicVertexBufferHandle handle = BGFX_INVALID_HANDLE;
  bgfx::IndirectBufferHandle indirect = BGFX_INVALID_HANDLE;
  std::uint32_t elementCount = 0U;
  StorageBufferUse use = StorageBufferUse::CpuWritten;
};

/// What one storage unit holds for the next dispatch or draw.
enum class BgfxStorageKind : std::uint8_t {
  None = 0,
  Buffer = 1,
  Image = 2,
};

/// One storage unit's binding: the engine handle value (a storage buffer
/// or a texture, by kind), the image mip and the access.
struct BgfxStorageBinding final {
  BgfxStorageKind kind = BgfxStorageKind::None;
  std::uint32_t value = 0U;
  std::uint8_t mip = 0U;
  StorageAccess access = StorageAccess::Read;
};

/// Geometry: referenced engine buffer handles, resolved per draw for
/// staleness (the vertex layout lives on the realized buffer).
struct BgfxGeometryRecord final {
  std::uint32_t vertexBuffer = 0U;
  std::uint32_t indexBuffer = 0U;
  std::uint32_t instanceBuffer = 0U;
  std::int32_t vertexStride = 0;
  /// The vertex input its draws read (pipeline_key.h): the vertex
  /// stream's, and for instanced draws the instance stream's folded in.
  std::uint64_t vertexInput = 0U;
  std::uint64_t instancedInput = 0U;
};

/// Frame buffer behind one engine render-target handle.
struct BgfxTargetRecord final {
  bgfx::FrameBufferHandle handle = BGFX_INVALID_HANDLE;
  /// The one extent every attachment renders at, kept so binding the
  /// target can give its view a rect covering the whole thing. Without
  /// that a pass which binds and never sets a viewport inherits whatever
  /// rect its view id last held, which is a different pass's rect as soon
  /// as anything upstream changes how many views it claims.
  std::int32_t width = 0;
  std::int32_t height = 0;
  /// The formats it was made with, which target_formats reports.
  TargetFormats formats{};
};

// The global uniform registry can hold every distinct uniform name the
// engine's programs declare; ~60 exist today, the cap leaves headroom.
inline constexpr std::size_t kMaxGlobalUniforms = 512U;

/// One uniform in the device-lifetime global registry. bgfx uniforms
/// are global by name (one value shared by every program), so staging
/// lives here rather than per program: ShaderParam tokens are indices
/// into this table, which makes setting a parameter correct regardless
/// of which program is bound — the class of defect where a token from
/// program A silently indexed program B's table cannot occur. Value
/// sets stage into `pending` and apply once per submit through the
/// context's dirty list (bgfx allows one setUniform per uniform per
/// draw; GL semantics are last-write-wins), sized for the largest
/// staged payload (vec4[32] = 128 floats). The handle is created by
/// the registry (bgfx refcounts by name) and destroyed at device
/// shutdown, so it never dangles when a program that also referenced
/// the name is destroyed first.
struct BgfxGlobalUniform final {
  char name[kMaxParamNameLength] = {};
  bgfx::UniformHandle handle = BGFX_INVALID_HANDLE;
  bgfx::UniformType::Enum type = bgfx::UniformType::Count;
  // Largest array element count any program declared for this name;
  // the handle must be created at least this size or bgfx clamps
  // array uploads.
  std::uint16_t declaredNum = 1U;
  std::int8_t samplerStage = -1;
  bool dirty = false;
  std::uint16_t pendingNum = 0U;
  float pending[128] = {};
};

/// Linked program from cooked shader binaries. The program only lists
/// which global uniforms its shaders declare — shader_param answers
/// from this list; values and sampler stages live in the global
/// registry.
struct BgfxProgramRecord final {
  bgfx::ProgramHandle handle = BGFX_INVALID_HANDLE;
  // Linked from a compute stage: only dispatch may submit it.
  bool compute = false;
  std::uint16_t paramCount = 0U;
  std::uint16_t paramIndices[kMaxProgramParams] = {};
};

/// Which backend fill initialize_render_device selected.
enum class BgfxBackendMode : std::uint8_t {
  None = 0,
  Null = 1,
  Bgfx = 2,
};

/// A view rectangle in bgfx's 16-bit pixels, top-left origin; zero width
/// or height is none.
struct BgfxPassRect final {
  std::uint16_t x = 0U;
  std::uint16_t y = 0U;
  std::uint16_t width = 0U;
  std::uint16_t height = 0U;
};

/// Owns the bgfx-backed render device state.
struct BgfxDeviceContext final {
  bool initialized = false;
  BgfxBackendMode mode = BgfxBackendMode::None;
  RenderDevice device{};
  device_slot_detail::DeviceSlotTable<BgfxBufferRecord, kMaxDeviceBuffers>
      buffers{};
  device_slot_detail::DeviceSlotTable<BgfxTextureRecord, kMaxDeviceTextures>
      textures{};
  device_slot_detail::DeviceSlotTable<BgfxProgramRecord, kMaxDevicePrograms>
      programs{};
  device_slot_detail::DeviceSlotTable<BgfxGeometryRecord, kMaxDeviceGeometries>
      geometries{};
  device_slot_detail::DeviceSlotTable<BgfxTargetRecord, kMaxDeviceTargets>
      targets{};
  device_slot_detail::DeviceSlotTable<BgfxStorageBufferRecord,
                                      kMaxDeviceStorageBuffers>
      storageBuffers{};
  // Global uniform registry (see BgfxGlobalUniform) with the dirty list
  // applied once per submit; both reset with the device.
  BgfxGlobalUniform uniforms[kMaxGlobalUniforms] = {};
  std::uint16_t uniformCount = 0U;
  std::uint16_t dirtyUniforms[kMaxGlobalUniforms] = {};
  std::uint16_t dirtyUniformCount = 0U;
  DeviceDebugStats stats{};
  // The current frame's binds, parameter uploads and draws, which
  // record_frame_stats moves into `stats` at the frame's end.
  std::uint32_t frameBinds = 0U;
  std::uint32_t frameParamUploads = 0U;
  std::uint32_t frameDraws = 0U;
#if defined(ENGINE_TEST_HOOKS)
  // Vertex staging blocks live records hold (render_device_bgfx_buffers.cpp).
  std::size_t liveStagingBlocks = 0U;
#endif
  RenderState currentState{};
  FrontFace frontFace = FrontFace::CounterClockwise;
  std::uint32_t currentProgram = 0U;
  std::uint16_t currentView = 0U;
  std::uint16_t viewsUsed = 0U;
  // The current pass's target, viewport and scissor, which bgfx keeps per
  // view and gives no way to read back: a scissored clear opens views of
  // its own on the same target (render_device_bgfx_state.cpp).
  bgfx::FrameBufferHandle passFrameBuffer = BGFX_INVALID_HANDLE;
  BgfxPassRect passViewport{};
  BgfxPassRect passScissor{};
  // Whether the current view holds a clear or a draw: bgfx applies a
  // view's scissor to everything in it, so a scissor set after either
  // continues the pass in a fresh view.
  bool passViewUsed = false;
  std::uint32_t boundTextures[kMaxTextureSlots] = {};
  BgfxStorageBinding boundStorage[kMaxTextureSlots] = {};
  // True while the current view is a compute pass (opened by a dispatch,
  // closed by the next bind_render_target).
  bool computePass = false;
  // The bound target's formats, which the frame's pipeline keys carry;
  // none for the back buffer.
  TargetFormats passFormats{};
  // The hashes of the pipeline keys the current frame's draws used, which
  // record_frame_stats counts into `stats` and clears.
  core::FixedHashTable<std::uint64_t, std::uint8_t, kMaxFramePipelineKeys>
      framePipelineKeys{};
  // The pipelines bgfx creates, kept from run to run
  // (render_device_bgfx_pipeline_cache.cpp).
  PipelineCache pipelineCache{};
  // The label passes open under and the number the timeline keeps it as,
  // whether more labels were used than it holds, and what bgfx was last
  // told each view id is called: its label's number plus one, 0 for
  // nothing yet (render_device_bgfx_times.cpp).
  GpuPassLabel passLabel{};
  std::uint8_t passLabelNumber = 0U;
  bool passLabelsFull = false;
  std::array<std::uint8_t, kTimedViews> viewNames{};
  GpuPassTimeline gpuTimeline{};
  // Swapchain reset tracking: the frame hook
  // re-resets bgfx when the drawable size or vsync intent changes.
  std::int32_t backBufferWidth = 0;
  std::int32_t backBufferHeight = 0;
  bool backBufferVsync = false;
  // Set when a reset is issued, after one frame's submit: the frame being
  // recorded next is the one that reset applies to.
  bool frameAppliesReset = false;
  // r_vsync is polled every present; the handle keeps that off the
  // by-name path.
  core::CVarRef vsyncCvar{"r_vsync"};
  // Backend-owned fullscreen triangle: bgfx submits
  // require a vertex stream, so attribute-less engine draws bind this
  // three-vertex position stream instead (fullscreen.vs.sc reads it).
  bgfx::DynamicVertexBufferHandle fullscreenVertex = BGFX_INVALID_HANDLE;
  bgfx::VertexLayoutHandle fullscreenLayout = BGFX_INVALID_HANDLE;
};

/// Returns the bgfx render device context.
BgfxDeviceContext &device_context() noexcept;

/// Records one dropped operation; the first few log so the violation is
/// visible without flooding per-frame paths.
void drop_operation(const char *what) noexcept;

/// Live record of the currently bound program; nullptr when none is
/// bound or the bound handle went stale.
BgfxProgramRecord *current_program_record() noexcept;

/// Applies the program's sampler parameters for the next submit from the
/// context's bound-texture slots (stale or unbound slots are skipped).
void apply_program_samplers(const BgfxProgramRecord &program) noexcept;

/// Flushes every staged (dirty) global uniform for the next submit —
/// one setUniform per staged entry; values persist globally in bgfx
/// across draws and programs, so clean entries are skipped.
void apply_staged_uniforms() noexcept;

/// Destroys the global uniform registry's bgfx handles and resets it;
/// called from device shutdown.
void reset_global_uniforms() noexcept;

/// Claims the frame's next view for `frameBuffer` (invalid for the back
/// buffer, or for a compute pass), in sequential mode with no clear;
/// false, with the drop recorded, when the frame's 255 views are spent.
bool claim_sequential_view(bgfx::FrameBufferHandle frameBuffer,
                           std::uint16_t *outView) noexcept;

/// Whether the current view takes draws and clears: false, with the drop
/// recorded under `what`, inside a compute pass.
bool view_accepts_draws(const char *what) noexcept;

/// The program a draw may submit: the bound program when it is a draw
/// program and the current view is not a compute pass; nullptr, with the
/// drop recorded, otherwise.
BgfxProgramRecord *draw_program_record() noexcept;

/// Adds the pipeline key (pipeline_key.h) of a draw reading `vertexInput`
/// as `topology` and submitted with `state`, with the bound program and
/// target, to the frame's distinct keys; past kMaxFramePipelineKeys it adds
/// nothing. Render state entries (render_device_bgfx_state.cpp).
void record_draw_pipeline(std::uint64_t vertexInput, PrimitiveTopology topology,
                          const RenderState &state) noexcept;

/// Applies the bound storage units for the next submit of `program`;
/// false, with the drop recorded, when a unit is stale or collides with
/// one of the program's samplers, and the submit must be discarded.
bool apply_storage_bindings(const BgfxProgramRecord &program) noexcept;

/// Ends any compute pass and unbinds every storage unit; a render-target
/// bind and the frame's view reset call it.
void leave_compute_pass() noexcept;

/// Compute device entries (render_device_bgfx_compute.cpp): fills
/// `device`'s compute entries and caps.compute. Valid only after
/// bgfx::init.
void fill_bgfx_compute_entries(RenderDevice *device) noexcept;

/// Readies the next submit of a draw reading `vertexInput` as `topology`:
/// the bound program's storage units, pipeline key, render state,
/// uniforms and samplers. The program to submit, or nullptr, with the drop
/// recorded, when no draw program may submit; the caller then discards.
BgfxProgramRecord *prepare_draw_submit(std::uint64_t vertexInput,
                                       PrimitiveTopology topology) noexcept;

/// Applies `record`'s vertex streams and `indexCount` of its indices from
/// `firstIndex` for one draw; false, with the drop recorded under `what`,
/// when its index buffer went stale or the run passes its end.
bool bgfx_apply_index_range(const BgfxGeometryRecord &record,
                            std::int32_t firstIndex, std::int32_t indexCount,
                            const char *what) noexcept;

/// Whether the device draws from indirect buffers a dispatch writes:
/// compute and indirect draws both (render_device_bgfx_indirect.cpp).
bool device_has_draw_indirect() noexcept;

/// Indirect draw entries (render_device_bgfx_indirect.cpp): fills
/// draw_indexed_indirect and caps.drawIndirect. Valid only after
/// bgfx::init.
void fill_bgfx_indirect_entries(RenderDevice *device) noexcept;

/// Starts `view` as a pass on `frameBuffer`: no scissor, and no viewport
/// recorded until one is set (render_device_bgfx_state.cpp).
void begin_pass_view(std::uint16_t view,
                     bgfx::FrameBufferHandle frameBuffer) noexcept;

/// Sets `view`'s rectangle and records it as the current pass's viewport.
void set_pass_viewport(std::uint16_t view, BgfxPassRect rect) noexcept;

/// Pass-state device entries (render_device_bgfx_state.cpp): fills
/// `device`'s render-state, viewport, scissor and clear entries and
/// caps.stencil. Valid only after bgfx::init.
void fill_bgfx_state_entries(RenderDevice *device) noexcept;

/// Texture device entries (render_device_bgfx_textures.cpp): fills
/// `device`'s texture entries.
void fill_bgfx_texture_entries(RenderDevice *device) noexcept;

/// Render-target device entries (render_device_bgfx_targets.cpp): fills
/// `device`'s create, destroy and target_formats entries.
void fill_bgfx_target_entries(RenderDevice *device) noexcept;

/// Buffer device entries (render_device_bgfx_buffers.cpp): fills
/// `device`'s buffer entries.
void fill_bgfx_buffer_entries(RenderDevice *device) noexcept;

/// Realizes a staged vertex or instance buffer at `strideBytes`: a bgfx
/// dynamic buffer laid out by `engineLayout` (a shader-consumed stream;
/// bgfx binds attributes from the creation layout on every backend) or by
/// stride alone (null, an instance stream), uploading and freeing any
/// staged data; a stream buffer keeps its data on the CPU and records the
/// layout. True when already realized at that stride; false when realized
/// at another (one layout per buffer) or bgfx refuses it.
bool bgfx_realize_vertex_buffer(BgfxBufferRecord *record,
                                std::int32_t strideBytes,
                                const VertexLayout *engineLayout) noexcept;

/// Frees the staging block of every live buffer never realized; called
/// from device shutdown, since the table clears records without looking
/// inside them.
void release_buffer_staging() noexcept;

/// Textures create_texture can still make: the room left in the engine's
/// table and in bgfx's own, whichever is smaller.
std::uint32_t bgfx_texture_slots_free() noexcept;

/// Program and parameter device entries
/// (render_device_bgfx_programs.cpp): fills `device`'s program entries.
void fill_bgfx_program_entries(RenderDevice *device) noexcept;

/// Whether a texture shaped by `desc`, of bgfx format `format`, may be
/// created as a storage image on this device; false logs why.
bool storage_texture_allowed(const TextureDesc &desc,
                             bgfx::TextureFormat::Enum format) noexcept;

/// Destroys every live storage buffer and clears the storage units;
/// called from device shutdown before bgfx shuts down.
void release_storage_buffers() noexcept;

// Program/parameter device entries implemented in
// render_device_bgfx_programs.cpp and wired by fill_bgfx_render_device.
DeviceProgramHandle bgfx_create_program_binary(
    const void *vertexData, std::ptrdiff_t vertexSize,
    const void *fragmentData, std::ptrdiff_t fragmentSize) noexcept;
const char *bgfx_cooked_program_profile() noexcept;
DeviceProgramHandle bgfx_create_program_binary_introspected(
    const void *vertexData, std::ptrdiff_t vertexSize,
    const void *fragmentData, std::ptrdiff_t fragmentSize,
    const void *vertexMeta, std::ptrdiff_t vertexMetaSize,
    const void *fragmentMeta, std::ptrdiff_t fragmentMetaSize) noexcept;
DeviceProgramHandle bgfx_create_compute_program_binary(
    const void *data, std::ptrdiff_t size, const void *meta,
    std::ptrdiff_t metaSize) noexcept;
void bgfx_destroy_program(DeviceProgramHandle program) noexcept;
void bgfx_bind_program(DeviceProgramHandle program) noexcept;
ShaderParam bgfx_shader_param(DeviceProgramHandle program,
                              const char *name) noexcept;
void bgfx_set_param_mat4(ShaderParam param, const float *value) noexcept;
void bgfx_set_param_mat3(ShaderParam param, const float *value) noexcept;
void bgfx_set_param_f32(ShaderParam param, float value) noexcept;
void bgfx_set_param_i32(ShaderParam param, std::int32_t value) noexcept;
void bgfx_set_param_vec2(ShaderParam param, const float *value) noexcept;
void bgfx_set_param_vec3(ShaderParam param, const float *value) noexcept;
void bgfx_set_param_vec4(ShaderParam param, const float *value) noexcept;
void bgfx_set_param_vec4_array(ShaderParam param, const float *values,
                               std::int32_t count) noexcept;
void bgfx_set_param_mat4_array(ShaderParam param, const float *values,
                               std::int32_t count) noexcept;

} // namespace engine::renderer::bgfx_backend
