// Engine-facing render-device contract: backend-neutral resources
// (buffers, textures, programs, geometry, render targets, queries),
// descriptors, shader parameters, render state, and capabilities. The
// vocabulary here describes engine intent; GL/bgfx mechanics (VAOs,
// uniform locations, texture units, FBO ids) stay inside backend
// implementations and must not appear in this header.

#pragma once

#include "engine/renderer/gpu_times.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace engine::renderer {

// --- Resource handles -----------------------------------------------------
//
// Every device resource is addressed by a 32-bit generational handle
// (slot + generation, value 0 invalid). The backend validates slot and
// generation on use: operations on invalid, stale, or destroyed handles
// are dropped and counted (see DeviceDebugStats) instead of aliasing a
// recycled backend object. Destroy calls are idempotent. The creator of
// a resource owns it and must destroy it; destruction is immediate.
// shutdown_render_device invalidates every outstanding handle.

/// Device buffer (vertex/index/uniform storage); 0 = invalid.
struct DeviceBufferHandle final {
  std::uint32_t value = 0U;

  friend constexpr bool operator==(const DeviceBufferHandle &,
                                   const DeviceBufferHandle &) = default;
};

/// Device texture (2D or cubemap); 0 = invalid.
struct DeviceTextureHandle final {
  std::uint32_t value = 0U;

  friend constexpr bool operator==(const DeviceTextureHandle &,
                                   const DeviceTextureHandle &) = default;
};

/// Linked shader program owned by the device; 0 = invalid.
struct DeviceProgramHandle final {
  std::uint32_t value = 0U;

  friend constexpr bool operator==(const DeviceProgramHandle &,
                                   const DeviceProgramHandle &) = default;
};

/// Drawable geometry: vertex stream layout plus optional index stream.
struct DeviceGeometryHandle final {
  std::uint32_t value = 0U;

  friend constexpr bool operator==(const DeviceGeometryHandle &,
                                   const DeviceGeometryHandle &) = default;
};

/// Render target (color/depth attachment set); 0 = the back buffer.
struct RenderTargetHandle final {
  std::uint32_t value = 0U;

  friend constexpr bool operator==(const RenderTargetHandle &,
                                   const RenderTargetHandle &) = default;
};

/// Storage buffer: a GPU array of vec4 elements a compute dispatch reads
/// and writes (caps.compute); 0 = invalid.
struct DeviceStorageBufferHandle final {
  std::uint32_t value = 0U;

  friend constexpr bool operator==(const DeviceStorageBufferHandle &,
                                   const DeviceStorageBufferHandle &) = default;
};

/// GPU timestamp query; 0 = invalid.
struct DeviceQueryHandle final {
  std::uint32_t value = 0U;

  friend constexpr bool operator==(const DeviceQueryHandle &,
                                   const DeviceQueryHandle &) = default;
};

inline constexpr DeviceBufferHandle kInvalidDeviceBuffer{};
inline constexpr DeviceTextureHandle kInvalidDeviceTexture{};
inline constexpr DeviceProgramHandle kInvalidDeviceProgram{};
inline constexpr DeviceGeometryHandle kInvalidDeviceGeometry{};
inline constexpr DeviceQueryHandle kInvalidDeviceQuery{};
inline constexpr DeviceStorageBufferHandle kInvalidDeviceStorageBuffer{};
/// Binding the back-buffer render target.
inline constexpr RenderTargetHandle kBackBufferTarget{};

// --- Shader parameters ----------------------------------------------------

/// Opaque token for one shader/material input of a program, resolved by
/// name through shader_param(). Invalid tokens (parameter absent from the
/// current link) are explicit: setting through an invalid token is a
/// defined no-op, never backend sentinel behavior. Tokens are only valid
/// for the program they were resolved from and become stale when that
/// program is relinked (see shader_reload_epoch in shader_system.h).
struct ShaderParam final {
  std::int32_t value = -1;

  /// True when the parameter exists in the resolved program link.
  constexpr bool valid() const noexcept { return value >= 0; }

  friend constexpr bool operator==(const ShaderParam &,
                                   const ShaderParam &) = default;
};

inline constexpr ShaderParam kInvalidShaderParam{};

// --- Resource descriptors -------------------------------------------------

/// What a buffer feeds; fixed at creation so updates and draws never
/// name backend bind targets.
enum class BufferUsage : std::uint8_t {
  Vertex = 0,
  Index = 1,
};

/// Update frequency intent for a buffer's storage.
enum class BufferAccess : std::uint8_t {
  Static = 0, // uploaded once (or rarely) after creation
  Stream = 1, // re-uploaded per frame/batch
};

/// Creation parameters for a device buffer. data may be null to allocate
/// uninitialized storage of sizeBytes (sizeBytes 0 with null data defers
/// allocation to the first update).
struct BufferDesc final {
  BufferUsage usage = BufferUsage::Vertex;
  BufferAccess access = BufferAccess::Static;
  std::ptrdiff_t sizeBytes = 0;
  const void *data = nullptr;
};

/// Texture dimensionality.
enum class TextureKind : std::uint8_t {
  Tex2D = 0,
  Cube = 1,
  Tex2DArray = 2, // layered 2D; render-target only (no client uploads)
};

/// Backend-neutral texel formats used by the engine.
enum class TextureFormat : std::uint8_t {
  R8 = 0,
  RG8 = 1,
  RGB8 = 2,
  RGBA8 = 3,
  R16F = 4,
  RG16F = 5,
  RGB16F = 6,
  RGBA16F = 7,
  R32F = 8,
  Depth24 = 9,
  // 24-bit depth with an 8-bit stencil plane; requires caps.stencil.
  Depth24Stencil8 = 10,
};

