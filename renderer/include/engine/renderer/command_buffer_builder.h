// The draw list the renderer consumes: mesh handles, the sort key and pass
// mask of each draw command, the fixed-capacity builder that collects and
// sorts them, and the instancing batches cut from the sorted list.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "engine/math/aabb.h"
#include "engine/math/mat4.h"
#include "engine/math/world_component_types.h"
#include "engine/renderer/material.h"

namespace engine::renderer {

/// Opaque id of an uploaded GPU mesh (0 = invalid).
struct MeshHandle final {
  std::uint32_t id = 0U;

  friend constexpr bool operator==(const MeshHandle &,
                                   const MeshHandle &) = default;
};

inline constexpr MeshHandle kInvalidMeshHandle{};

// GPU skinning: per-entity bone palettes uploaded once per frame and
// referenced by DrawCommand::skinPalette. One palette fits the 128-joint
// skeleton budget inside the 16 KiB uniform-block size every supported
// backend guarantees. A frame holds one palette per animation component a
// World can hold (checked where palettes are handed out), so no animated
// character goes unposed for want of a slot.
inline constexpr std::size_t kMaxSkinPalettes = 256U;
inline constexpr std::size_t kMaxSkinPaletteJoints = 128U;
inline constexpr std::uint32_t kInvalidSkinPalette = 0xFFFFFFFFU;

/// One entity's skinning matrices (model-space pose times inverse bind).
struct SkinPalette final {
  std::array<math::Mat4, kMaxSkinPaletteJoints> joints{};
  std::uint32_t jointCount = 0U;
};

// Instancing-ready sort key.
// Bit layout (MSB→LSB):
//   transparent:1 | shadingModel:7 | texture:20 | mesh:20 | depth:16
// Opaque (transparent=0) sorts front-to-back (smaller depth first).
// Transparent (transparent=1) sorts back-to-front (larger depth first).
struct DrawKey final {
  std::uint64_t value = 0U;
};

// The layout above, once: render prep composes a key from these, the
// builder sorts by them, and the flush partitions draws by them.
inline constexpr std::uint64_t kDrawKeyTransparentBit = 1ULL << 63U;
inline constexpr unsigned int kDrawKeyShadingModelShift = 56U;
inline constexpr std::uint64_t kDrawKeyShadingModelMask = 0x7FULL;
inline constexpr unsigned int kDrawKeyTextureShift = 36U;
inline constexpr std::uint64_t kDrawKeyTextureMask = 0xFFFFFULL;
inline constexpr unsigned int kDrawKeyMeshShift = 16U;
inline constexpr std::uint64_t kDrawKeyMeshMask = 0xFFFFFULL;
inline constexpr std::uint64_t kDrawKeyDepthMask = 0xFFFFULL;

/// Whether a key's draw belongs to the transparent half.
constexpr bool draw_key_is_transparent(const DrawKey &key) noexcept {
  return (key.value & kDrawKeyTransparentBit) != 0U;
}

/// The program id a key selects (material_program_id): a shading model's
/// own value for the presets, and a registered program's id past them. A
/// key can carry an id no program was registered for, so a reader checks it
/// (shading_program_id_is_addressable, then the program's table) rather than
/// casting it to a ShadingModel.
constexpr std::uint8_t draw_key_shading_model(const DrawKey &key) noexcept {
  return static_cast<std::uint8_t>((key.value >> kDrawKeyShadingModelShift) &
                                   kDrawKeyShadingModelMask);
}

/// A key's shading field packed for composition, naming program
/// `programId` (material_program_id).
constexpr std::uint64_t
draw_key_shading_program_bits(std::uint8_t programId) noexcept {
  return (static_cast<std::uint64_t>(programId) & kDrawKeyShadingModelMask)
         << kDrawKeyShadingModelShift;
}

/// A key's shading field for a preset shading model.
constexpr std::uint64_t
draw_key_shading_model_bits(ShadingModel model) noexcept {
  return draw_key_shading_program_bits(shading_program_id(model));
}

/// The state bits a key carries above its depth, which is what decides
/// whether two draws can share one instanced batch.
constexpr std::uint64_t draw_key_state_bits(const DrawKey &key) noexcept {
  return key.value & ~kDrawKeyDepthMask;
}

/// A key's quantized depth.
constexpr std::uint64_t draw_key_depth(const DrawKey &key) noexcept {
  return key.value & kDrawKeyDepthMask;
}

/// Which passes a draw command feeds. Camera-visible commands
/// carry kPassCamera in the main list; commands render prep culled for
/// the camera but that a shadow sweep or a capture camera can see travel
/// in the auxiliary list with the passes that want them.
inline constexpr std::uint16_t kPassCamera = 1U;
inline constexpr std::uint16_t kPassShadowCaster = 2U;
/// Bit for scene capture `i` is kPassCaptureBase << i.
inline constexpr std::uint16_t kPassCaptureBase = 4U;
/// The eight scene-capture bits together.
inline constexpr std::uint16_t kPassCaptureMask = 0x03FCU;
/// A reflection probe's capture sphere reaches the draw (bit 10, above the
/// capture bits).
inline constexpr std::uint16_t kPassReflectionProbe = 1024U;
/// The draw moved since its view's previous frame, and
/// DrawCommand::previousModelMatrix holds where it was then: the velocity
/// pass draws it (bit 11). Without the bit a draw's motion is its view's
/// camera motion alone.
inline constexpr std::uint16_t kPassVelocity = 2048U;
/// A camera draw that casts no shadow: the shadow passes, which take every
/// camera draw as a caster, skip it (bit 12). Auxiliary draws cast only
/// under kPassShadowCaster, so they never carry it.
inline constexpr std::uint16_t kPassNoShadow = 4096U;
/// A draw on one of its view's overlay layers (math::CameraComponent's
/// overlayMask): the overlay pass draws it over the finished image, and no
/// other pass does. It travels in the auxiliary list, without kPassCamera
/// (bit 13).
inline constexpr std::uint16_t kPassOverlay = 8192U;
/// A caster that a GPU instance set (instance_set.h) also casts: the
/// directional cascades cull and draw the set and skip this draw, while
/// local shadows, probes and captures still take it (bit 14).
inline constexpr std::uint16_t kPassSetInstance = 16384U;

// Field order is cache-conscious: sort key, hot per-draw identity, and
// material are first. The matrices are appended last because each is
// read once per draw call after the mesh/material state has been set.
struct DrawCommand final {
  DrawKey sortKey{};
  std::uint32_t entity = 0U;
  MeshHandle mesh = kInvalidMeshHandle;
  /// The section of the mesh the draw covers (GpuMesh::sections), drawn
  /// with `material`, the material of the section's slot.
  std::uint8_t section = 0U;
  Material material{};
  float foliageWindStrength = 0.0F;
  float foliageWindFrequency = 1.0F;
  float foliageWindPhase = 0.0F;
  std::uint32_t foliageLodIndex = 0U;
  std::uint32_t skinPalette = kInvalidSkinPalette;
  std::uint16_t passMask = kPassCamera;
  /// The render layers the draw is on (math::MeshComponent's layers): an
  /// offscreen view draws it only when they share a bit with its culling
  /// mask, and a light only when they share a bit with its culling mask.
  std::uint32_t layers = math::kRenderLayersAll;
  /// Whether shadow maps darken the draw (math::MeshComponent's
  /// receiveShadows). Off, it is lit as if no caster stood between it and
  /// any light.
  bool receiveShadows = true;
  /// Whether `modelMatrix` draws the mesh as its mirror image
  /// (math::mirrors), whose front faces wind the other way round:
  /// CommandBufferBuilder::submit sets it, and the draw tells the device.
  bool mirrored = false;
  math::Mat4 modelMatrix = math::Mat4();
  /// The model matrix the view drew this draw with a frame before; read
  /// only under kPassVelocity.
  math::Mat4 previousModelMatrix = math::Mat4();
};

/// A draw's world-space box: its mesh's local box (`localCenter`,
/// `localHalf`) under `modelMatrix`, widened by the most foliage wind
/// moves a vertex in world space; the vertex stages sway x by up to
/// `windStrength` and z by 0.35 of it. Render prep culls by this box and
/// the shadow passes do, so both see the same one. Conservative: it never
/// excludes a vertex the draw can reach.
inline void draw_world_bounds(const math::Mat4 &modelMatrix,
                              const math::Vec3 &localCenter,
                              const math::Vec3 &localHalf, float windStrength,
                              math::Vec3 *center, math::Vec3 *half) noexcept {
  math::transform_aabb(modelMatrix, localCenter, localHalf, center, half);
  const float sway = (windStrength < 0.0F) ? -windStrength : windStrength;
  *half = math::Vec3(half->x + sway, half->y, half->z + (0.35F * sway));
}

/// Read-only span over sorted draw commands.
struct CommandBufferView final {
  const DrawCommand *data = nullptr;
  std::uint32_t count = 0U;
};

/// Fixed-capacity draw-command collector; sort before backend flush.
class CommandBufferBuilder final {
public:
  static constexpr std::size_t kMaxDrawCommands = 16384U;

  /// Resets this object back to its reusable empty state.
  void reset() noexcept;
  /// Adds a copy of `command`, its `mirrored` worked out from its model
  /// matrix; false, adding nothing, when the buffer is full.
  bool submit(const DrawCommand &command) noexcept;
  /// Sorts by DrawKey (opaque front-to-back, transparent back-to-front).
  void sort_by_key() noexcept;
  /// Number of submitted commands.
  std::size_t command_count() const noexcept;
  /// Read-only view of the current commands.
  CommandBufferView view() const noexcept;

private:
  std::array<DrawCommand, kMaxDrawCommands> m_commands =
      std::array<DrawCommand, kMaxDrawCommands>();
  std::size_t m_commandCount = 0U;
};

/// Contiguous run of commands sharing one mesh (instancing batch).
struct StaticMeshBatch final {
  std::uint32_t first = 0U;
  std::uint32_t count = 0U;
};

/// Builds the requested runtime data for static mesh batches.
std::size_t build_static_mesh_batches(CommandBufferView commandBufferView,
                                      std::size_t start, std::size_t end,
                                      StaticMeshBatch *batches,
                                      std::size_t batchCapacity) noexcept;

struct GpuMeshRegistry;

} // namespace engine::renderer
