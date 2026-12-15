// Pins the Post Process Volume rules (post_volume.h) and their ingress:
//
// - a volume weighs its full weight inside its box and for a global
//   volume, falls linearly to none over its blend distance outside, and
//   is a hard edge with no blend distance; distance is measured along the
//   box's own axes, so a box turned 90 degrees and scaled twice blends as
//   placed;
// - blending moves the exposure in stops, fades a grade only one side has
//   by its strength, makes two transforms or two LUTs two looks mixed by
//   the weight, and takes the larger share whole over a blend of two;
// - the World and the scene reader refuse a volume with a negative
//   extent, a negative blend distance or a weight outside [0, 1], and the
//   reader's refusal leaves the World as it was.

#include "../test_harness.h"

#include "engine/math/quat.h"
#include "engine/math/transform.h"
#include "engine/runtime/post_volume.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

#include <cmath>
#include <cstring>
#include <memory>
#include <new>

namespace {

namespace rt = engine::runtime;
namespace rd = engine::renderer;
namespace m = engine::math;

engine::tests::TestContext g_tests;

bool near(float a, float b) { return std::fabs(a - b) <= 1e-5F; }

rt::PostVolumeComponent unit_volume() {
  rt::PostVolumeComponent volume{};
  volume.halfExtents = m::Vec3(1.0F, 2.0F, 3.0F);
  volume.blendDistance = 4.0F;
  volume.weight = 0.8F;
  return volume;
}

void check_weights() {
  const rt::PostVolumeComponent volume = unit_volume();
  const m::Mat4 origin = m::Mat4();
  g_tests.check(
      near(rt::post_volume_weight(volume, origin, m::Vec3(0.9F, -1.9F, 2.9F)),
           0.8F),
      "inside the box the full weight");
  g_tests.check(
      near(rt::post_volume_weight(volume, origin, m::Vec3(3.0F, 0.0F, 0.0F)),
           0.4F),
      "2 m past a 4 m blend half the weight");
  g_tests.check(
      rt::post_volume_weight(volume, origin, m::Vec3(4.0F, 6.0F, 0.0F)) == 0.0F,
      "3 m and 4 m past along two axes, 5 m out: none");
  g_tests.check(
      near(rt::post_volume_weight(volume, origin, m::Vec3(2.2F, 3.6F, 0.0F)),
           0.4F),
      "1.2 m and 1.6 m past along two axes, 2 m out: half");
  rt::PostVolumeComponent hard = volume;
  hard.blendDistance = 0.0F;
  g_tests.check(
      rt::post_volume_weight(hard, origin, m::Vec3(1.01F, 0.0F, 0.0F)) == 0.0F,
      "a hard edge weighs nothing just outside");
  rt::PostVolumeComponent global = volume;
  global.global = true;
  g_tests.check(
      near(rt::post_volume_weight(global, origin, m::Vec3(1000.0F, 0.0F, 0.0F)),
           0.8F),
      "a global volume weighs everywhere");
  // Turned a quarter about y and scaled twice, the box's x half extent of
  // 1 runs 2 m along world z and its z of 3 runs 6 m along world x.
  const m::Mat4 placed =
      m::compose_trs(m::Vec3(10.0F, 0.0F, 0.0F),
                     m::from_axis_angle(m::Vec3(0.0F, 1.0F, 0.0F), 1.5707964F),
                     m::Vec3(2.0F, 2.0F, 2.0F));
  g_tests.check(
      near(rt::post_volume_weight(volume, placed, m::Vec3(15.9F, 0.0F, 1.9F)),
           0.8F),
      "a turned, scaled box holds what it covers");
  g_tests.check(
      near(rt::post_volume_weight(volume, placed, m::Vec3(10.0F, 0.0F, 4.0F)),
           0.4F),
      "2 m past a turned box's side half the weight");
}

void check_blend() {
  rd::ViewPostSettings dark{};
  dark.exposure = 0.25F;
  rd::ViewPostSettings bright{};
  bright.exposure = 4.0F;
  bright.tonemap = rd::TonemapOperator::Neutral;
  bright.gradingLut = rd::TextureHandle{7U};
  bright.gradingStrength = 0.8F;
  const rd::ViewPostSettings half = rt::blend_view_post(dark, bright, 0.5F);
  g_tests.check(near(half.exposure, 1.0F), "exposure blends in stops");
  g_tests.check((half.tonemap == rd::TonemapOperator::Aces) &&
                    (half.lookTonemap == rd::TonemapOperator::Neutral) &&
                    (half.lookGradingLut == bright.gradingLut) &&
                    near(half.lookGradingStrength, 0.8F) &&
                    near(half.lookBlend, 0.5F),
                "two transforms become two looks mixed by the weight");
  rd::ViewPostSettings brightAces = bright;
  brightAces.tonemap = rd::TonemapOperator::Aces;
  const rd::ViewPostSettings faded =
      rt::blend_view_post(dark, brightAces, 0.5F);
  g_tests.check((faded.gradingLut == bright.gradingLut) &&
                    near(faded.gradingStrength, 0.4F) &&
                    (faded.lookBlend == 0.0F),
                "one transform and one LUT fade the grade in by strength");
  rd::ViewPostSettings other = bright;
  other.gradingLut = rd::TextureHandle{9U};
  other.gradingStrength = 0.4F;
  const rd::ViewPostSettings mixed = rt::blend_view_post(bright, other, 0.75F);
  g_tests.check((mixed.gradingLut == bright.gradingLut) &&
                    near(mixed.gradingStrength, 0.8F) &&
                    (mixed.lookGradingLut == other.gradingLut) &&
                    near(mixed.lookGradingStrength, 0.4F) &&
                    near(mixed.lookBlend, 0.75F),
                "two LUTs become two looks mixed by the weight");
  const rd::ViewPostSettings kept = rt::blend_view_post(half, other, 0.25F);
  const rd::ViewPostSettings taken = rt::blend_view_post(half, other, 0.75F);
  g_tests.check(near(kept.lookBlend, 0.5F) &&
                    (taken.gradingLut == other.gradingLut) &&
                    (taken.lookBlend == 0.0F),
                "a third look takes the side with the larger share");
}

constexpr const char *kRefusedScenes[] = {
    "{\"version\":6,\"entities\":[{\"components\":{\"PostVolume\":"
    "{\"weight\":1.5}}}]}",
    "{\"version\":6,\"entities\":[{\"components\":{\"PostVolume\":"
    "{\"blendDistance\":-1}}}]}",
    "{\"version\":6,\"entities\":[{\"components\":{\"PostVolume\":"
    "{\"halfExtents\":[1,-2,1]}}}]}",
    "{\"version\":6,\"entities\":[{\"components\":{\"PostVolume\":"
    "{\"profile\":7}}}]}",
};

void check_refusals() {
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  const rt::Entity entity = world->create_scene_object();
  rt::PostVolumeComponent bad = unit_volume();
  bad.weight = -0.1F;
  g_tests.check(!world->add_post_volume(entity, bad),
                "the World refuses a weight under 0");
  bad = unit_volume();
  bad.halfExtents.y = NAN;
  g_tests.check(!world->add_post_volume(entity, bad),
                "the World refuses a non-finite extent");
  g_tests.check(world->get_post_volume_ptr(entity) == nullptr,
                "a refused volume is not stored");
  for (const char *scene : kRefusedScenes) {
    std::unique_ptr<rt::World> loaded(new (std::nothrow) rt::World());
    const rt::Entity survivor = loaded->create_scene_object();
    g_tests.check(!rt::load_scene(*loaded, scene, std::strlen(scene)) &&
                      loaded->is_alive(survivor) &&
                      (loaded->alive_entity_count() == 1U),
                  "the reader refuses a malformed volume and keeps the "
                  "World");
  }
}

} // namespace

int main() {
  check_weights();
  check_blend();
  check_refusals();
  return g_tests.finish("post_volume");
}