/// Whether `format` is a depth format: it takes no client texels and
/// attaches as a render target's depth.
constexpr bool is_depth_format(TextureFormat format) noexcept {
  return (format == TextureFormat::Depth24) ||
         (format == TextureFormat::Depth24Stencil8);
}

/// Texture sampling filter intent.
enum class TextureFilter : std::uint8_t {
  Nearest = 0,
  Linear = 1,
  LinearMipmap = 2, // requires mips (generated or allocated)
  /// LinearMipmap sampled anisotropically, up to the device's maximum
  /// level, so a surface seen at a grazing angle stays sharp. Requires
  /// mips; a device without anisotropy samples it as LinearMipmap.
  Anisotropic = 3,
};

/// Texture coordinate wrap intent.
enum class TextureWrap : std::uint8_t {
  Repeat = 0,
  ClampEdge = 1,
};

/// Source pixel component encoding for uploads.
enum class TexelData : std::uint8_t {
  U8 = 0,
  F32 = 1,
};

/// Creation parameters for a device texture. For Tex2D provide pixels
/// (or null for an empty target); for Cube provide facePixels (each may
/// be null); Tex2DArray is always created empty (layered render
/// targets — the shadow arrays). mipLevels 0 generates a full chain
/// from the level-0 data; 1 means no mips; >1 allocates that many empty
/// levels (render-to-mip targets). pixelData must match the format's
/// component encoding.
struct TextureDesc final {
  TextureKind kind = TextureKind::Tex2D;
  TextureFormat format = TextureFormat::RGBA8;
  std::int32_t width = 0;  // Cube: face size
  std::int32_t height = 0; // Cube: ignored (faces are square)
  std::int32_t layers = 1; // Tex2DArray: layer count; others ignore it
  std::int32_t mipLevels = 1;
  TextureFilter filter = TextureFilter::Linear;
  TextureWrap wrap = TextureWrap::ClampEdge;
  TexelData pixelData = TexelData::U8;
  // Tex2D only: created empty but CPU-writable through update_texture
  // (never a render target). Textures created WITH pixels are immutable
  // — backends may store them in write-once memory, so updates on them
  // are rejected; a texture refreshed per frame must be created this
  // way (the tile/light culling data textures).
  bool cpuUpdatable = false;
  // U8 RGBA8 colour data authored in sRGB (a base colour or emissive map):
  // the device decodes it to linear light when sampled, and its generated
  // mips are averaged in linear light. Data textures (roughness, occlusion,
  // masks) and float textures stay linear.
  bool srgb = false;
  // Tex2D only, created empty: a compute dispatch may write it through
  // bind_storage_image as well as sample it. Requires caps.compute and a
  // format the device can write from a shader (RGBA8, RGBA16F and R32F
  // are the portable ones); create_texture refuses any other.
  bool storage = false;
  const void *pixels = nullptr;
  const void *const *facePixels = nullptr; // 6 entries when kind == Cube
};

/// Engine vertex input semantics; the backend maps each to its own
/// attribute binding model.
enum class VertexSemantic : std::uint8_t {
  Position = 0,
  Normal = 1,
  TexCoord0 = 2,
  Joints = 3,
  Weights = 4,
  Color = 5,
  InstanceModel0 = 6, // four columns of the per-instance model matrix
  InstanceModel1 = 7,
  InstanceModel2 = 8,
  InstanceModel3 = 9,
  InstanceParams = 10,
  TexCoord1 = 11, // a second UV set (lightmaps, detail maps)
};

/// One float vertex attribute inside an interleaved stream.
struct VertexAttribute final {
  VertexSemantic semantic = VertexSemantic::Position;
  std::int32_t componentCount = 0;
  std::int32_t offsetBytes = 0;
};

inline constexpr std::size_t kMaxVertexAttributes = 8U;

/// Interleaved float vertex stream layout.
struct VertexLayout final {
  std::int32_t strideBytes = 0;
  std::size_t attributeCount = 0U;
  VertexAttribute attributes[kMaxVertexAttributes] = {};
};

/// Creation parameters for drawable geometry. vertexBuffer may be
/// invalid for attribute-less draws (fullscreen triangles); indexBuffer
/// is optional (32-bit indices when present).
struct GeometryDesc final {
  DeviceBufferHandle vertexBuffer{};
  VertexLayout layout{};
  DeviceBufferHandle indexBuffer{};
};

/// Cubemap face selector for render-target attachments.
enum class CubeFace : std::int8_t {
  None = -1, // 2D attachment
  PositiveX = 0,
  NegativeX = 1,
  PositiveY = 2,
  NegativeY = 3,
  PositiveZ = 4,
  NegativeZ = 5,
};

/// One render-target attachment: a texture level, plus the cube face
/// when the texture is a cubemap or the layer when it is a Tex2DArray.
/// mipLevel addresses a level the texture holds ([0, its mip count));
/// face is one of the six named faces for a cubemap and None otherwise.
struct RenderTargetAttachment final {
  DeviceTextureHandle texture{};
  CubeFace face = CubeFace::None;
  std::int32_t layer = 0; // Tex2DArray: target layer; others require 0
  std::int32_t mipLevel = 0;
};

inline constexpr std::size_t kMaxColorAttachments = 4U;

