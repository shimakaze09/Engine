// Reflection probes: points where the scene is captured into a cubemap and
// baked into an image-based light for the cameras inside each probe's box.
#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/math/vec3.h"
#include "engine/math/world_component_types.h"
#include "engine/renderer/render_view.h"

namespace engine::renderer {

// Reflection probes: the scene captured into a cubemap at a point and
// baked into an image-based-light environment. A view whose camera is
// inside a probe's box is lit by that probe instead of the sky. When boxes
// overlap, the one with the smaller volume wins, then the lower index.
inline constexpr std::size_t kMaxReflectionProbes = 8U;

/// One reflection probe for the coming frames: where it captures the scene,
/// the box of camera positions it lights, and how its light is sampled.
struct ReflectionProbeRequest final {
  /// Stable identity (the probe entity's persistent id). A probe keeps its
  /// bake while other probes come and go around it.
  std::uint64_t id = 0U;
  math::Vec3 position{};
  /// World-axis-aligned bounds of the probe's box: the camera positions it
  /// lights, and the walls box projection reflects against.
  math::Vec3 boxMin{};
  math::Vec3 boxMax{};
  /// Far plane of the capture. Geometry beyond it is not captured, and
  /// the sky shows through there instead.
  float captureDistance = 10.0F;
  /// Scales the diffuse and specular light the probe gives.
  float intensity = 1.0F;
  /// Parallax-corrects reflections against the box, for a probe that
  /// fills a room.
  bool boxProjection = false;
  /// Cube face size of the capture and its specular prefilter chain, the
  /// chain's length (one roughness step per level), and the diffuse
  /// irradiance face size. Normalized like ReflectionProbeBakeSettings.
  std::uint32_t faceSize = 128U;
  std::uint32_t mipLevels = 5U;
  std::uint32_t irradianceFaceSize = 32U;
  /// The render layers the probe captures (math::ReflectionProbeComponent's
  /// cullingMask): a mesh on none of them is left out of its bake.
  std::uint32_t cullingMask = math::kRenderLayersAll;
};

/// Stores up to kMaxReflectionProbes probes for the coming flushes. More
/// than that are dropped with a warning; count 0 removes every probe. A
/// probe is captured again when its request, the sky or the requested bake
/// generation changes, so resending the same probes every frame bakes
/// nothing new.
void set_reflection_probe_requests(const ReflectionProbeRequest *requests,
                                   std::size_t count) noexcept;
/// Number of probe requests currently stored.
std::size_t reflection_probe_request_count() noexcept;
/// Writes stored request `index`, with its values normalized, to `*out`;
/// false when there is no such request. Readable without a render backend,
/// so it shows what the runtime handed the renderer.
bool get_reflection_probe_request(std::size_t index,
                                  ReflectionProbeRequest *out) noexcept;
/// Captures every probe again on the coming frames, for a scene whose
/// geometry or lights changed after its probes were baked. Probes are
/// baked one per frame.
void request_reflection_probe_bake() noexcept;

/// The renderer's state for one probe request.
struct ReflectionProbeStatus final {
  /// Its environment is baked and can light a view.
  bool baked = false;
  /// Captures completed for this probe since it was first requested.
  std::uint32_t bakeCount = 0U;
  /// Where the last capture was taken, and the normalized sizes it used.
  math::Vec3 capturePosition{};
  std::uint32_t faceSize = 0U;
  std::uint32_t mipLevels = 0U;
  std::uint32_t irradianceFaceSize = 0U;
};

/// Writes the state of request `index` to `*out`; false when there is no
/// such request.
bool get_reflection_probe_status(std::size_t index,
                                 ReflectionProbeStatus *out) noexcept;

/// The probe request lighting the last flush of view `id`, or -1 when the
/// sky environment does.
int active_reflection_probe(RenderViewId id) noexcept;

} // namespace engine::renderer
