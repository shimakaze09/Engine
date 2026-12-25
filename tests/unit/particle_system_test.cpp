// Verifies the Particle System asset and its CPU simulation:
//
// - the document round-trips byte for byte, absent members keep their
//   defaults, and every malformed or out-of-range member, an unknown name
//   and any version but the current one refuse the whole document;
// - a save through the VFS carries the members this build does not read;
// - colour and size curves hold their end keys and interpolate linearly;
// - a pool emits at its rate and bursts, ages particles out, falls under
//   gravity, bounces on the ground, replaces its oldest particle when full,
//   carries a local-space emitter's particles along, and repeats bit for
//   bit from the same seed;
// - between two steps a particle looks as it does by then, never below the
//   ground it bounced on, and what the step emits is not there yet.

#include "../test_harness.h"

#include "engine/core/json.h"
#include "engine/core/vfs.h"
#include "engine/math/scalar.h"
#include "engine/math/vec3.h"
#include "engine/math/vec4.h"
#include "engine/runtime/particle_simulation.h"
#include "engine/runtime/particle_system.h"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <string>
#include <system_error>

namespace {

namespace rt = engine::runtime;
using engine::math::Vec3;
using engine::math::Vec4;

engine::tests::TestContext g_tests;

/// A step that is exact in binary, so rates and ages add up exactly.
constexpr float kStep = 1.0F / 64.0F;

rt::ParticleSystemDesc every_member_set() noexcept {
  rt::ParticleSystemDesc desc{};
  desc.maxParticles = 300U;
  desc.duration = 2.5F;
  desc.looping = false;
  desc.rate = 12.5F;
  desc.burstCount = 2U;
  desc.bursts[0] = rt::ParticleBurst{0.0F, 7U};
  desc.bursts[1] = rt::ParticleBurst{1.25F, 3U};
  desc.shape = rt::ParticleShape::Box;
  desc.radius = 0.75F;
  desc.angle = 40.0F;
  desc.boxSize = Vec3(2.0F, 0.5F, 3.0F);
  desc.lifetime = rt::ParticleRange{0.5F, 1.5F};
  desc.speed = rt::ParticleRange{-1.0F, 4.0F};
  desc.size = rt::ParticleRange{0.25F, 0.5F};
  desc.rotation = rt::ParticleRange{-90.0F, 90.0F};
  desc.angularVelocity = rt::ParticleRange{10.0F, 20.0F};
  desc.gravity = 0.5F;
  desc.drag = 0.25F;
  desc.colorKeyCount = 2U;
  desc.colorKeys[0] = rt::ParticleColorKey{0.0F, Vec4(1.0F, 0.5F, 0.0F, 1.0F)};
  desc.colorKeys[1] = rt::ParticleColorKey{1.0F, Vec4(0.0F, 0.0F, 0.0F, 0.0F)};
  desc.sizeKeyCount = 1U;
  desc.sizeKeys[0] = rt::ParticleSizeKey{0.5F, 2.0F};
  desc.sheetColumns = 4U;
  desc.sheetRows = 2U;
  desc.sheetFrameRate = 24.0F;
  desc.groundCollision = true;
  desc.groundHeight = -1.5F;
  desc.bounce = 0.75F;
  desc.texture = engine::core::AssetRef{
      engine::core::AssetGuid{0x1234123412341234ULL, 0x5678567856785678ULL},
      0U};
  desc.blend = rt::ParticleBlend::Additive;
  desc.softness = 0.5F;
  return desc;
}

/// The document `desc` writes.
std::string written(const rt::ParticleSystemDesc &desc) {
  engine::core::JsonWriter writer(engine::core::JsonLayout::Lines);
  writer.begin_object();
  const bool ok = rt::write_particle_system(writer, desc);
  writer.end_object();
  return (ok && writer.ok()) ? std::string(writer.result(), writer.result_size())
                             : std::string();
}

/// Reads `text` into `out`; false when the parse or the read refuses it.
bool read_text(const std::string &text, rt::ParticleSystemDesc *out) {
  engine::core::JsonParser parser{};
  return parser.parse(text.data(), text.size()) &&
         (parser.root() != nullptr) &&
         rt::read_particle_system(parser, *parser.root(), out);
}

void check_round_trip() {
  const rt::ParticleSystemDesc desc = every_member_set();
  const std::string first = written(desc);
  rt::ParticleSystemDesc read{};
  g_tests.check(!first.empty() && read_text(first, &read),
                "a written document reads back");
  g_tests.check(written(read) == first,
                "reading and writing again gives the same bytes");
  g_tests.check((read.maxParticles == 300U) && (read.burstCount == 2U) &&
                    (read.bursts[1].count == 3U) &&
                    (read.shape == rt::ParticleShape::Box) &&
                    (read.boxSize.z == 3.0F) && (read.speed.min == -1.0F) &&
                    (read.colorKeys[0].color.y == 0.5F) &&
                    (read.sheetColumns == 4U) && read.groundCollision &&
                    (read.texture == desc.texture) &&
                    (read.blend == rt::ParticleBlend::Additive),
                "every member reads back as written");

  rt::ParticleSystemDesc defaults{};
  g_tests.check(read_text("{\"version\": 1}", &defaults) &&
                    (written(defaults) == written(rt::ParticleSystemDesc{})),
                "absent members keep their defaults");
}

/// One change to one member of a valid asset, keeping it valid.
using Mutation = void (*)(rt::ParticleSystemDesc &);

/// Equality agrees with the written bytes, which hold every member: a
/// change to any member is unequal, and a copy is equal.
void check_equality() {
  const rt::ParticleSystemDesc base = every_member_set();
  rt::ParticleSystemDesc copy = base;
  // Slots past a count are not part of the asset.
  copy.bursts[rt::kMaxParticleBursts - 1U].count = 99U;
  copy.sizeKeys[rt::kMaxParticleCurveKeys - 1U].scale = 9.0F;
  g_tests.check(rt::particle_systems_equal(base, copy),
                "a copy is equal, whatever its unused slots hold");
  constexpr Mutation kMutations[] = {
      [](rt::ParticleSystemDesc &d) { d.maxParticles += 1U; },
      [](rt::ParticleSystemDesc &d) { d.duration += 1.0F; },
      [](rt::ParticleSystemDesc &d) { d.looping = !d.looping; },
      [](rt::ParticleSystemDesc &d) { d.rate += 1.0F; },
      [](rt::ParticleSystemDesc &d) { d.burstCount -= 1U; },
      [](rt::ParticleSystemDesc &d) { d.bursts[0].time += 0.125F; },
      [](rt::ParticleSystemDesc &d) { d.bursts[0].count += 1U; },
      [](rt::ParticleSystemDesc &d) { d.shape = rt::ParticleShape::Point; },
      [](rt::ParticleSystemDesc &d) { d.radius += 1.0F; },
      [](rt::ParticleSystemDesc &d) { d.angle += 1.0F; },
      [](rt::ParticleSystemDesc &d) { d.boxSize.z += 1.0F; },
      [](rt::ParticleSystemDesc &d) { d.lifetime.max += 1.0F; },
      [](rt::ParticleSystemDesc &d) { d.speed.min += 0.5F; },
      [](rt::ParticleSystemDesc &d) { d.size.max += 1.0F; },
      [](rt::ParticleSystemDesc &d) { d.rotation.min += 1.0F; },
      [](rt::ParticleSystemDesc &d) { d.angularVelocity.max += 1.0F; },
      [](rt::ParticleSystemDesc &d) { d.gravity += 1.0F; },
      [](rt::ParticleSystemDesc &d) { d.drag += 1.0F; },
      [](rt::ParticleSystemDesc &d) { d.colorKeyCount -= 1U; },
      [](rt::ParticleSystemDesc &d) { d.colorKeys[1].t -= 0.25F; },
      [](rt::ParticleSystemDesc &d) { d.colorKeys[0].color.w -= 0.5F; },
      [](rt::ParticleSystemDesc &d) { d.sizeKeyCount -= 1U; },
      [](rt::ParticleSystemDesc &d) { d.sizeKeys[0].scale += 1.0F; },
      [](rt::ParticleSystemDesc &d) { d.sheetColumns += 1U; },
      [](rt::ParticleSystemDesc &d) { d.sheetRows += 1U; },
      [](rt::ParticleSystemDesc &d) { d.sheetFrameRate += 1.0F; },
      [](rt::ParticleSystemDesc &d) { d.groundCollision = !d.groundCollision; },
      [](rt::ParticleSystemDesc &d) { d.groundHeight += 1.0F; },
      [](rt::ParticleSystemDesc &d) { d.bounce -= 0.25F; },
      [](rt::ParticleSystemDesc &d) { d.texture = engine::core::AssetRef{}; },
      [](rt::ParticleSystemDesc &d) { d.blend = rt::ParticleBlend::Alpha; },
      [](rt::ParticleSystemDesc &d) { d.softness += 1.0F; },
  };
  const std::string baseBytes = written(base);
  bool agrees = !baseBytes.empty();
  for (const Mutation mutate : kMutations) {
    rt::ParticleSystemDesc changed = base;
    mutate(changed);
    const std::string changedBytes = written(changed);
    agrees = agrees && !changedBytes.empty() &&
             (changedBytes != baseBytes) &&
             !rt::particle_systems_equal(base, changed);
  }
  g_tests.check(agrees, "a change to any member is unequal, as its bytes are");
}

/// Clamping lands any asset in the valid set, the nearest member, and
/// leaves a valid one as it is.
void check_clamping() {
  const rt::ParticleSystemDesc valid = every_member_set();
  rt::ParticleSystemDesc kept = valid;
  rt::clamp_particle_system(&kept);
  g_tests.check(rt::particle_systems_equal(kept, valid),
                "clamping leaves a valid asset as it is");

  rt::ParticleSystemDesc wild = valid;
  const float nan = std::numeric_limits<float>::quiet_NaN();
  wild.maxParticles = 0U;
  wild.duration = 1.0e9F;
  wild.rate = nan;
  wild.burstCount = 99U;
  wild.bursts[0].time = 1.0e6F;
  wild.shape = static_cast<rt::ParticleShape>(200);
  wild.lifetime = rt::ParticleRange{5.0F, 1.0F};
  wild.speed = rt::ParticleRange{-5000.0F, nan};
  wild.colorKeyCount = 4U;
  wild.colorKeys[0].t = 0.5F;
  wild.colorKeys[1].t = 0.25F;
  wild.colorKeys[2].t = 1.0F;
  wild.colorKeys[3].t = 1.0F;
  wild.colorKeys[0].color.w = 3.0F;
  wild.sizeKeyCount = 77U;
  wild.sheetColumns = 0U;
  wild.blend = static_cast<rt::ParticleBlend>(9);
  wild.softness = -1.0F;
  rt::clamp_particle_system(&wild);
  g_tests.check(rt::particle_system_is_valid(wild),
                "clamping makes any asset valid");
  g_tests.check((wild.maxParticles == 1U) && (wild.duration == 3600.0F) &&
                    (wild.rate == 0.0F) &&
                    (wild.burstCount == rt::kMaxParticleBursts) &&
                    (wild.bursts[0].time == 3600.0F) &&
                    (wild.shape == rt::ParticleShape::Point) &&
                    (wild.lifetime.min == 5.0F) &&
                    (wild.lifetime.max == 5.0F) &&
                    (wild.speed.min == -1000.0F) &&
                    (wild.speed.max == -1000.0F) &&
                    (wild.sheetColumns == 1U) &&
                    (wild.blend == rt::ParticleBlend::Alpha) &&
                    (wild.softness == 0.0F),
                "each value moves to its nearer bound, NaN to the lower");
  g_tests.check((wild.colorKeyCount == 3U) &&
                    (wild.colorKeys[0].t == 0.5F) &&
                    (wild.colorKeys[1].t > 0.5F) &&
                    (wild.colorKeys[2].t == 1.0F) &&
                    (wild.colorKeys[0].color.w == 1.0F) &&
                    (wild.sizeKeyCount <= rt::kMaxParticleCurveKeys),
                "keys rise in index order; one with no room left is dropped");
}

void check_refusals() {
  const char *refused[] = {
      "{}",
      "{\"version\": 2}",
      "{\"version\": 1, \"shape\": \"torus\"}",
      "{\"version\": 1, \"blend\": \"multiply\"}",
      "{\"version\": 1, \"rate\": -1}",
      "{\"version\": 1, \"rate\": \"fast\"}",
      "{\"version\": 1, \"maxParticles\": 0}",
      "{\"version\": 1, \"maxParticles\": 4097}",
      "{\"version\": 1, \"lifetime\": [2, 1]}",
      "{\"version\": 1, \"lifetime\": [1]}",
      "{\"version\": 1, \"angle\": 91}",
      "{\"version\": 1, \"sheetRows\": 17}",
      "{\"version\": 1, \"bounce\": 1.5}",
      "{\"version\": 1, \"texture\": \"not an asset\"}",
      "{\"version\": 1, \"bursts\": [{\"time\": 9, \"count\": 1}]}",
      "{\"version\": 1, \"colorOverLife\": [{\"t\": 0.5}, {\"t\": 0.5}]}",
      "{\"version\": 1, \"sizeOverLife\": [{\"t\": 1.5, \"scale\": 1}]}",
      "{\"version\": 1, \"colorOverLife\": [{\"t\": 0, \"color\": [1, 1]}]}",
      "{\"version\": 1, \"bursts\": [{}, {}, {}, {}, {}, {}, {}, {}, {}]}",
  };
  for (const char *text : refused) {
    rt::ParticleSystemDesc out = every_member_set();
    const std::string before = written(out);
    const bool read = read_text(text, &out);
    g_tests.check(!read && (written(out) == before),
                  "a malformed document is refused and changes nothing");
    if (read) {
      std::fprintf(stderr, "  accepted: %s\n", text);
    }
  }
}

void check_curves() {
  rt::ParticleSystemDesc desc{};
  g_tests.check((rt::particle_color_at(desc, 0.5F).w == 1.0F) &&
                    (rt::particle_size_scale_at(desc, 0.5F) == 1.0F),
                "an empty curve is opaque white and a scale of 1");
  desc.colorKeyCount = 2U;
  desc.colorKeys[0] = rt::ParticleColorKey{0.25F, Vec4(1.0F, 0.0F, 0.0F, 1.0F)};
  desc.colorKeys[1] = rt::ParticleColorKey{0.75F, Vec4(0.0F, 0.0F, 1.0F, 0.0F)};
  const Vec4 before = rt::particle_color_at(desc, 0.0F);
  const Vec4 quarter = rt::particle_color_at(desc, 0.375F);
  const Vec4 middle = rt::particle_color_at(desc, 0.5F);
  const Vec4 after = rt::particle_color_at(desc, 1.0F);
  g_tests.check((before.x == 1.0F) && (before.w == 1.0F),
                "before the first key the first key holds");
  g_tests.check((quarter.x == 0.75F) && (quarter.y == 0.0F) &&
                    (quarter.z == 0.25F) && (quarter.w == 0.75F),
                "a quarter of the way has a quarter of the second colour");
  g_tests.check((middle.x == 0.5F) && (middle.z == 0.5F) && (middle.w == 0.5F),
                "halfway between keys is halfway between their colours");
  g_tests.check((after.z == 1.0F) && (after.w == 0.0F),
                "after the last key the last key holds");
  desc.sizeKeyCount = 2U;
  desc.sizeKeys[0] = rt::ParticleSizeKey{0.0F, 1.0F};
  desc.sizeKeys[1] = rt::ParticleSizeKey{1.0F, 3.0F};
  g_tests.check(rt::particle_size_scale_at(desc, 0.25F) == 1.5F,
                "a size curve interpolates linearly");
}

void check_save_carries_unknown_members() {
  namespace fs = std::filesystem;
  std::error_code ec{};
  const fs::path dir = fs::current_path(ec) / "engine_particle_system_test";
  fs::remove_all(dir, ec);
  fs::create_directories(dir, ec);
  {
    std::ofstream file(dir / "spark.particles", std::ios::binary);
    file << "{\"version\": 1, \"rate\": 3, \"fromANewerBuild\": [1, 2]}";
  }
  rt::ParticleSystemDesc desc{};
  const bool mounted = engine::core::initialize_vfs() &&
                       engine::core::mount("fx", dir.string().c_str());
  g_tests.check(mounted && rt::load_particle_system("fx/spark.particles", &desc) &&
                    (desc.rate == 3.0F),
                "a document loads through the VFS");
  desc.rate = 5.0F;
  g_tests.check(rt::save_particle_system("fx/spark.particles", desc),
                "a valid asset saves");
  std::ifstream saved(dir / "spark.particles", std::ios::binary);
  const std::string text((std::istreambuf_iterator<char>(saved)),
                         std::istreambuf_iterator<char>());
  rt::ParticleSystemDesc reread{};
  g_tests.check((text.find("fromANewerBuild") != std::string::npos) &&
                    read_text(text, &reread) && (reread.rate == 5.0F),
                "a save keeps what it changed and carries what it cannot read");
  rt::ParticleSystemDesc invalid{};
  invalid.maxParticles = 0U;
  g_tests.check(!rt::save_particle_system("fx/spark.particles", invalid),
                "an invalid asset is not saved");
  engine::core::shutdown_vfs();
  fs::remove_all(dir, ec);
}

/// A long-lived, motionless particle system emitting `rate` a second.
rt::ParticleSystemDesc still(float rate) noexcept {
  rt::ParticleSystemDesc desc{};
  desc.maxParticles = 1000U;
  desc.rate = rate;
  desc.lifetime = rt::ParticleRange{100.0F, 100.0F};
  desc.speed = rt::ParticleRange{0.0F, 0.0F};
  desc.duration = 1.0F;
  return desc;
}

void run(rt::ParticlePool &pool, const rt::ParticleSystemDesc &desc,
         const rt::ParticleEmitterPlacement &placement, int steps) {
  for (int i = 0; i < steps; ++i) {
    pool.step(desc, placement, kStep);
  }
}

void check_emission() {
  rt::ParticlePool pool{};
  const rt::ParticleEmitterPlacement here{};
  g_tests.check(pool.reset(1000U, 1U), "a pool sizes itself");
  run(pool, still(16.0F), here, 64);
  g_tests.check(pool.alive_count() == 16U,
                "a second at 16 a second emits 16 particles");

  rt::ParticleSystemDesc bursts = still(0.0F);
  bursts.burstCount = 1U;
  bursts.bursts[0] = rt::ParticleBurst{0.0F, 5U};
  static_cast<void>(pool.reset(1000U, 1U));
  run(pool, bursts, here, 1);
  g_tests.check(pool.alive_count() == 5U, "a burst at 0 fires on the first step");
  run(pool, bursts, here, 63);
  g_tests.check(pool.alive_count() == 5U, "it fires once a cycle");
  run(pool, bursts, here, 1);
  g_tests.check(pool.alive_count() == 10U, "a looping cycle fires it again");

  bursts.looping = false;
  bursts.lifetime = rt::ParticleRange{0.5F, 0.5F};
  static_cast<void>(pool.reset(1000U, 1U));
  run(pool, bursts, here, 32);
  g_tests.check(pool.alive_count() == 5U, "a particle lives its lifetime");
  run(pool, bursts, here, 1);
  g_tests.check(pool.alive_count() == 0U, "and not a step longer");
  run(pool, bursts, here, 100);
  g_tests.check((pool.alive_count() == 0U) && pool.finished(),
                "a one-cycle emitter finishes once its particles are gone");
}

void check_motion() {
  rt::ParticleSystemDesc falling = still(0.0F);
  falling.shape = rt::ParticleShape::Point;
  falling.gravity = 1.0F;
  falling.looping = false;
  falling.duration = 10.0F;
  falling.burstCount = 1U;
  falling.bursts[0] = rt::ParticleBurst{0.0F, 1U};
  rt::ParticlePool pool{};
  static_cast<void>(pool.reset(4U, 3U));
  rt::ParticleEmitterPlacement high{};
  high.position = Vec3(0.0F, 100.0F, 0.0F);
  run(pool, falling, high, 1);
  run(pool, falling, high, 64);
  // Semi-implicit Euler: after n steps the speed is n g dt, and the drop
  // the sum of k g dt^2 for k = 1..n.
  const float speed = 64.0F * 9.81F * kStep;
  const float drop = (64.0F * 65.0F / 2.0F) * 9.81F * kStep * kStep;
  const rt::Particle &p = pool.particles()[0];
  // Each of the 64 float additions rounds once; 1e-5 relative is well past
  // their sum and far below one step's change.
  g_tests.check(std::fabs(p.velocity.y + speed) <= (1.0e-5F * speed) &&
                    std::fabs((100.0F - p.position.y) - drop) <= (1.0e-5F * drop),
                "gravity accelerates a particle by g each second");

  falling.groundCollision = true;
  falling.groundHeight = 99.0F;
  falling.bounce = 0.5F;
  static_cast<void>(pool.reset(4U, 3U));
  bool bounced = false;
  bool below = false;
  for (int i = 0; i < 128; ++i) {
    pool.step(falling, high, kStep);
    const rt::Particle &q = pool.particles()[0];
    bounced = bounced || (q.velocity.y > 0.0F);
    below = below || (q.position.y < 99.0F);
  }
  g_tests.check(bounced && !below,
                "a particle bounces on the ground and never ends below it");
}

void check_overflow_and_space() {
  rt::ParticleSystemDesc desc = still(0.0F);
  desc.maxParticles = 4U;
  desc.burstCount = 2U;
  desc.bursts[0] = rt::ParticleBurst{0.0F, 3U};
  desc.bursts[1] = rt::ParticleBurst{0.5F, 3U};
  rt::ParticlePool pool{};
  static_cast<void>(pool.reset(4U, 5U));
  const rt::ParticleEmitterPlacement here{};
  run(pool, desc, here, 33);
  const rt::Particle *p = pool.particles();
  g_tests.check((pool.alive_count() == 4U) && (p[0].age > 0.0F) &&
                    (p[1].age == 0.0F) && (p[3].age == 0.0F),
                "past the capacity the oldest particles give way");

  desc.shape = rt::ParticleShape::Box;
  desc.boxSize = Vec3(0.0F, 0.0F, 0.0F);
  rt::ParticleEmitterPlacement local{};
  local.worldSpace = false;
  static_cast<void>(pool.reset(4U, 5U));
  run(pool, desc, local, 1);
  local.position = Vec3(10.0F, 0.0F, 0.0F);
  const rt::ParticleLook look = pool.look(desc, local, 0U);
  g_tests.check(look.position.x == 10.0F,
                "a local-space emitter carries its particles along");
}

void check_look() {
  rt::ParticleSystemDesc desc = still(0.0F);
  desc.lifetime = rt::ParticleRange{1.0F, 1.0F};
  desc.size = rt::ParticleRange{2.0F, 2.0F};
  desc.sizeKeyCount = 2U;
  desc.sizeKeys[0] = rt::ParticleSizeKey{0.0F, 1.0F};
  desc.sizeKeys[1] = rt::ParticleSizeKey{1.0F, 0.0F};
  desc.sheetColumns = 2U;
  desc.sheetRows = 2U;
  desc.burstCount = 1U;
  desc.bursts[0] = rt::ParticleBurst{0.0F, 1U};
  desc.looping = false;
  rt::ParticlePool pool{};
  static_cast<void>(pool.reset(4U, 9U));
  const rt::ParticleEmitterPlacement here{};
  run(pool, desc, here, 33);
  const rt::ParticleLook look = pool.look(desc, here, 0U);
  g_tests.check((look.size == 1.0F) && (look.frame == 2U),
                "halfway through its life a particle is half size, on the "
                "sheet's third cell");
}

bool same_look(const rt::ParticleLook &a, const rt::ParticleLook &b) noexcept {
  return (a.position.x == b.position.x) && (a.position.y == b.position.y) &&
         (a.position.z == b.position.z) && (a.size == b.size) &&
         (a.color.x == b.color.x) && (a.color.y == b.color.y) &&
         (a.color.z == b.color.z) && (a.color.w == b.color.w) &&
         (a.rotation == b.rotation) && (a.frame == b.frame);
}

/// One particle thrown up the +y axis that shrinks, fades, spins by four
/// degrees and turns to its sheet's next cell in every step: all of it exact in
/// binary but the fall.
rt::ParticleSystemDesc thrown() noexcept {
  rt::ParticleSystemDesc desc = still(0.0F);
  desc.maxParticles = 4U;
  desc.burstCount = 1U;
  desc.bursts[0] = rt::ParticleBurst{0.0F, 1U};
  desc.duration = 100.0F;
  desc.shape = rt::ParticleShape::Box;
  desc.boxSize = Vec3(0.0F, 0.0F, 0.0F);
  desc.speed = rt::ParticleRange{8.0F, 8.0F};
  desc.gravity = 1.0F;
  desc.lifetime = rt::ParticleRange{1.0F, 1.0F};
  desc.size = rt::ParticleRange{2.0F, 2.0F};
  desc.angularVelocity = rt::ParticleRange{256.0F, 256.0F};
  desc.sizeKeyCount = 2U;
  desc.sizeKeys[0] = rt::ParticleSizeKey{0.0F, 1.0F};
  desc.sizeKeys[1] = rt::ParticleSizeKey{1.0F, 0.0F};
  desc.colorKeyCount = 2U;
  desc.colorKeys[0] = rt::ParticleColorKey{0.0F, Vec4(1.0F, 1.0F, 1.0F, 1.0F)};
  desc.colorKeys[1] = rt::ParticleColorKey{1.0F, Vec4(0.0F, 0.0F, 0.0F, 0.0F)};
  desc.sheetColumns = 8U;
  desc.sheetRows = 8U;
  desc.sheetFrameRate = 64.0F;
  return desc;
}

/// EXPECTATION (#1692): the last step shows a particle on its way. It starts
/// with the look the step before left and ends with its own, to the bit, and a
/// quarter through it the particle has gone a quarter of the way, lost a
/// quarter of the step's size and colour and turned by a quarter of its spin.
void check_between_steps() {
  const rt::ParticleSystemDesc desc = thrown();
  const rt::ParticleEmitterPlacement here{};
  rt::ParticlePool pool{};
  static_cast<void>(pool.reset(4U, 11U));
  run(pool, desc, here, 8);
  const rt::ParticleLook before = pool.look(desc, here, 0U);
  run(pool, desc, here, 1);
  const rt::ParticleLook after = pool.look(desc, here, 0U);
  g_tests.check((after.position.y > before.position.y) &&
                    (after.size < before.size) &&
                    (after.rotation > before.rotation) &&
                    (after.frame == (before.frame + 1U)),
                "a step changes the whole look");
  g_tests.check(same_look(pool.look(desc, here, 0U, 0.0F), before),
                "a step starts with the look the one before left");
  g_tests.check(same_look(pool.look(desc, here, 0U, 1.0F), after),
                "and ends with its own");

  const rt::ParticleLook quarter = pool.look(desc, here, 0U, 0.25F);
  g_tests.check(quarter.position.y == engine::math::lerp(before.position,
                                                         after.position, 0.25F)
                                          .y,
                "a quarter through it the particle has gone a quarter of the "
                "way");
  g_tests.check((quarter.size ==
                 (before.size + ((after.size - before.size) * 0.25F))) &&
                    (quarter.color.w ==
                     (before.color.w +
                      ((after.color.w - before.color.w) * 0.25F))) &&
                    (quarter.frame == before.frame),
                "and aged by a quarter of the step");
  // 28 degrees before the step and 32 after it.
  g_tests.check(quarter.rotation == (29.0F * (engine::math::kDetPi / 180.0F)),
                "and turned by a quarter of its spin");
}

/// EXPECTATION (#1692): what a step emits appears at its end, whether that is
/// all there is, nothing, or more than the pool holds.
void check_shown() {
  const rt::ParticleEmitterPlacement here{};
  rt::ParticleSystemDesc steady = still(64.0F); // one a step
  steady.maxParticles = 2U;
  rt::ParticlePool pool{};
  static_cast<void>(pool.reset(2U, 1U));
  g_tests.check((pool.shown_count(0.0F) == 0U) && (pool.shown_count(1.0F) == 0U),
                "an empty pool shows nothing");
  rt::ParticleEmitterPlacement there{};
  there.position = Vec3(3.0F, 2.0F, 1.0F);
  run(pool, steady, there, 1);
  g_tests.check((pool.shown_count(0.0F) == 0U) &&
                    (pool.shown_count(0.999F) == 0U) &&
                    (pool.shown_count(1.0F) == 1U),
                "a step's first particle shows at its end");
  const Vec3 begin = pool.look(steady, there, 0U, 0.5F).position;
  const Vec3 end = pool.look(steady, there, 0U).position;
  g_tests.check((begin.x == end.x) && (begin.y == end.y) &&
                    (begin.z == end.z) && (end.x > 1.0F),
                "and is where it was let go before that");
  run(pool, steady, here, 2);
  g_tests.check((pool.alive_count() == 2U) && (pool.shown_count(0.5F) == 1U) &&
                    (pool.shown_count(1.0F) == 2U),
                "a full pool shows what it kept until then");
  pool.stop();
  run(pool, steady, here, 1);
  g_tests.check(pool.shown_count(0.0F) == 2U,
                "a step that emits nothing shows every particle from its start");
  pool.play();
  run(pool, steady, here, 1);
  pool.clear();
  g_tests.check((pool.shown_count(0.0F) == 0U) && (pool.shown_count(1.0F) == 0U),
                "a cleared pool shows nothing");
}

/// EXPECTATION (#1692): a particle that bounces is on or above the ground at
/// every moment of the step it bounces in, though it leaves that step upwards
/// from the ground.
void check_bounce_between_steps() {
  rt::ParticleSystemDesc desc = thrown();
  desc.speed = rt::ParticleRange{0.0F, 0.0F};
  desc.lifetime = rt::ParticleRange{100.0F, 100.0F};
  desc.groundCollision = true;
  desc.bounce = 0.75F;
  rt::ParticleEmitterPlacement high{};
  high.position = Vec3(0.0F, 2.0F, 0.0F);
  rt::ParticlePool pool{};
  static_cast<void>(pool.reset(4U, 3U));
  int bounces = 0;
  bool below = false;
  for (int step = 0; step < 256; ++step) {
    const float speed =
        (pool.alive_count() > 0U) ? pool.particles()[0].velocity.y : 0.0F;
    pool.step(desc, high, kStep);
    bounces += ((speed < 0.0F) && (pool.particles()[0].velocity.y > 0.0F)) ? 1 : 0;
    for (const float alpha : {0.0F, 0.25F, 0.5F, 0.75F, 1.0F}) {
      below = below || (pool.look(desc, high, 0U, alpha).position.y < 0.0F);
    }
  }
  g_tests.check((bounces >= 3) && !below,
                "a bouncing particle never shows below the ground");
}

void check_determinism() {
  rt::ParticleSystemDesc desc = every_member_set();
  desc.looping = true;
  rt::ParticleEmitterPlacement placement{};
  placement.position = Vec3(1.0F, 2.0F, 3.0F);
  for (const rt::ParticleShape shape :
       {rt::ParticleShape::Point, rt::ParticleShape::Sphere,
        rt::ParticleShape::Cone, rt::ParticleShape::Box}) {
    desc.shape = shape;
    rt::ParticlePool a{};
    rt::ParticlePool b{};
    rt::ParticlePool c{};
    static_cast<void>(a.reset(300U, 42U));
    static_cast<void>(b.reset(300U, 42U));
    static_cast<void>(c.reset(300U, 43U));
    run(a, desc, placement, 200);
    run(b, desc, placement, 200);
    run(c, desc, placement, 200);
    g_tests.check((a.alive_count() > 0U) && (a.state_hash() == b.state_hash()),
                  "the same seed and steps give the same particles");
    g_tests.check(a.state_hash() != c.state_hash(),
                  "another seed gives other particles");
  }
}

} // namespace

/// Runs the asset and simulation checks.
int main() {
  check_round_trip();
  check_equality();
  check_clamping();
  check_refusals();
  check_curves();
  check_save_carries_unknown_members();
  check_emission();
  check_motion();
  check_overflow_and_space();
  check_look();
  check_between_steps();
  check_shown();
  check_bounce_between_steps();
  check_determinism();
  return g_tests.finish("particle_system");
}