/// The formats of a render target's attachments: each colour's, in
/// attachment order, and the depth's when it has one. Entries past
/// colorCount stay at their default, so two equal sets compare equal.
struct TargetFormats final {
  std::size_t colorCount = 0U;
  std::array<TextureFormat, kMaxColorAttachments> colors{};
  bool hasDepth = false;
  TextureFormat depth = TextureFormat::Depth24;

  friend constexpr bool operator==(const TargetFormats &,
                                   const TargetFormats &) = default;
};

/// Creation parameters for a render target. Attachments are fixed for
/// the target's lifetime; completeness is validated at creation and
/// creation fails (invalid handle, counted as a dropped operation) when
/// the combination is unsupported: an attachment outside its texture's
/// mip or face range, or attachments whose addressed levels differ in
/// extent, never reach the backend. Depth-only targets are valid
/// (shadow maps).
struct RenderTargetDesc final {
  std::size_t colorCount = 0U;
  RenderTargetAttachment colors[kMaxColorAttachments] = {};
  RenderTargetAttachment depth{};
  // The first pass that binds the target writes every texel of every
  // attachment (a whole-target clear or draw, as each face of a bake
  // does), so the device need not give it defined contents at creation,
  // which costs a pass of the frame's bounded number.
  bool firstPassWritesAll = false;
};

// --- Pipeline state -------------------------------------------------------

/// Depth-test intent for subsequent draws.
enum class DepthTest : std::uint8_t {
  Disabled = 0,
  Less = 1,
  LessEqual = 2,
  // Every fragment passes but depth still WRITES (Disabled also turns
  // depth writes off on GL); the depth-seed copy pass depends on it.
  Always = 3,
};

/// Blend intent for subsequent draws.
enum class BlendMode : std::uint8_t {
  Disabled = 0,
  Alpha = 1,    // src-alpha / one-minus-src-alpha
  Additive = 2, // src-alpha / one: light added to what is behind
  // one / one-minus-src-alpha: the source colour is already scaled by
  // its coverage, so one state composes glows and soft edges.
  Premultiplied = 3,
  Multiply = 4, // dst-colour / zero: the source tints what is behind
  // src-alpha / one-minus-src-alpha on the colour, and the destination's
  // alpha kept: a decal covers the G-buffer albedo's colour by its
  // opacity and leaves the metallic its alpha holds.
  AlphaColorOnly = 5,
};

/// Face-culling intent for subsequent draws, naming a mesh's own sides: its
/// front faces wind as set_front_face says.
enum class CullMode : std::uint8_t {
  None = 0,
  Back = 1,
  Front = 2, // draws back faces alone: an inverted-hull outline
};

/// Which way front faces wind in normalized device coordinates (y up).
enum class FrontFace : std::uint8_t {
  CounterClockwise = 0, // as meshes are made
  Clockwise = 1,        // as a model matrix that mirrors turns them
};

/// Stencil comparison: a fragment passes when (reference & readMask)
/// compares to (stored & readMask) as named, with the reference on the
/// left, so Less passes where the reference is below the stored value.
enum class StencilTest : std::uint8_t {
  Disabled = 0, // no test and no stencil write
  Always = 1,
  Never = 2,
  Equal = 3,
  NotEqual = 4,
  Less = 5,
  LessEqual = 6,
  Greater = 7,
  GreaterEqual = 8,
};

/// What a stencil outcome writes into the stored value.
enum class StencilOp : std::uint8_t {
  Keep = 0,
  Zero = 1,
  Replace = 2, // the reference
  IncrementClamp = 3,
  DecrementClamp = 4,
  IncrementWrap = 5,
  DecrementWrap = 6,
  Invert = 7,
};

/// Stencil test and writes for subsequent draws, the same for front and
/// back faces. A draw tests stencil only into a target whose depth
/// attachment is Depth24Stencil8 (caps.stencil); writes cover all eight
/// bits, since not every backend has a write mask.
struct StencilState final {
  StencilTest test = StencilTest::Disabled;
  std::uint8_t reference = 0U;
  std::uint8_t readMask = 0xFFU;
  StencilOp stencilFail = StencilOp::Keep;
  StencilOp depthFail = StencilOp::Keep; // stencil passed, depth failed
  StencilOp pass = StencilOp::Keep;      // both passed

  friend constexpr bool operator==(const StencilState &,
                                   const StencilState &) = default;
};

/// Whole render state applied at pass boundaries; every field is applied
/// on each call so passes cannot inherit stale state from one another.
struct RenderState final {
  DepthTest depthTest = DepthTest::Disabled;
  bool depthWrite = true;
  BlendMode blend = BlendMode::Disabled;
  CullMode cull = CullMode::None;
  // Color-channel write mask; false renders depth-only into a color
  // target (the deferred path's depth-seed pass). After the fields above
  // so existing positional initializers keep their meaning.
  bool colorWrite = true;
  StencilState stencil{};

  friend constexpr bool operator==(const RenderState &,
                                   const RenderState &) = default;
};

/// A pixel rectangle in the bound target, with the top-left origin
/// set_viewport uses. Zero width or height means no scissor.
struct ScissorRect final {
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::int32_t width = 0;
  std::int32_t height = 0;
};

/// Clear-operation selector; values combine bitwise.
enum class ClearFlags : std::uint8_t {
  Color = 1U << 0U,
  Depth = 1U << 1U,
  ColorDepth = (1U << 0U) | (1U << 1U),
  Stencil = 1U << 2U, // to zero; needs a Depth24Stencil8 attachment
  All = (1U << 0U) | (1U << 1U) | (1U << 2U),
};

