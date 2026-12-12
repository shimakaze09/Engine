// Declares the particle pass's state, owned by the renderer's backend
// state: the billboard program and its parameters, the quad and instance
// stream, and the scratch its sorts use. The pass itself is particle_pass.h.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/renderer/particle_draw.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

namespace engine::renderer {

/// Particles one draw call holds; a larger batch draws in several.
inline constexpr std::uint32_t kMaxParticlesPerDraw = 4096U;
/// Batches a view's particle pass sorts and draws; past it the rest of a
/// list is dropped with one warning.
inline constexpr std::size_t kMaxParticleBatches = 1024U;

/// The particle pass's program, parameters, geometry and scratch, owned by
/// the renderer's backend state.
struct ParticlePassResources final {
  bool available = false;
  ShaderProgramHandle shader{};
  DeviceProgramHandle program{};
  ShaderParam viewProjection{};
  ShaderParam right{};
  ShaderParam up{};
  ShaderParam eye{};
  ShaderParam forward{};
  ShaderParam batch{};
  ShaderParam depth{};
  ShaderParam textureFlag{};
  ShaderParam textureSampler{};
  ShaderParam depthSampler{};
  DeviceBufferHandle quadVertices{};
  DeviceBufferHandle quadIndices{};
  DeviceBufferHandle instances{};
  DeviceGeometryHandle quad{};
  /// One draw's instances, sorted; kMaxParticlesPerDraw of each.
  ParticleInstance *scratch = nullptr;
  std::uint32_t *order = nullptr;
  float *keys = nullptr;
  /// Batch order for a view; kMaxParticleBatches of each.
  std::uint32_t *batchOrder = nullptr;
  float *batchKeys = nullptr;
  bool overflowReported = false;
};

} // namespace engine::renderer
