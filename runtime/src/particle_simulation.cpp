// Implements the CPU particle simulation declared in particle_simulation.h.
// Every random draw comes from the pool's own SplitMix64 stream in a fixed
// order per particle, and the trigonometry is the deterministic kind
// (math/scalar.h), so a step's result does not depend on the platform's
// libm.

#include "engine/runtime/particle_simulation.h"

#include "engine/core/hash.h"
#include "engine/math/scalar.h"

#include <cmath>
#include <cstring>
#include <new>

namespace engine::runtime {

namespace {

/// Standard gravity, in metres per second squared.
constexpr float kStandardGravity = 9.81F;
constexpr float kDegreesToRadians = math::kDetPi / 180.0F;
/// Tries at a point inside the unit sphere before taking the last one
/// scaled onto it; each try succeeds with probability pi / 6.
constexpr int kSphereTries = 16;

float clamp_unit(float value) noexcept {
  return (value < 0.0F) ? 0.0F : ((value > 1.0F) ? 1.0F : value);
}

std::uint64_t hash_float(std::uint64_t hash, float value) noexcept {
  std::uint32_t bits = 0U;
  std::memcpy(&bits, &value, sizeof(bits));
  for (int shift = 0; shift < 32; shift += 8) {
    hash = core::fnv1a_64_append(hash, static_cast<std::uint8_t>(bits >> shift));
  }
  return hash;
}

std::uint64_t hash_vec3(std::uint64_t hash, const math::Vec3 &value) noexcept {
  return hash_float(hash_float(hash_float(hash, value.x), value.y), value.z);
}

/// A direction leaving a cone of half-angle `theta` at azimuth `phi`,
/// around +Y.
math::Vec3 cone_direction(float theta, float phi) noexcept {
  const float s = math::det_sin(theta);
  return math::Vec3(s * math::det_cos(phi), math::det_cos(theta),
                    s * math::det_sin(phi));
}

} // namespace

ParticlePool::~ParticlePool() noexcept { release(); }

bool ParticlePool::reset(std::uint32_t capacity, std::uint64_t seed) noexcept {
  release();
  if ((capacity == 0U) || (capacity > kMaxParticlesPerEmitter)) {
    return false;
  }
  m_particles = new (std::nothrow) Particle[capacity];
  if (m_particles == nullptr) {
    return false;
  }
  m_capacity = capacity;
  m_random = seed;
  m_emitting = true;
  return true;
}

void ParticlePool::release() noexcept {
  delete[] m_particles;
  m_particles = nullptr;
  m_capacity = 0U;
  m_count = 0U;
  m_newborn = 0U;
  m_stepSeconds = 0.0F;
  m_time = 0.0F;
  m_emitCarry = 0.0F;
  m_emitting = false;
  m_cycleDone = false;
}

void ParticlePool::play() noexcept {
  m_emitting = (m_capacity > 0U);
  m_cycleDone = false;
  m_time = 0.0F;
  m_emitCarry = 0.0F;
}

bool ParticlePool::finished() const noexcept {
  return (!m_emitting || m_cycleDone) && (m_count == 0U);
}

float ParticlePool::next_unit() noexcept {
  // SplitMix64: a full-period stream with no state beyond one word.
  m_random += 0x9E3779B97F4A7C15ULL;
  std::uint64_t z = m_random;
  z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
  z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
  z ^= z >> 31U;
  // The top 24 bits, exact in a float, give [0, 1) without rounding to 1.
  return static_cast<float>(z >> 40U) * (1.0F / 16777216.0F);
}

float ParticlePool::next_in(const ParticleRange &range) noexcept {
  return range.min + ((range.max - range.min) * next_unit());
}

std::uint32_t ParticlePool::emission_count(const ParticleSystemDesc &desc,
                                           float dt) noexcept {
  if (!m_emitting || m_cycleDone) {
    return 0U;
  }
  m_emitCarry += desc.rate * dt;
  const float whole = std::floor(m_emitCarry);
  m_emitCarry -= whole;
  std::uint64_t count = static_cast<std::uint64_t>(whole);
  // The bursts whose time falls in [start, end) of this step, wrapping
  // once into the next cycle of a looping emitter.
  const float start = m_time;
  float end = m_time + dt;
  for (std::uint32_t i = 0U; i < desc.burstCount; ++i) {
    const float at = desc.bursts[i].time;
    const bool inStep = (at >= start) && (at < end);
    const bool inWrap = desc.looping && (end > desc.duration) &&
                        (at < (end - desc.duration));
    count += (inStep || inWrap) ? desc.bursts[i].count : 0U;
  }
  if (end >= desc.duration) {
    if (desc.looping) {
      end -= desc.duration;
    } else {
      end = desc.duration;
      m_cycleDone = true;
    }
  }
  m_time = end;
  return static_cast<std::uint32_t>((count < m_capacity) ? count : m_capacity);
}

void ParticlePool::advance(const ParticleSystemDesc &desc,
                           const math::Vec3 &gravity, float dt) noexcept {
  const float keep = (1.0F - (desc.drag * dt) > 0.0F) ? (1.0F - (desc.drag * dt))
                                                       : 0.0F;
  std::uint32_t kept = 0U;
  for (std::uint32_t i = 0U; i < m_count; ++i) {
    Particle p = m_particles[i];
    p.age += dt;
    if (p.age >= p.lifetime) {
      continue;
    }
    p.velocity = math::mul(math::add(p.velocity, math::mul(gravity, dt)), keep);
    p.previousPosition = p.position;
    p.position = math::add(p.position, math::mul(p.velocity, dt));
    p.rotation += p.angularVelocity * dt;
    m_particles[kept] = p;
    ++kept;
  }
  m_count = kept;
}

math::Vec3 ParticlePool::point_in_unit_ball() noexcept {
  math::Vec3 p{};
  for (int i = 0; i < kSphereTries; ++i) {
    p = math::Vec3((2.0F * next_unit()) - 1.0F, (2.0F * next_unit()) - 1.0F,
                   (2.0F * next_unit()) - 1.0F);
    if (math::length_sq(p) <= 1.0F) {
      break;
    }
  }
  return p;
}

void ParticlePool::sample_shape(const ParticleSystemDesc &desc,
                                math::Vec3 *outPosition,
                                math::Vec3 *outDirection) noexcept {
  math::Vec3 position{};
  math::Vec3 direction(0.0F, 1.0F, 0.0F);
  switch (desc.shape) {
  case ParticleShape::Point:
  case ParticleShape::Sphere: {
    const math::Vec3 p = point_in_unit_ball();
    const float length = std::sqrt(math::length_sq(p));
    direction = (length > 0.0F) ? math::div(p, length) : direction;
    position = (desc.shape == ParticleShape::Sphere)
                   ? math::mul(p, desc.radius / ((length > 1.0F) ? length : 1.0F))
                   : position;
    break;
  }
  case ParticleShape::Cone: {
    const float phi = 2.0F * math::kDetPi * next_unit();
    const float r = std::sqrt(next_unit());
    position = math::Vec3(desc.radius * r * math::det_cos(phi), 0.0F,
                          desc.radius * r * math::det_sin(phi));
    // Along the line from the cone's apex: straight up at the centre, the
    // full angle at the rim, as Unity's cone shape emits.
    direction = cone_direction(desc.angle * kDegreesToRadians * r, phi);
    break;
  }
  case ParticleShape::Box:
    position = math::Vec3((next_unit() - 0.5F) * desc.boxSize.x,
                          (next_unit() - 0.5F) * desc.boxSize.y,
                          (next_unit() - 0.5F) * desc.boxSize.z);
    break;
  }
  *outPosition = position;
  *outDirection = direction;
}

Particle ParticlePool::make_particle(
    const ParticleSystemDesc &desc,
    const ParticleEmitterPlacement &placement) noexcept {
  math::Vec3 position{};
  math::Vec3 direction{};
  sample_shape(desc, &position, &direction);
  Particle particle{};
  particle.velocity = math::mul(direction, next_in(desc.speed));
  particle.position = position;
  if (placement.worldSpace) {
    particle.position = math::add(
        placement.position, math::rotate_vector(position, placement.rotation));
    particle.velocity =
        math::rotate_vector(particle.velocity, placement.rotation);
  }
  particle.previousPosition = particle.position;
  particle.lifetime = next_in(desc.lifetime);
  particle.startSize = next_in(desc.size);
  particle.rotation = next_in(desc.rotation);
  particle.angularVelocity = next_in(desc.angularVelocity);
  return particle;
}

void ParticlePool::spawn(const ParticleSystemDesc &desc,
                         const ParticleEmitterPlacement &placement,
                         std::uint32_t count) noexcept {
  // Past the capacity the oldest particles give way, in spawn order.
  if ((m_count + count) > m_capacity) {
    const std::uint32_t dropped = (m_count + count) - m_capacity;
    const std::uint32_t kept = m_count - dropped;
    std::memmove(m_particles, m_particles + dropped, kept * sizeof(Particle));
    m_count = kept;
  }
  for (std::uint32_t i = 0U; i < count; ++i) {
    m_particles[m_count] = make_particle(desc, placement);
    ++m_count;
  }
  m_newborn = count;
}

void ParticlePool::step(const ParticleSystemDesc &desc,
                        const ParticleEmitterPlacement &placement,
                        float dt) noexcept {
  if ((m_particles == nullptr) || (dt <= 0.0F)) {
    return;
  }
  m_stepSeconds = dt;
  const math::Vec3 down(0.0F, -kStandardGravity * desc.gravity, 0.0F);
  advance(desc,
          placement.worldSpace ? down
                               : math::rotate_inverse(down, placement.rotation),
          dt);
  if (desc.groundCollision && placement.worldSpace) {
    for (std::uint32_t i = 0U; i < m_count; ++i) {
      Particle &p = m_particles[i];
      if ((p.position.y < desc.groundHeight) && (p.velocity.y < 0.0F)) {
        p.position.y = desc.groundHeight;
        p.velocity.y = -p.velocity.y * desc.bounce;
      }
    }
  }
  spawn(desc, placement, emission_count(desc, dt));
}

ParticleLook ParticlePool::look(const ParticleSystemDesc &desc,
                                const ParticleEmitterPlacement &placement,
                                std::uint32_t index,
                                float alpha) const noexcept {
  const Particle &p = m_particles[index];
  const bool ended = alpha >= 1.0F;
  const float toGo = ended ? 0.0F : ((1.0F - alpha) * m_stepSeconds);
  const float age = (p.age > toGo) ? (p.age - toGo) : 0.0F;
  const float t = clamp_unit(age / p.lifetime);
  const math::Vec3 place =
      ended ? p.position : math::lerp(p.previousPosition, p.position, alpha);
  ParticleLook look{};
  look.position =
      placement.worldSpace
          ? place
          : math::add(placement.position,
                      math::rotate_vector(place, placement.rotation));
  look.size = p.startSize * particle_size_scale_at(desc, t);
  look.color = particle_color_at(desc, t);
  look.rotation = (p.rotation - (p.angularVelocity * toGo)) * kDegreesToRadians;
  const std::uint32_t cells = desc.sheetColumns * desc.sheetRows;
  if (cells > 1U) {
    const float position = (desc.sheetFrameRate > 0.0F)
                               ? (age * desc.sheetFrameRate)
                               : (t * static_cast<float>(cells));
    const auto frame = static_cast<std::uint32_t>(position);
    look.frame = (desc.sheetFrameRate > 0.0F)
                     ? (frame % cells)
                     : ((frame < cells) ? frame : (cells - 1U));
  }
  return look;
}

std::uint64_t ParticlePool::state_hash() const noexcept {
  std::uint64_t hash = core::kFnv1a64Offset;
  for (std::uint32_t i = 0U; i < m_count; ++i) {
    const Particle &p = m_particles[i];
    hash = hash_vec3(hash_vec3(hash, p.position), p.previousPosition);
    hash = hash_vec3(hash, p.velocity);
    hash = hash_float(hash_float(hash, p.age), p.lifetime);
    hash = hash_float(hash_float(hash, p.startSize), p.rotation);
    hash = hash_float(hash, p.angularVelocity);
  }
  hash = hash_float(hash_float(hash, m_time), m_emitCarry);
  for (int shift = 0; shift < 64; shift += 8) {
    hash = core::fnv1a_64_append(hash,
                                 static_cast<std::uint8_t>(m_random >> shift));
  }
  return hash;
}

} // namespace engine::runtime