/// Geometry primitive interpretation for non-indexed draws.
enum class PrimitiveTopology : std::uint8_t {
  Triangles = 0,
  Lines = 1,
};

// --- Capabilities ---------------------------------------------------------

/// Optional-feature contract. A false flag means the feature's operations
/// report failure or are dropped; callers gate through these flags rather
/// than probing backend identity.
struct DeviceCaps final {
  // Whether what is drawn reaches a picture. false on the null device,
  // which takes every call and shows nothing: what only a picture would
  // miss, such as shaders that were never cooked, is no error there.
  bool draws = true;
  bool instancing = false;      // draw_indexed_instanced + instance streams
  bool timestampQueries = false;
  bool cookedPrograms = false;  // create_program_binary from cooked shaders
  // Fragment sampler units the device actually supports; passes whose
  // unit map exceeds this must fall back (the deferred+IBL vocabulary
  // tops out at unit 15, inside WebGL2's
  // 16-unit floor and DXBC's 16-register cap).
  std::uint16_t maxTextureSamplers = 16U;
  // Largest width or height a 2-D texture may have; create_texture
  // refuses anything past it. A table whose size follows the drawable —
  // the tiled-culling lookup — lays itself out against this so a large
  // drawable wraps onto more rows instead of failing to exist. The
  // default is the D3D11/12 limit, the smallest among the desktop APIs.
  std::int32_t maxTextureDimension = 16384;
  // Textures the device can hold at once, the engine's own render targets
  // included; 0 means the backend keeps no fixed table. A loader asks
  // texture_slots_free before it decodes a file, so a full table refuses
  // the texture with one diagnostic instead of after the upload.
  std::uint32_t maxTextures = 0U;
  // Layered 2-D textures (TextureKind::Tex2DArray). false means
  // create_texture refuses every array descriptor; nothing the renderer
  // draws needs one (the shadow sets are 2-D atlases). bgfx reports none
  // under Emscripten, even on a WebGL2 context.
  bool textureArrays = true;
  // Clip-space depth convention: false = OpenGL [-1, 1], true =
  // Vulkan/Metal/D3D [0, 1]. Every projection matrix the engine builds
  // must honor this or world geometry depth-clips away.
  bool depthZeroToOne = false;
  // Compute programs, storage buffers, storage images and dispatch (the
  // compute entries below). false on WebGL2, which has no compute stage,
  // and on the null device, which runs nothing.
  bool compute = false;
  // draw_indexed_indirect and IndirectArgs storage buffers: draws whose
  // arguments a dispatch wrote. Implies compute; false where compute is.
  bool drawIndirect = false;
  // Render-target texture origin: true = bottom-left (OpenGL family),
  // false = top-left. Consumers sampling engine render targets outside
  // the pass list (the editor viewport image) flip V accordingly.
  bool textureOriginBottomLeft = true;
  // Depth24Stencil8 textures and stencil state. false means
  // create_texture refuses the format and apply_render_state drops a
  // stencil test.
  bool stencil = false;
  // Passes one frame may open; 0 means the device sets no bound. A pass
  // past it is dropped and counted, and draws nothing, so the renderer's
  // worst frame must stay inside it, as
  // engine_integration_frame_pass_budget_gpu holds it.
  std::uint32_t maxFramePasses = 0U;
};

/// How a dispatch or draw may touch a storage buffer or image it binds.
enum class StorageAccess : std::uint8_t {
  Read = 0,
  Write = 1,
  ReadWrite = 2,
};

/// Who writes a storage buffer, fixed at creation. The two never mix: a
/// buffer the GPU writes lives where only the GPU can reach it, as
/// Direct3D 12 and Vulkan place unordered-access memory.
enum class StorageBufferUse : std::uint8_t {
  // The CPU fills it, at creation and through update_storage_buffer; a
  // dispatch or draw only reads it.
  CpuWritten = 0,
  // A dispatch writes it and the CPU never does. Its contents are
  // undefined until a dispatch writes them.
  GpuWritten = 1,
  // A dispatch writes draw arguments into it, kIndirectDrawElements per
  // draw, and draw_indexed_indirect reads them (caps.drawIndirect). Like
  // GpuWritten, the CPU never writes it.
  IndirectArgs = 2,
  // The CPU fills it as a CpuWritten buffer, kInstanceElements per
  // instance; a dispatch reads it, and draw_instances_indirect draws it as
  // its draws' instance stream.
  Instances = 3,
  // A dispatch reads and writes it as 32-bit unsigned words, four to an
  // element, atomics included (a shader's `BUFFER_RW(name, uint, unit)`),
  // and a draw's stages read it the same way (`BUFFER_RO`): a counter a
  // dispatch appends to, and the list it appends. Like GpuWritten, the CPU
  // never writes it, and its words are undefined until a dispatch writes
  // them.
  GpuWords = 4,
};

/// Bytes in one storage buffer element: a vec4 of 32-bit floats, the one
/// element type every compute backend reads and writes alike.
inline constexpr std::uint32_t kStorageElementBytes = 16U;

/// Elements of an IndirectArgs buffer one indexed draw takes: a uvec4 of
/// index count, instance count, first index and base vertex, then one
/// whose x is the first instance. The first index and base vertex count
/// from the start of the geometry's own index and vertex buffers. A
/// dispatch writes them as uvec4s itself: bgfx_compute.sh's
/// drawIndexedIndirect adds a base only the OpenGL backend sets.
inline constexpr std::uint32_t kIndirectDrawElements = 2U;

