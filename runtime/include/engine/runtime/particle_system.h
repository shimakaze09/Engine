// Declares the Particle System asset (a ".particles" document): what an
// emitter spawns and how each particle lives -- emission rate and bursts,
// the spawn shape, lifetime, speed, size and spin ranges, gravity, drag,
// colour and size over life, a texture sheet and ground collision -- with
// the texture and blend it renders with. The document's reader is strict
// (a malformed or out-of-range value refuses the whole document) and its
// writer stages the file and replaces it whole.

#pragma once

#include <cstddef>
#include <cstdint>

#include "engine/core/asset_identity.h"
#include "engine/math/vec3.h"
#include "engine/math/vec4.h"

namespace engine::core {
class JsonParser;
class JsonWriter;
struct JsonValue;
} // namespace engine::core

namespace engine::runtime {

/// The document revision this build reads and writes; any other is
/// refused.
inline constexpr std::uint32_t kParticleSystemVersion = 1U;
/// Most particles one emitter keeps alive at once.
inline constexpr std::uint32_t kMaxParticlesPerEmitter = 4096U;
/// Keys in a colour or size curve.
inline constexpr std::size_t kMaxParticleCurveKeys = 8U;
/// Bursts in one emission cycle.
inline constexpr std::size_t kMaxParticleBursts = 8U;
/// Rows and columns of a texture sheet.
inline constexpr std::uint32_t kMaxParticleSheetCells = 16U;

/// Where a particle starts, around its emitter's origin and along its
/// local +Y axis.
enum class ParticleShape : std::uint8_t {
  /// The origin; particles leave in every direction.
  Point = 0,
  /// Inside a sphere of `radius`, leaving away from its centre.
  Sphere = 1,
  /// On a disc of `radius`, leaving inside a cone of `angle` around +Y.
  Cone = 2,
  /// Inside a box of `boxSize`, leaving along +Y.
  Box = 3,
};

/// How a particle's colour combines with what is behind it.
enum class ParticleBlend : std::uint8_t {
  /// Over what is behind, by its alpha; drawn far to near.
  Alpha = 0,
  /// Added to what is behind: fire, sparks, magic.
  Additive = 1,
};

/// A value drawn uniformly from [min, max] per particle.
struct ParticleRange final {
  float min = 0.0F;
  float max = 0.0F;
};

/// A burst: `count` particles at once, `time` seconds into each cycle.
struct ParticleBurst final {
  float time = 0.0F;
  std::uint32_t count = 0U;
};

/// One key of a colour curve: linear RGBA (alpha is opacity) at `t`, the
/// fraction of the particle's life, from 0 to 1.
struct ParticleColorKey final {
  float t = 0.0F;
  math::Vec4 color = math::Vec4(1.0F, 1.0F, 1.0F, 1.0F);
};

/// One key of a size curve: a multiplier of the particle's start size at
/// `t`, the fraction of its life.
struct ParticleSizeKey final {
  float t = 0.0F;
  float scale = 1.0F;
};

/// A Particle System asset. Times are in seconds, distances in metres,
/// angles in degrees. Curves are linear between keys, whose `t` rise
/// strictly; before the first key and after the last the end key holds,
/// and an empty curve is white and opaque, or a scale of 1.
struct ParticleSystemDesc final {
  /// Particles alive at once, from 1 to kMaxParticlesPerEmitter. A spawn
  /// past it replaces the oldest particle alive.
  std::uint32_t maxParticles = 256U;
  /// Length of one emission cycle, from 0.05 to 3600.
  float duration = 5.0F;
  /// Whether the cycle repeats; otherwise emission stops after one.
  bool looping = true;
  /// Particles per second over the cycle, from 0 to 10000.
  float rate = 10.0F;
  std::uint32_t burstCount = 0U;
  ParticleBurst bursts[kMaxParticleBursts] = {};

  ParticleShape shape = ParticleShape::Cone;
  /// Sphere and cone radius, from 0 to 1000.
  float radius = 0.5F;
  /// Cone half-angle, from 0 to 90.
  float angle = 25.0F;
  /// Box extents (whole sizes), each from 0 to 1000.
  math::Vec3 boxSize = math::Vec3(1.0F, 1.0F, 1.0F);

