// Declares the shadow-caster draw the directional, spot and point shadow
// passes share: choosing the program each caster needs (opaque, skinned,
// alpha-masked, skinned and masked), uploading its transforms and mask, and
// drawing it; and the directional cascades' cache keys, which hash what
// that draw reads, per cascade, so a cached map is reused only while it
// would redraw the same.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shadow_map.h"

namespace engine::renderer {

struct BackendState;
struct FrameFlushContext;
struct GpuMesh;
struct GpuMeshRegistry;

/// The shadow target one caster draws into.
struct ShadowCasterPass final {
  /// Light view-projection of the target. Directional and spot passes fold
  /// the model matrix into it per caster; the point pass uploads the two
  /// apart, since its fragment stage measures the world-space distance.
  math::Mat4 viewProjection = math::Mat4();
  bool point = false;
  /// Point pass only: the light position and far plane the distance is
  /// normalized against.
  math::Vec3 lightPosition = math::Vec3(0.0F, 0.0F, 0.0F);
  float farPlane = 1.0F;
  /// The program the pass keeps bound for plain casters; a caster drawn
  /// through another program rebinds it afterwards.
  DeviceProgramHandle baseProgram = kInvalidDeviceProgram;
};

/// Draws one caster into the bound shadow target with the program it
/// needs: a mask-mode material with an opacity mask casts through the
/// MASKED program (discarding below its cutoff, as the lit passes do), a
/// posed skinned mesh through the skinned one, both through the skinned
/// masked one. An unavailable program falls back to the next that fits,
/// the pose ahead of the mask. Returns the triangles drawn.
std::uint32_t draw_shadow_caster(BackendState &backend, const RenderDevice *dev,
                                 const GpuMesh &mesh,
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
/// light. A cascade's key covers the light, its matrix and, per caster
/// that reaches it (cascade_caster_frustum), the caster's identity and
/// transform and what draw_shadow_caster resolves for it now: the geometry
/// its mesh handle finds in the registry and, for a masked caster, the
/// mask texture, cutoff and UV transform. A caster that resolves to no
/// geometry yet keys every cascade, so the frame its geometry arrives
/// redraws the ones it reaches. A caster that moves changes only the keys
/// of the cascades it reaches before or after. Allocates nothing.
CascadeCacheKeys directional_cascade_cache_keys(
    const FrameFlushContext &ctx,
    const std::array<math::Mat4, kShadowCascadeCount> &matrices) noexcept;

} // namespace engine::renderer