/// Elements of an Instances buffer one instance takes: the four columns
/// of its model matrix, the InstanceModel0 to InstanceModel3 attributes,
/// then its InstanceParams, the per-instance stream an instanced program
/// reads. A dispatch reads instance i's columns at elements 5i to 5i + 3.
inline constexpr std::uint32_t kInstanceElements = 5U;

/// The device calls one more draw may add, across every pass that draws
/// it: binds, parameter uploads and the draw itself
/// (DeviceDebugStats::frameBinds and the rest). Every call into this table
/// is indirect, which the renderer's hot path is allowed only within a
/// budget. A draw of its own material costs 28 calls on the forward path
/// and 31 on the deferred path (engine_integration_device_call_budget_gpu,
/// Windows, a GTX 980 on Vulkan, 2026-12-24), one short of the budget: the
/// second upload or bind added to every draw there shows as a failure.
inline constexpr std::uint32_t kDeviceCallsPerDrawBudget = 32U;

/// Counters for dropped invalid-handle/invalid-argument operations; a
/// nonzero droppedOperations after a frame indicates a contract violation
/// upstream (stale handle, bad descriptor) that the backend refused.
struct DeviceDebugStats final {
  std::uint64_t droppedOperations = 0U;
  /// The textures the device holds, render targets' included, and the
  /// bytes their storage takes in the format the device made each in
  /// (bgfx's own size for it, every face, layer and mip level): the
  /// engine's account of its texture memory, not a driver measurement.
  std::uint32_t liveTextures = 0U;
  std::uint64_t textureBytes = 0U;
  /// The buffers the device holds, storage buffers' included, and the
  /// bytes their GPU storage takes: an index buffer's from creation, a
  /// vertex buffer's once a geometry or instance stream realizes it, a
  /// stream buffer's never, since its data is copied per draw. The engine's
  /// account, not a driver measurement.
  std::uint32_t liveBuffers = 0U;
  std::uint64_t bufferBytes = 0U;
  /// The GPU memory in use as the driver last measured it, once a frame,
  /// and how much there is to use: this process's own on Vulkan and
  /// Direct3D 12, every program's on Direct3D 11, which only an NVIDIA
  /// driver answers for. Both 0 where the driver does not say, as on
  /// OpenGL and Metal.
  std::uint64_t driverMemoryBytes = 0U;
  std::uint64_t driverMemoryBudgetBytes = 0U;
  /// Passes the last finished frame opened (its render-target binds and
  /// compute passes), and the most any frame has opened since the device
  /// started: caps.maxFramePasses bounds both.
  std::uint32_t framePasses = 0U;
  std::uint32_t peakFramePasses = 0U;
  /// Draws whose stream-access vertex or instance data was handed to the
  /// backend as per-draw transient data rather than a shared buffer
  /// update, so every batch in a frame draws its own upload.
  std::uint64_t transientStreamUploads = 0U;
  /// The calls through this table the last finished frame made that its
  /// draws pay for, refused ones included: program and texture binds,
  /// parameter uploads (set_param_*), and draws. Each is an indirect call;
  /// kDeviceCallsPerDrawBudget bounds what one more draw adds.
  std::uint32_t frameBinds = 0U;
  std::uint32_t frameParamUploads = 0U;
  std::uint32_t frameDraws = 0U;
  /// The distinct pipeline keys (pipeline_key.h) the last finished frame's
  /// draws used: the pipeline objects a backend that builds them would
  /// have needed for it. Counts up to kMaxFramePipelineKeys, and holds
  /// there when a frame uses more.
  std::uint32_t framePipelines = 0U;
  /// The pipelines the backend created since the device started: those the
  /// driver was handed the compiled form of, which an earlier run had kept
  /// (r_pipeline_cache), and those it had to compile. Only what bgfx asks
  /// about is counted: the draws' on Vulkan, the dispatches' too on Direct3D
  /// 12, a program each on OpenGL, and none on Direct3D 11 or Metal.
  std::uint32_t pipelinesReused = 0U;
  std::uint32_t pipelinesCompiled = 0U;
};

/// The distinct pipeline keys one frame's count holds: four for each of the
/// 512 programs a device holds, more states and targets than a frame draws
/// one program with.
inline constexpr std::uint32_t kMaxFramePipelineKeys = 2048U;

/// Function table over the active backend; null entries mean the entry is
/// unavailable (partial tables appear in tests; production backends fill
/// every entry and express optional features through caps).
struct RenderDevice final {
  DeviceCaps caps{};
  /// The backend behind this table, for log lines that name it ("null",
  /// "bgfx/Vulkan").
  char name[32] = "unknown";

  // Buffers. Creation returns an invalid handle on failure (logged).
  DeviceBufferHandle (*create_buffer)(const BufferDesc &desc) noexcept =
      nullptr;
  // Re-specifies the buffer's full contents (storage may be reallocated).
  void (*update_buffer)(DeviceBufferHandle buffer, const void *data,
                        std::ptrdiff_t sizeBytes) noexcept = nullptr;
  // Overwrites a prefix of the existing storage without reallocation.
  void (*update_buffer_range)(DeviceBufferHandle buffer, const void *data,
                              std::ptrdiff_t sizeBytes) noexcept = nullptr;
  void (*destroy_buffer)(DeviceBufferHandle buffer) noexcept = nullptr;

