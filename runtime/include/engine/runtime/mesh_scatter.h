// Declares the rules a Mesh Scatter (MeshScatterComponent) keeps, which the
// World enforces when one is added and a scene load refuses to break, and
// the instances it scatters: each a pure function of the scatter's seed,
// its box and scale range, and the instance's index.

#pragma once

#include <cstdint>

#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/runtime/world_component_types.h"

namespace engine::runtime {

/// The most instances one scatter holds: 2^20, which the GPU instance
/// culling's 2^24 range (renderer instance_cull.h) takes whole.
inline constexpr std::uint32_t kMaxMeshScatterInstances = 1U << 20U;

/// The instances of one scatter that render prep draws itself, one draw
/// command each: the first ones by index. The command list holds 16,384
/// draws for the whole view, so a few scatters at this cap still leave
/// room for the scene's own meshes.
inline constexpr std::uint32_t kMeshScatterCpuInstances = 2048U;

/// True when `scatter` keeps its rules: a count of at most
/// kMaxMeshScatterInstances, a box whose sides are finite and not
/// negative (a zero side scatters in a plane or a line), and a finite
/// scale range with 0 < minScale <= maxScale.
bool mesh_scatter_is_valid(const MeshScatterComponent &scatter) noexcept;

/// One scattered instance in the scatter entity's local space.
struct MeshScatterInstance final {
  math::Vec3 position{};
  /// Radians about the local Y axis, in [0, 2 pi); 0 without randomYaw.
  float yaw = 0.0F;
  float scale = 1.0F;
};

/// Instance `index` of `scatter`: drawn from a random stream seeded by
/// the scatter's seed and the index together, so it is the same whatever
/// the count, on every platform, and costs the same for any index.
/// Allocates nothing.
MeshScatterInstance mesh_scatter_instance(const MeshScatterComponent &scatter,
                                          std::uint32_t index) noexcept;

/// The matrix that places `instance` in its scatter's local space.
math::Mat4
mesh_scatter_instance_matrix(const MeshScatterInstance &instance) noexcept;

} // namespace engine::runtime
