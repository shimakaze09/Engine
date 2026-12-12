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
//   bit from the same seed.

#include "../test_harness.h"

#include "engine/core/json.h"
#include "engine/core/vfs.h"
#include "engine/runtime/particle_simulation.h"
#include "engine/runtime/particle_system.h"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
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
  const Vec4 middle = rt::particle_color_at(desc, 0.5F);
  const Vec4 after = rt::particle_color_at(desc, 1.0F);
  g_tests.check((before.x == 1.0F) && (before.w == 1.0F),
                "before the first key the first key holds");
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
  check_refusals();
  check_curves();
  check_save_carries_unknown_members();
  check_emission();
  check_motion();
  check_overflow_and_space();
  check_look();
  check_determinism();
  return g_tests.finish("particle_system");
}