  // Textures.
  DeviceTextureHandle (*create_texture)(const TextureDesc &desc) noexcept =
      nullptr;
  // Level-0 upload anchored at the top-left texel; width/height must not
  // exceed the creation shape (equal for a full re-upload, smaller for a
  // partial row/column update such as the tile-light table).
  void (*update_texture)(DeviceTextureHandle texture, const void *pixels,
                         std::int32_t width,
                         std::int32_t height) noexcept = nullptr;
  void (*destroy_texture)(DeviceTextureHandle texture) noexcept = nullptr;
  // Textures create_texture can still make before the table is full, when
  // caps.maxTextures is nonzero; null when the backend keeps no table.
  std::uint32_t (*texture_slots_free)() noexcept = nullptr;
  // Makes the texture readable by shader samplers pointed at `slot`
  // (see set_param_i32 for sampler-to-slot assignment). An invalid
  // handle unbinds the slot.
  void (*bind_texture_slot)(std::uint32_t slot,
                            DeviceTextureHandle texture) noexcept = nullptr;

  // Links a program from cooked shader binaries: opaque
  // backend-cooked bytes in, program handle out. Requires
  // caps.cookedPrograms; source-compiling backends leave it null.
  DeviceProgramHandle (*create_program_binary)(
      const void *vertexData, std::ptrdiff_t vertexSize,
      const void *fragmentData, std::ptrdiff_t fragmentSize) noexcept =
      nullptr;
  // Stable engine profile tag ("glsl", "essl", "spirv", "metal", "dx11",
  // "dxil") naming the cooked shader flavor this backend consumes; pairs
  // with caps.cookedPrograms.
  const char *(*cooked_program_profile)() noexcept = nullptr;
  // GLSL-family cooked binaries carry no embedded uniform table, and the
  // D3D ones (dx11, dxil) an incomplete one; when
  // this entry is set the loader passes the program's spirv siblings as
  // introspection sidecars alongside the consumable binaries.
  DeviceProgramHandle (*create_program_binary_introspected)(
      const void *vertexData, std::ptrdiff_t vertexSize,
      const void *fragmentData, std::ptrdiff_t fragmentSize,
      const void *vertexMeta, std::ptrdiff_t vertexMetaSize,
      const void *fragmentMeta, std::ptrdiff_t fragmentMetaSize) noexcept =
      nullptr;
  void (*destroy_program)(DeviceProgramHandle program) noexcept = nullptr;
  // Makes the program current for subsequent set_param_*/draw calls; an
  // invalid handle unbinds.
  void (*bind_program)(DeviceProgramHandle program) noexcept = nullptr;

  // Shader parameters. Resolution is per program link; setters are defined
  // no-ops for invalid params. A value belongs to the parameter's name:
  // every program that declares the name reads the last value set, whichever
  // program was bound then.
  ShaderParam (*shader_param)(DeviceProgramHandle program,
                              const char *name) noexcept = nullptr;
  void (*set_param_mat4)(ShaderParam param, const float *value) noexcept =
      nullptr;
  void (*set_param_mat3)(ShaderParam param, const float *value) noexcept =
      nullptr;
  void (*set_param_f32)(ShaderParam param, float value) noexcept = nullptr;
  void (*set_param_i32)(ShaderParam param, std::int32_t value) noexcept =
      nullptr;
  void (*set_param_vec2)(ShaderParam param, const float *value) noexcept =
      nullptr;
  void (*set_param_vec3)(ShaderParam param, const float *value) noexcept =
      nullptr;
  void (*set_param_vec4)(ShaderParam param, const float *value) noexcept =
      nullptr;
  // Array parameters: count contiguous vec4/mat4 elements into
  // the resolved array uniform; defined no-ops for invalid params.
  void (*set_param_vec4_array)(ShaderParam param, const float *values,
                               std::int32_t count) noexcept = nullptr;
  void (*set_param_mat4_array)(ShaderParam param, const float *values,
                               std::int32_t count) noexcept = nullptr;

  // Geometry.
  DeviceGeometryHandle (*create_geometry)(const GeometryDesc &desc) noexcept =
      nullptr;
  void (*destroy_geometry)(DeviceGeometryHandle geometry) noexcept = nullptr;
  // Attaches/replaces the geometry's per-instance vertex stream (layout
  // attributes advance once per instance). Requires caps.instancing.
  bool (*set_geometry_instance_stream)(DeviceGeometryHandle geometry,
                                       DeviceBufferHandle buffer,
                                       const VertexLayout &layout) noexcept =
      nullptr;

  // Draws (geometry selected per draw; invalid geometry drops the draw).
  // An indexed draw reads `indexCount` indices from `firstIndex`, a run of
  // the geometry's index buffer such as one section of a mesh; a run past
  // the buffer's end drops the draw.
  void (*draw)(DeviceGeometryHandle geometry, PrimitiveTopology topology,
               std::int32_t firstVertex,
               std::int32_t vertexCount) noexcept = nullptr;
  void (*draw_indexed)(DeviceGeometryHandle geometry, std::int32_t firstIndex,
                       std::int32_t indexCount) noexcept = nullptr;
  void (*draw_indexed_instanced)(DeviceGeometryHandle geometry,
                                 std::int32_t firstIndex,
                                 std::int32_t indexCount,
                                 std::int32_t instanceCount) noexcept = nullptr;
  // Draws `drawCount` indexed draws of `geometry`, each with the arguments
  // a dispatch wrote at draw firstDraw + i of `arguments`, an IndirectArgs
  // buffer (caps.drawIndirect). A draw whose instance count is zero draws
  // nothing, which is how a culling dispatch drops one. Every draw reads
  // the geometry's whole index buffer, its own run named by its
  // arguments. A stale geometry, a buffer of another use, or draws past
  // the buffer's end drop the call.
  void (*draw_indexed_indirect)(DeviceGeometryHandle geometry,
                                DeviceStorageBufferHandle arguments,
                                std::uint32_t firstDraw,
                                std::uint32_t drawCount) noexcept = nullptr;
  // draw_indexed_indirect's draws with `instances`, an Instances buffer,
  // as their instance stream: each draw's instances take their attributes
  // from the instance its arguments name as the first on, so a dispatch
  // that writes one draw per instance, of one instance or none, culls the
  // set with no CPU work per instance. An instances buffer of another use
  // or a stale one drops the call, as draw_indexed_indirect drops its own.
  void (*draw_instances_indirect)(DeviceGeometryHandle geometry,
                                  DeviceStorageBufferHandle instances,
                                  DeviceStorageBufferHandle arguments,
                                  std::uint32_t firstDraw,
                                  std::uint32_t drawCount) noexcept = nullptr;

