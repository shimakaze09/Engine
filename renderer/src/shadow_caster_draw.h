// Declares the shadow-caster draw the directional, spot and point shadow
// passes share: choosing the program each caster needs (opaque, skinned,
// alpha-masked, skinned and masked), uploading its transform, pose, wind and
// mask, and drawing it; which casters reach a local light's map; and the
// cache keys of the directional cascades and the local maps, which hash what
// that draw reads, per map, so a cached map is reused only while it would
// redraw the same.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "engine/math/frustum.h"
#include "engine/math/mat4.h"
#include "engine/math/sphere.h"
#include "engine/math/vec3.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shadow_map.h"

namespace engine::renderer {

struct BackendState;
struct FrameFlushContext;
struct GpuMesh;
struct GpuMeshRegistry;
struct ShadowMapPrograms;
struct ShadowPrograms;

/// The shadow map a run of casters draws into.
struct ShadowCasterPass final {
  /// The light's view-projection of the map.
  math::Mat4 viewProjection = math::Mat4();
  /// Whether the map is a point light's face, which holds the distance from
  /// `lightPosition` as a share of `farPlane`, not a depth along an axis.
  bool point = false;
  math::Vec3 lightPosition = math::Vec3(0.0F, 0.0F, 0.0F);
  float farPlane = 1.0F;
  /// The wind's clock in seconds, the lit passes' own (FrameFlushContext),
  /// so that a plant's shadow sways with the plant.
  float timeSeconds = 0.0F;
};

/// Binds the plain program of `family`, the pass's own, and uploads what every
/// caster of the pass shares, whichever of the family's programs draws it: a
/// value belongs to its parameter's name. draw_shadow_caster wants this done.
void begin_shadow_casters(const RenderDevice *dev,
                          const ShadowMapPrograms &family,
                          const ShadowCasterPass &pass) noexcept;

/// Draws one caster into the bound shadow map as the lit passes draw it, by
/// its transform, its pose and the wind, with the program of the pass's
/// family it needs: a mask-mode material with an opacity mask casts through
/// the MASKED one (discarding below its cutoff, as the lit passes do), a
/// posed skinned mesh through the skinned one, both through the skinned
/// masked one. An unavailable program falls back to the next that fits, the
/// pose ahead of the mask. Leaves the plain program bound, and `programs`
/// naming the palette the device holds. Returns the triangles drawn.
std::uint32_t draw_shadow_caster(ShadowPrograms &programs,
                                 const RenderDevice *dev, const GpuMesh &mesh,
                                 const DrawCommand &command,
                                 const ShadowCasterPass &pass) noexcept;

/// What one frame's directional cascades would draw, cascade by cascade.
struct CascadeCacheKeys final {
  /// Two frames with equal keys draw identical maps into a cascade, so
  /// the pass reuses the cached one.
  std::array<std::uint64_t, kShadowCascadeCount> keys{};
  /// Whether a posed skinned caster reaches the cascade. Its pose changes
  /// every frame without changing the key, so such a cascade is drawn
  /// every frame and the others stay cached.
  std::array<bool, kShadowCascadeCount> animated{};
};

/// The keys of the cascades `matrices` place for `ctx`'s directional
/// light, drawn through `family`. A cascade's key covers those programs,
/// which a shader reload replaces, the light, its matrix and, per caster
/// in the light's culling mask that reaches it (cascade_caster_frustum),
/// the caster's identity and transform, the wind that bends it at the
/// frame's time, and what draw_shadow_caster resolves for it now: the
/// geometry its mesh handle finds in the registry and, for a masked caster,
/// the mask texture, cutoff and UV transform. A caster that resolves to no
/// geometry yet keys every cascade, so the frame its geometry arrives
/// redraws the ones it reaches. A caster that moves changes only the keys
/// of the cascades it reaches before or after. With `castingSets`, the GPU
/// instance sets that cast into the cascades, a kPassSetInstance draw is
/// not a caster and every cascade's key folds each set's key and content
/// hash instead. Allocates nothing.
CascadeCacheKeys directional_cascade_cache_keys(
    const FrameFlushContext &ctx, const ShadowMapPrograms &family,
    const std::array<math::Mat4, kShadowCascadeCount> &matrices,
    const InstanceSetList *castingSets) noexcept;

/// The space a spot map or one point face covers: the map's frustum
/// (shadow_caster_frustum), cut to the light's range. A caster beyond the
/// range shadows nothing the light reaches, and render prep keeps a caster
/// the camera culls exactly when its box meets a shadowed light's range,
/// so every view finds the same casters reaching a local map.
struct LocalShadowVolume final {
  math::Frustum frustum{};
  math::Sphere range{};
  /// The light's culling mask: a caster on none of its layers is not in
  /// the light's map, as it is not lit by it.
  std::uint32_t layers = 0xFFFFFFFFU;
};

/// Whether `command` is on a layer of `mask`, a light's culling mask: a
/// caster outside it casts none of that light's shadow.
inline bool caster_in_light_mask(const DrawCommand &command,
                                 std::uint32_t mask) noexcept {
  return (command.layers & mask) != 0U;
}

/// Whether `command` is in `volume`'s light mask and its box
/// (draw_world_bounds) meets both the frustum and the range of `volume`.
bool local_caster_reaches(const LocalShadowVolume &volume, const GpuMesh &mesh,
                          const DrawCommand &command) noexcept;

/// What a local map would draw now.
struct LocalShadowCacheKey final {
  /// Equal keys draw identical maps, from any view, so the map is reused.
  std::uint64_t key = 0U;
  /// A posed skinned caster reaches the map: its pose changes without
  /// changing the key, so the map is drawn every frame.
  bool animated = false;
};

/// The key of the local map `pass` draws over `volume` through `family`:
/// those programs, the pass's matrix, light position and far plane and, per
/// caster reaching the volume or resolving to no geometry yet, what
/// directional_cascade_cache_keys hashes of it, but its sort key without the
/// view's depth. The casters are combined in an order-independent sum, so
/// two views that list them in different orders, or one in its camera list
/// and the other in its auxiliary list, find the same key. With
/// `castingSets`, the GPU instance sets that cast into the map, a
/// kPassSetInstance draw is not a caster and the key folds the key and
/// content hash of each set casting on one of the volume's layers instead.
/// Allocates nothing.
LocalShadowCacheKey local_shadow_cache_key(
    const FrameFlushContext &ctx, const ShadowMapPrograms &family,
    const ShadowCasterPass &pass, const LocalShadowVolume &volume,
    const InstanceSetList *castingSets) noexcept;

} // namespace engine::renderer