  /// Lifetime, from 0.01 to 3600.
  ParticleRange lifetime{1.0F, 2.0F};
  /// Start speed along the shape's direction, from -1000 to 1000.
  ParticleRange speed{1.0F, 2.0F};
  /// Start size (the billboard's width), from 0 to 1000.
  ParticleRange size{0.1F, 0.2F};
  /// Start rotation in the view plane, from -360 to 360.
  ParticleRange rotation{0.0F, 0.0F};
  /// Spin in the view plane, per second, from -3600 to 3600.
  ParticleRange angularVelocity{0.0F, 0.0F};
  /// Multiplier of standard gravity (9.81 down the world's -Y), from -100
  /// to 100.
  float gravity = 0.0F;
  /// Fraction of its speed a particle loses per second, from 0 to 100.
  float drag = 0.0F;

  std::uint32_t colorKeyCount = 0U;
  ParticleColorKey colorKeys[kMaxParticleCurveKeys] = {};
  std::uint32_t sizeKeyCount = 0U;
  ParticleSizeKey sizeKeys[kMaxParticleCurveKeys] = {};

  /// Texture sheet layout; 1 x 1 is one image.
  std::uint32_t sheetColumns = 1U;
  std::uint32_t sheetRows = 1U;
  /// Frames per second through the sheet, from 0 to 240; 0 plays the
  /// sheet once over the particle's life.
  float sheetFrameRate = 0.0F;

  /// Whether particles bounce off the horizontal plane at `groundHeight`.
  bool groundCollision = false;
  /// World height of the ground plane, from -100000 to 100000.
  float groundHeight = 0.0F;
  /// Fraction of its downward speed a particle keeps after a bounce, from
  /// 0 (it stops falling) to 1.
  float bounce = 0.3F;

  /// The Texture asset each particle draws; empty draws a soft round dot.
  core::AssetRef texture{};
  ParticleBlend blend = ParticleBlend::Alpha;
  /// Distance over which a particle fades where it meets opaque geometry,
  /// from 0 (a hard edge) to 100.
  float softness = 0.2F;
};

/// True when every value is in its range, the counts fit their arrays,
/// and each curve's keys rise strictly through [0, 1]. NaN fails every
/// comparison, so it is refused too.
bool particle_system_is_valid(const ParticleSystemDesc &desc) noexcept;

/// Moves every value of `desc` into its range, as the nearest valid asset:
/// a number to its nearer bound (NaN to the lower), a range's max up to
/// its min, a burst into the cycle, each curve key after the one before
/// (a key that cannot fit after it is dropped with those after it), a
/// count to its array, an unknown shape or blend to the first. A valid
/// `desc` is left as it is. Cannot fail; allocates nothing.
void clamp_particle_system(ParticleSystemDesc *desc) noexcept;

/// True when `a` and `b` describe the same Particle System: every member
/// equal, the bursts and curve keys compared up to their counts. Cannot
/// fail; allocates nothing.
bool particle_systems_equal(const ParticleSystemDesc &a,
                            const ParticleSystemDesc &b) noexcept;

/// The colour a particle has at `t`, the fraction of its life, from 0 to
/// 1. Cannot fail; allocates nothing.
math::Vec4 particle_color_at(const ParticleSystemDesc &desc, float t) noexcept;

/// The start-size multiplier a particle has at `t`. Cannot fail.
float particle_size_scale_at(const ParticleSystemDesc &desc, float t) noexcept;

/// Reads a Particle System document already parsed into `root`. An absent
/// member keeps its default; a malformed one, a value out of range, an
/// unknown shape or blend name, or a version other than
/// kParticleSystemVersion refuses the whole document and leaves `out`
/// unchanged. Allocates nothing.
bool read_particle_system(const core::JsonParser &parser,
                          const core::JsonValue &root,
                          ParticleSystemDesc *out) noexcept;

/// Writes `desc` as a whole document into `writer`, every member in one
/// fixed order, so equal assets write equal bytes. False, writing
/// nothing, when `desc` is not valid.
bool write_particle_system(core::JsonWriter &writer,
                           const ParticleSystemDesc &desc) noexcept;

/// Loads the document at `virtualPath` through the VFS; false, with an
/// Error naming the path and the reason, when it cannot be read, parsed or
/// accepted, leaving `out` unchanged. Main thread.
bool load_particle_system(const char *virtualPath,
                          ParticleSystemDesc *out) noexcept;

/// Writes `desc` to `virtualPath` through a staged sibling and an atomic
/// replace, so a failed save keeps the previous file; false, with an
/// Error, on any failure or an invalid `desc`. Main thread.
bool save_particle_system(const char *virtualPath,
                          const ParticleSystemDesc &desc) noexcept;

} // namespace engine::runtime