  // Render targets.
  RenderTargetHandle (*create_render_target)(
      const RenderTargetDesc &desc) noexcept = nullptr;
  void (*destroy_render_target)(RenderTargetHandle target) noexcept = nullptr;
  // kBackBufferTarget selects the window back buffer.
  void (*bind_render_target)(RenderTargetHandle target) noexcept = nullptr;
  // Passes this frame may still open, when caps.maxFramePasses is nonzero;
  // null when the backend sets no bound. Work that can wait for another
  // frame asks first, so it never takes a pass the picture needs.
  std::uint32_t (*frame_passes_free)() noexcept = nullptr;
  // The formats of `target`'s attachments, as it was made with them; false
  // for the back buffer or a handle the device does not hold.
  bool (*target_formats)(RenderTargetHandle target,
                         TargetFormats *out) noexcept = nullptr;

  // State, viewport, clear.
  void (*apply_render_state)(const RenderState &state) noexcept = nullptr;
  // Which way the front faces of the draws after this call wind;
  // counter-clockwise until it says otherwise. It belongs to what is drawn
  // and not to the pass, so apply_render_state leaves it as it is: whoever
  // draws a mirrored mesh sets it for that draw and puts it back.
  void (*set_front_face)(FrontFace face) noexcept = nullptr;
  void (*set_viewport)(std::int32_t x, std::int32_t y, std::int32_t w,
                       std::int32_t h) noexcept = nullptr;
  // Clips what the current pass clears and draws after this call to
  // `rect` (in the coordinates set_viewport takes); a zero-area rect turns
  // the scissor off. What the pass recorded before keeps the scissor it
  // was recorded under. Binding a render target starts a pass unclipped.
  // A negative extent is dropped and counted.
  void (*set_scissor)(const ScissorRect &rect) noexcept = nullptr;
  void (*clear)(ClearFlags flags, float r, float g, float b,
                float a) noexcept = nullptr;

  // Compute (caps.compute). Production backends fill these entries even
  // without compute; each then refuses, so callers gate on the cap.
  //
  // Links a compute program from one cooked compute-stage binary. `meta`
  // is the stage's spirv sibling, donating the uniform table a glsl or
  // D3D binary lacks, as create_program_binary_introspected does; null
  // when the binary carries its own. The program binds with bind_program
  // and takes set_param_* as any other, but only dispatch runs it: a
  // draw with a compute program bound is dropped, as is a dispatch with
  // a draw program bound.
  DeviceProgramHandle (*create_compute_program_binary)(
      const void *data, std::ptrdiff_t size, const void *meta,
      std::ptrdiff_t metaSize) noexcept = nullptr;
  // A storage buffer of `elementCount` vec4 elements
  // (kStorageElementBytes each; a GpuWords buffer's hold four words)
  // written as `use` says. A CpuWritten or
  // Instances buffer starts as `initial` (elementCount * 4 floats) when
  // it is set and zeroed otherwise; a GpuWritten or IndirectArgs one takes
  // no `initial`, nor does a GpuWords one. Invalid handle (logged) for a
  // zero count, `initial` on a
  // buffer the GPU writes, an IndirectArgs count that is not a whole
  // number of draws, an Instances count that is not a whole number of
  // instances, either without caps.drawIndirect, or when the device
  // refuses it.
  DeviceStorageBufferHandle (*create_storage_buffer)(
      std::uint32_t elementCount, StorageBufferUse use,
      const float *initial) noexcept = nullptr;
  // Overwrites elements [firstElement, firstElement + elementCount) of a
  // CpuWritten or Instances buffer from `data` (4 floats per element); an
  // Instances buffer's range is whole instances. The write lands at the
  // start of the frame it is recorded in, before any of that frame's
  // dispatches and draws, so within one frame the last update to an
  // element wins. A buffer the GPU writes, a range past the end, or one
  // that splits an instance is dropped whole.
  void (*update_storage_buffer)(DeviceStorageBufferHandle buffer,
                                std::uint32_t firstElement, const float *data,
                                std::uint32_t elementCount) noexcept = nullptr;
  void (*destroy_storage_buffer)(DeviceStorageBufferHandle buffer) noexcept =
      nullptr;
  // Binds a storage buffer to `unit` for every following dispatch and
  // draw until the unit is rebound or the next bind_render_target, which
  // unbinds every unit; an invalid handle unbinds it. Write access to a
  // CpuWritten buffer is dropped. Units share the texture slots'
  // numbering, so a program must not read a sampler and a storage
  // resource from the same unit: such a submit is dropped.
  void (*bind_storage_buffer)(std::uint32_t unit,
                              DeviceStorageBufferHandle buffer,
                              StorageAccess access) noexcept = nullptr;
  // Binds mip `mip` of a texture created with TextureDesc::storage to
  // `unit`, as bind_storage_buffer binds a buffer.
  void (*bind_storage_image)(std::uint32_t unit, DeviceTextureHandle texture,
                             std::int32_t mip,
                             StorageAccess access) noexcept = nullptr;
  // Runs the bound compute program over groupsX x groupsY x groupsZ
  // thread groups with the staged parameters and the bound storage
  // resources. Dispatches form compute passes: the first dispatch after
  // a bind_render_target opens one, ordered after everything recorded
  // before it, and later dispatches join it in order. A draw or clear
  // recorded in a compute pass is dropped; bind a render target to leave
  // it. Writes are visible to every later dispatch and draw.
  void (*dispatch)(std::uint32_t groupsX, std::uint32_t groupsY,
                   std::uint32_t groupsZ) noexcept = nullptr;

