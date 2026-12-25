// Declares the CPU particle simulation: one emitter's pool of particles,
// stepped at the fixed step from a Particle System asset. A step is
// deterministic -- the same asset, seed, emitter placement and steps give
// the same particles bit for bit on every platform -- and allocates
// nothing; only reset() allocates, once, for the pool's capacity.

#pragma once

#include <cstdint>

#include "engine/math/quat.h"
#include "engine/math/vec3.h"
#include "engine/math/vec4.h"
#include "engine/runtime/particle_system.h"

namespace engine::runtime {

/// One live particle. Positions and velocity are in the emitter's
/// simulation space: the world for a world-space emitter, the emitter's
/// own frame otherwise. Angles are in degrees.
struct Particle final {
  math::Vec3 position{};
  /// Where it was when the last step began; its spawn point before its
  /// first whole step.
  math::Vec3 previousPosition{};
  math::Vec3 velocity{};
  float age = 0.0F;
  float lifetime = 1.0F;
  float startSize = 0.1F;
  float rotation = 0.0F;
  float angularVelocity = 0.0F;
};

/// Where an emitter is during a step: its world position and rotation,
/// and whether its particles live in the world (spawned at the emitter,
/// then left behind as it moves) or in its own frame (moving with it).
struct ParticleEmitterPlacement final {
  math::Vec3 position{};
  math::Quat rotation{};
  bool worldSpace = true;
};

/// What one particle looks like at one moment, in world space, for render
/// prep.
struct ParticleLook final {
  math::Vec3 position{};
  /// Billboard width, in metres.
  float size = 0.0F;
  /// Linear RGBA; alpha is opacity.
  math::Vec4 color{};
  /// In the view plane, in radians.
  float rotation = 0.0F;
  /// Texture sheet cell, row-major from the top left.
  std::uint32_t frame = 0U;
};

/// One emitter's particles. Not copyable; moving it is not supported
/// either, since the pipeline keeps pools in place.
class ParticlePool final {
public:
  ParticlePool() noexcept = default;
  ~ParticlePool() noexcept;
  ParticlePool(const ParticlePool &) = delete;
  ParticlePool &operator=(const ParticlePool &) = delete;

  /// Empties the pool, sizes it for `capacity` particles (1 to
  /// kMaxParticlesPerEmitter) and starts its emission cycle with the
  /// random stream `seed`. False, leaving the pool empty with no capacity,
  /// when the count is out of range or the memory is unavailable.
  /// Allocates; call it when an emitter starts, never per step.
  bool reset(std::uint32_t capacity, std::uint64_t seed) noexcept;

  /// Frees the pool's memory, leaving it empty with no capacity.
  void release() noexcept;

  /// Advances every particle by `dt` seconds under `desc` -- ageing,
  /// gravity, drag, spin and ground collision, removing those whose life
  /// ended -- then emits what the cycle's rate and bursts call for during
  /// the step at `placement`. A spawn past the capacity replaces the
  /// oldest particle alive. `desc` must be valid and its maxParticles no
  /// more than the capacity. Allocates nothing.
  void step(const ParticleSystemDesc &desc,
            const ParticleEmitterPlacement &placement, float dt) noexcept;

  /// Stops emitting; particles already alive live out their lives.
  void stop() noexcept { m_emitting = false; }
  /// Restarts the emission cycle from its beginning; living particles
  /// stay.
  void play() noexcept;
  /// Removes every particle; the cycle continues.
  void clear() noexcept {
    m_count = 0U;
    m_newborn = 0U;
  }

  bool emitting() const noexcept { return m_emitting; }
  /// True once a stopped or one-cycle emitter has no particle left.
  bool finished() const noexcept;
  std::uint32_t capacity() const noexcept { return m_capacity; }
  std::uint32_t alive_count() const noexcept { return m_count; }
  /// The particles alive, oldest first; alive_count() of them.
  const Particle *particles() const noexcept { return m_particles; }
  /// Seconds into the emission cycle.
  float cycle_time() const noexcept { return m_time; }

  /// How many of the particles, oldest first, are there `alpha`, 0 to 1, of
  /// the way through the last step: all of them at 1. What a step emits
  /// appears at its end.
  std::uint32_t shown_count(float alpha) const noexcept {
    return (alpha < 1.0F) ? (m_count - m_newborn) : m_count;
  }

  /// What particle `index` (oldest first) looks like at `placement`, `alpha`
  /// of the way through the last step: at 1 as the step left it, at 0 as the
  /// one before did. Its place is on the straight line between those two, so
  /// one that bounced never shows below the ground; one the step emitted is
  /// where that let it go.
  ParticleLook look(const ParticleSystemDesc &desc,
                    const ParticleEmitterPlacement &placement,
                    std::uint32_t index, float alpha = 1.0F) const noexcept;

  /// FNV-1a over every particle's bytes, the cycle time and the random
  /// state: equal pools hash equal, for determinism checks.
  std::uint64_t state_hash() const noexcept;

private:
  /// How many particles the step's emission spawns.
  std::uint32_t emission_count(const ParticleSystemDesc &desc,
                               float dt) noexcept;
  void advance(const ParticleSystemDesc &desc, const math::Vec3 &gravity,
               float dt) noexcept;
  void spawn(const ParticleSystemDesc &desc,
             const ParticleEmitterPlacement &placement,
             std::uint32_t count) noexcept;
  /// A point in the unit ball by rejection, or the last try (outside it)
  /// in the rare run that never lands inside.
  math::Vec3 point_in_unit_ball() noexcept;
  /// A spawn point and direction in the emitter's frame, from the shape.
  void sample_shape(const ParticleSystemDesc &desc, math::Vec3 *outPosition,
                    math::Vec3 *outDirection) noexcept;
  Particle make_particle(const ParticleSystemDesc &desc,
                         const ParticleEmitterPlacement &placement) noexcept;
  /// The next value of the pool's random stream, in [0, 1).
  float next_unit() noexcept;
  float next_in(const ParticleRange &range) noexcept;

  Particle *m_particles = nullptr;
  std::uint32_t m_capacity = 0U;
  std::uint32_t m_count = 0U;
  /// How many of them, the newest, the last step emitted.
  std::uint32_t m_newborn = 0U;
  /// Seconds the last step took.
  float m_stepSeconds = 0.0F;
  float m_time = 0.0F;
  /// The fraction of a particle the rate has owed since the last spawn.
  float m_emitCarry = 0.0F;
  std::uint64_t m_random = 0U;
  bool m_emitting = false;
  /// One-cycle emitters stop emitting once their cycle ends.
  bool m_cycleDone = false;
};

} // namespace engine::runtime
