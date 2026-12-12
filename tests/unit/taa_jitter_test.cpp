// Verifies the temporal anti-aliasing jitter (renderer/src/taa_jitter.h):
//
// - the Halton sequence gives its known first elements in bases 2 and 3,
//   0 at index 0, and treats a base under 2 as 2;
// - the jitter of every sequence position lies within half a pixel, its
//   eight positions are distinct and average near the pixel centre, the
//   sequence repeats after eight, and a size under a pixel jitters
//   nothing;
// - a jittered projection moves a projected point by exactly the jitter in
//   NDC, perspective or orthographic, and leaves its depth alone.

#include "../test_harness.h"

#include "taa_jitter.h"

#include "engine/math/mat4.h"
#include "engine/math/transform.h"

#include <cmath>
#include <initializer_list>

namespace {

namespace rd = engine::renderer;
using engine::math::Mat4;
using engine::math::Vec2;
using engine::math::Vec4;

engine::tests::TestContext g_tests;

bool near(float a, float b, float tolerance) noexcept {
  return std::fabs(a - b) <= tolerance;
}

void check_halton() {
  // Base 2: 1/2, 1/4, 3/4, 1/8, 5/8; base 3: 1/3, 2/3, 1/9, 4/9.
  g_tests.check((rd::halton(1U, 2U) == 0.5F) && (rd::halton(2U, 2U) == 0.25F) &&
                    (rd::halton(3U, 2U) == 0.75F) &&
                    (rd::halton(4U, 2U) == 0.125F) &&
                    (rd::halton(5U, 2U) == 0.625F),
                "base 2 mirrors the binary digits");
  g_tests.check(near(rd::halton(1U, 3U), 1.0F / 3.0F, 1.0e-6F) &&
                    near(rd::halton(2U, 3U), 2.0F / 3.0F, 1.0e-6F) &&
                    near(rd::halton(3U, 3U), 1.0F / 9.0F, 1.0e-6F) &&
                    near(rd::halton(4U, 3U), 4.0F / 9.0F, 1.0e-6F),
                "base 3 mirrors the ternary digits");
  g_tests.check((rd::halton(0U, 2U) == 0.0F) &&
                    (rd::halton(3U, 0U) == rd::halton(3U, 2U)) &&
                    (rd::halton(3U, 1U) == rd::halton(3U, 2U)),
                "index 0 is 0 and a base under 2 is 2");
}

void check_jitter() {
  constexpr int kWidth = 640;
  constexpr int kHeight = 360;
  const float halfPixelX = 1.0F / static_cast<float>(kWidth);
  const float halfPixelY = 1.0F / static_cast<float>(kHeight);
  Vec2 sum{};
  bool within = true;
  bool distinct = true;
  for (std::uint32_t i = 0U; i < rd::kTaaJitterSamples; ++i) {
    const Vec2 j = rd::taa_jitter(i, kWidth, kHeight);
    within = within && (std::fabs(j.x) < halfPixelX) &&
             (std::fabs(j.y) < halfPixelY);
    for (std::uint32_t k = 0U; k < i; ++k) {
      const Vec2 other = rd::taa_jitter(k, kWidth, kHeight);
      distinct = distinct && ((other.x != j.x) || (other.y != j.y));
    }
    sum.x += j.x;
    sum.y += j.y;
    const Vec2 again = rd::taa_jitter(i + rd::kTaaJitterSamples, kWidth,
                                      kHeight);
    g_tests.check((again.x == j.x) && (again.y == j.y),
                  "the sequence repeats after kTaaJitterSamples");
  }
  g_tests.check(within, "every jitter lies within half a pixel");
  g_tests.check(distinct, "the eight positions are distinct");
  // Eight Halton points are not exactly centred; their mean is within a
  // tenth of a pixel of the centre.
  g_tests.check((std::fabs(sum.x / 8.0F) < 0.2F * halfPixelX) &&
                    (std::fabs(sum.y / 8.0F) < 0.2F * halfPixelY),
                "the positions average near the pixel centre");
  const Vec2 none = rd::taa_jitter(3U, 0, 360);
  g_tests.check((none.x == 0.0F) && (none.y == 0.0F),
                "a size under a pixel jitters nothing");
}

/// The NDC position `projection` takes `point` to.
Vec4 project(const Mat4 &projection, const Vec4 &point) noexcept {
  const Vec4 clip = engine::math::mul(projection, point);
  return Vec4(clip.x / clip.w, clip.y / clip.w, clip.z / clip.w, 1.0F);
}

void check_projection() {
  const Vec2 jitter(0.0123F, -0.0071F);
  const Vec4 point(0.7F, -0.4F, -5.0F, 1.0F);
  for (const Mat4 &projection :
       {engine::math::perspective(1.0F, 1.6F, 0.1F, 100.0F),
        engine::math::ortho(-4.0F, 4.0F, -2.5F, 2.5F, 0.1F, 100.0F)}) {
    const Vec4 plain = project(projection, point);
    const Vec4 shifted =
        project(rd::jitter_projection(projection, jitter), point);
    g_tests.check(near(shifted.x - plain.x, jitter.x, 1.0e-5F) &&
                      near(shifted.y - plain.y, jitter.y, 1.0e-5F) &&
                      (shifted.z == plain.z),
                  "a jittered projection moves a point by the jitter in NDC "
                  "and keeps its depth");
  }
}

} // namespace

int main() {
  check_halton();
  check_jitter();
  check_projection();
  return g_tests.finish("taa_jitter");
}