  // GPU timestamp queries (caps.timestampQueries).
  DeviceQueryHandle (*create_timestamp_query)() noexcept = nullptr;
  void (*destroy_timestamp_query)(DeviceQueryHandle query) noexcept = nullptr;
  void (*write_timestamp)(DeviceQueryHandle query) noexcept = nullptr;
  bool (*timestamp_ready)(DeviceQueryHandle query) noexcept = nullptr;
  std::uint64_t (*timestamp_value)(DeviceQueryHandle query) noexcept = nullptr;

  // Says what the passes opened from here on are for: what a graphics
  // debugger's capture calls them, and what gpu_times counts their time
  // under. Holds until the next call or the frame's end, which puts the
  // default label back. Returns the label it replaces, so a caller can put
  // that back (GpuPassScope).
  GpuPassLabel (*label_passes)(const GpuPassLabel &label) noexcept = nullptr;
  // Turns the timers of the passes on, from the frame being recorded, or
  // off, as they start: they cost a little, so they run only while someone
  // reads them. Null, as gpu_times is, on a device that has none.
  void (*time_passes)(bool on) noexcept = nullptr;
  GpuTimes (*gpu_times)() noexcept = nullptr;

  // UI-backend escape hatch: the native texture id consumed by the UI
  // renderer running on the same backend (ImGui image binding), non-zero
  // for a live texture and 0 for a stale handle or none. Not part of the
  // engine rendering contract; nothing else may interpret it.
  std::uint64_t (*native_texture_id)(DeviceTextureHandle texture) noexcept =
      nullptr;

  // Dropped-operation diagnostics (stale handles, invalid descriptors).
  DeviceDebugStats (*debug_stats)() noexcept = nullptr;

  // True while recording a frame whose submission applies a swapchain
  // reset (a resize or a vsync change, issued by begin_frame). What such a
  // frame renders off screen has been seen not to land on Direct3D 12, so
  // a pass that renders once and keeps its result redraws it on a later
  // frame instead of keeping this one's.
  bool (*frame_applies_reset)() noexcept = nullptr;

  // Starts a frame: brings the swapchain to the window's current size and
  // to r_vsync, resetting it when either changed, before the frame binds
  // anything. The Game view's flush calls it first, so every pass of the
  // frame records against the back buffer it presents to. Null for a
  // device with no swapchain.
  void (*begin_frame)() noexcept = nullptr;

  // The size, in pixels, of the back buffer the frame being recorded
  // presents to: the window's size when begin_frame last ran. The Game view
  // and its present are sized to it, so a window that changes size later
  // in a frame cannot leave that frame drawing a new-size image into an
  // old-size back buffer.
  void (*back_buffer_size)(std::int32_t *width,
                           std::int32_t *height) noexcept = nullptr;
};

/// Whether the frame `dev` is recording is one a swapchain reset applies
/// to; false for a null device or one that does not report it. Work that
/// renders once and keeps its result waits for a later frame when true.
inline bool device_frame_applies_reset(const RenderDevice *dev) noexcept {
  return (dev != nullptr) && (dev->frame_applies_reset != nullptr) &&
         dev->frame_applies_reset();
}

/// Starts the frame on `dev` (RenderDevice::begin_frame); nothing for a
/// null device or one without a swapchain.
inline void device_begin_frame(const RenderDevice *dev) noexcept {
  if ((dev != nullptr) && (dev->begin_frame != nullptr)) {
    dev->begin_frame();
  }
}

/// Writes the size, in pixels, of the back buffer the frame `dev` is
/// recording presents to (RenderDevice::back_buffer_size). For a null
/// device, or one that does not report it, writes the window's drawable
/// size instead. Each output is at least 1, and either may be null.
/// Cannot fail; call it from the render thread while a frame is recorded.
void device_back_buffer_size(const RenderDevice *dev, std::int32_t *width,
                             std::int32_t *height) noexcept;

/// Initializes the owning system for render device.
bool initialize_render_device() noexcept;
/// Shuts down the owning system for render device.
void shutdown_render_device() noexcept;
/// Active device table, or nullptr before initialization.
const RenderDevice *render_device() noexcept;
/// Presents the completed frame through the active backend, which owns
/// the swapchain: the bgfx backend submits its frame and hands it to the
/// display before this returns, so it is not a frame late, and a frame
/// drawn before long work stays on screen through it. Vsync and drawable
/// size changes are applied by RenderDevice::begin_frame at the start of
/// the next frame. No-op before initialization.
void present_render_device() noexcept;

} // namespace engine::renderer
