// Pins the blend between two model matrices a moment apart
// (interpolate_transform in engine/math/transform.h), which places everything
// drawn between two fixed steps: its ends, a shape that turns as a whole, one
// that turns under a stretched parent, one that only moves, and one that
// flips, shrinks away or flattens. What the blend asks of a matrix is pinned
// beside it: how far its axes are from square, and whether it mirrors; so is
// where a direction on the object points, a lamp's or a capture's, how a thing
// below a mirrored parent is turned and which way a view from it looks, and the
// turn an object makes from one matrix to the other.

#include "../test_harness.h"
#include "engine/math/transform.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace {

namespace math = engine::math;
using math::Mat4;
using math::Quat;
using math::Vec3;

engine::tests::TestContext g_tests;

/// A few dozen roundings, each of 6e-8, of numbers up to the three metres the
/// longest axis here reaches.
constexpr float kRounding = 32.0F * 6.0e-8F * 3.0F;
constexpr float kDegree = 3.14159265F / 180.0F;

Mat4 turned(const Vec3 &axis, float degrees) noexcept {
  return math::to_mat4(math::from_axis_angle(axis, degrees * kDegree));
}

Mat4 scaled(float x, float y, float z) noexcept {
  return math::compose_trs(Vec3(), Quat(), Vec3(x, y, z));
}

/// `basis` standing at `place`.
Mat4 at(Mat4 basis, const Vec3 &place) noexcept {
  basis.columns[3] = math::Vec4(place.x, place.y, place.z, 1.0F);
  return basis;
}

/// The longest distance between the two matrices' axes, one by one.
float basis_apart(const Mat4 &lhs, const Mat4 &rhs) noexcept {
  float longest = 0.0F;
  for (std::size_t axis = 0U; axis < 3U; ++axis) {
    const math::Vec4 &a = lhs.columns[axis];
    const math::Vec4 &b = rhs.columns[axis];
    longest =
        std::max(longest, math::length(Vec3(a.x - b.x, a.y - b.y, a.z - b.z)));
  }
  return longest;
}

bool stands_at(const Mat4 &value, const Vec3 &place) noexcept {
  const math::Vec4 &column = value.columns[3];
  return (column.x == place.x) && (column.y == place.y) &&
         (column.z == place.z) && (column.w == 1.0F);
}

/// The shapes a scene can make of a mesh: its own size, a mirror image, and
/// either as the tilted child of a stretched parent.
struct Shape final {
  const char *name = "";
  Mat4 basis{};
};

const Shape *shapes() noexcept {
  static const Mat4 tilt = turned(Vec3(0.0F, 0.0F, 1.0F), 40.0F);
  static const Shape all[] = {
      {"plain", scaled(1.0F, 2.0F, 3.0F)},
      {"mirrored", scaled(-1.0F, 2.0F, 3.0F)},
      {"sheared", math::mul(scaled(3.0F, 1.0F, 1.0F), tilt)},
      {"sheared and mirrored", math::mul(scaled(2.0F, -1.0F, 1.0F), tilt)}};
  return all;
}
constexpr std::size_t kShapes = 4U;

/// EXPECTATION: a shape that turns as a whole, by nearly half a turn here, is
/// that shape all the way, turned as far as the time that has gone by, and
/// stands on the line between its places; at the ends it is what it was and
/// what it becomes.
void check_whole_turns() noexcept {
  const Vec3 axis(1.0F, 2.0F, 3.0F);
  const Mat4 start = turned(Vec3(0.0F, 1.0F, 0.0F), 25.0F);
  for (std::size_t i = 0U; i < kShapes; ++i) {
    const Shape &shape = shapes()[i];
    const auto after = [&](float degrees) noexcept {
      return math::mul(turned(axis, degrees), math::mul(start, shape.basis));
    };
    const Mat4 from = at(after(0.0F), Vec3(0.0F, 8.0F, -4.0F));
    const Mat4 to = at(after(170.0F), Vec3(16.0F, 0.0F, -4.0F));
    float furthest = 0.0F;
    bool placed = true;
    for (int quarter = 0; quarter <= 4; ++quarter) {
      const float alpha = 0.25F * static_cast<float>(quarter);
      const Mat4 blend = math::interpolate_transform(from, to, alpha);
      furthest = std::max(furthest, basis_apart(blend, after(170.0F * alpha)));
      placed = placed && stands_at(blend, Vec3(16.0F * alpha,
                                               8.0F - (8.0F * alpha), -4.0F));
    }
    g_tests.check(furthest <= kRounding, shape.name);
    g_tests.check(placed, "a turning shape moves along a straight line");
  }
}

/// EXPECTATION: a shape that grows while it turns is halfway turned at half
/// the growth.
void check_growing_turn() noexcept {
  const Vec3 axis(0.0F, 1.0F, 0.0F);
  const Mat4 from = scaled(1.0F, 1.0F, -1.0F);
  const Mat4 to = math::mul(turned(axis, 90.0F), scaled(3.0F, 2.0F, -1.0F));
  const Mat4 half = math::mul(turned(axis, 45.0F), scaled(2.0F, 1.5F, -1.0F));
  g_tests.check(basis_apart(math::interpolate_transform(from, to, 0.5F),
                            half) <= kRounding,
                "half the growth at half the turn");
}

/// A child that turns about `axis` under a parent with this `stretch`.
struct StretchedTurn final {
  Vec3 axis{};
  Vec3 stretch{};
};

/// EXPECTATION: a child that turns under a stretched parent, six degrees a
/// step from wherever it stands, is never further from where it would be than
/// a straight line between the steps is, h * h / 8 of the longest axis,
/// whichever two of its axes lean. Turning it along the arc of the rotations
/// taken from its sheared axes would be eight times that off.
void check_turn_under_stretched_parent() noexcept {
  constexpr float kStep = 6.0F;
  constexpr float kTurn = kStep * kDegree;
  const StretchedTurn turns[] = {
      {Vec3(1.0F, 0.0F, 0.0F), Vec3(1.0F, 3.0F, 1.0F)},
      {Vec3(0.0F, 1.0F, 0.0F), Vec3(3.0F, 1.0F, 1.0F)},
      {Vec3(0.0F, 0.0F, 1.0F), Vec3(3.0F, 1.0F, 1.0F)},
      {Vec3(0.0F, 1.0F, 0.0F), Vec3(3.0F, 1.0F, -1.0F)}};
  for (const StretchedTurn &turn : turns) {
    const Vec3 &stretch = turn.stretch;
    const Mat4 parent = scaled(stretch.x, stretch.y, stretch.z);
    const auto after = [&](float degrees) noexcept {
      return math::mul(parent, turned(turn.axis, degrees));
    };
    float furthest = 0.0F;
    float atTheEnds = 0.0F;
    for (int i = 0; i < 52; ++i) {
      const float begin = 7.0F * static_cast<float>(i);
      const Mat4 from = after(begin);
      const Mat4 to = after(begin + kStep);
      for (const float alpha : {0.25F, 0.5F, 0.75F}) {
        const Mat4 blend = math::interpolate_transform(from, to, alpha);
        furthest = std::max(furthest,
                            basis_apart(blend, after(begin + (kStep * alpha))));
      }
      atTheEnds = std::max(
          {atTheEnds,
           basis_apart(math::interpolate_transform(from, to, 0.0F), from),
           basis_apart(math::interpolate_transform(from, to, 1.0F), to)});
    }
    g_tests.check(furthest <= ((kTurn * kTurn / 8.0F) * 3.0F) + kRounding,
                  "a child turns evenly under a stretched parent");
    g_tests.check(atTheEnds <= kRounding, "and ends each step where it is");
  }
}

/// EXPECTATION: what stands still or only moves keeps its basis to the bit at
/// any moment, so nothing that does not turn shimmers.
void check_still_and_sliding() noexcept {
  for (std::size_t i = 0U; i < kShapes; ++i) {
    const Mat4 from = at(shapes()[i].basis, Vec3(0.0F, 4.0F, 0.0F));
    const Mat4 to = at(shapes()[i].basis, Vec3(8.0F, 0.0F, 0.0F));
    const Mat4 still = math::interpolate_transform(to, to, 0.3F);
    const Mat4 slid = math::interpolate_transform(from, to, 0.25F);
    g_tests.check(math::same_basis(still, to) &&
                      stands_at(still, Vec3(8.0F, 0.0F, 0.0F)),
                  "a shape that stands still is as it stands");
    g_tests.check(math::same_basis(slid, to) &&
                      stands_at(slid, Vec3(2.0F, 3.0F, 0.0F)),
                  "one that moves is so a quarter of the way along");
  }
}

/// EXPECTATION: a shape that has become its mirror image shows as that from
/// the start of the step, never flattened on the way.
void check_flip() noexcept {
  const Mat4 from = at(scaled(1.0F, 1.0F, 1.0F), Vec3(0.0F, 0.0F, 0.0F));
  const Mat4 to = at(math::mul(turned(Vec3(0.0F, 1.0F, 0.0F), 30.0F),
                               scaled(-1.0F, 1.0F, 1.0F)),
                     Vec3(4.0F, 0.0F, 0.0F));
  for (const float alpha : {0.0F, 0.5F, 1.0F}) {
    const Mat4 blend = math::interpolate_transform(from, to, alpha);
    g_tests.check(math::same_basis(blend, to) &&
                      stands_at(blend, Vec3(4.0F * alpha, 0.0F, 0.0F)),
                  "a flipped shape is flipped all the way");
  }
}

/// EXPECTATION: a shape that shrinks to nothing, or flattens along one axis,
/// is halfway there at half the step, and every number is finite.
void check_vanishing() noexcept {
  const Mat4 turn = turned(Vec3(1.0F, 2.0F, 3.0F), 50.0F);
  const Mat4 full = math::mul(turn, scaled(1.0F, 1.0F, 1.0F));
  const Vec3 left[] = {Vec3(0.0F, 0.0F, 0.0F), Vec3(0.0F, 1.0F, 1.0F),
                       Vec3(1.0F, 0.0F, 1.0F), Vec3(1.0F, 1.0F, 0.0F)};
  for (const Vec3 &size : left) {
    const Mat4 gone = math::mul(turn, scaled(size.x, size.y, size.z));
    const Mat4 half =
        math::mul(turn, scaled(0.5F * (1.0F + size.x), 0.5F * (1.0F + size.y),
                               0.5F * (1.0F + size.z)));
    g_tests.check(basis_apart(math::interpolate_transform(full, gone, 0.5F),
                              half) <= kRounding,
                  "a vanishing shape is half its size at half the step");
    g_tests.check(basis_apart(math::interpolate_transform(gone, full, 0.5F),
                              half) <= kRounding,
                  "and so is one that appears");
  }
}

/// EXPECTATION: the determinant is the size of what becomes of a unit cube,
/// with a sign for its mirror image; an odd number of negative axes, the
/// shape's own and its parents' together, makes one.
void check_determinant() noexcept {
  const Mat4 turn = turned(Vec3(1.0F, 2.0F, 3.0F), 50.0F);
  // Three products of three numbers up to four are rounded and added up.
  constexpr float kVolumeRounding = 24.0F * 1.0e-6F;
  g_tests.check(math::basis_determinant(scaled(2.0F, 3.0F, 4.0F)) == 24.0F,
                "a box's volume");
  const auto volume = [&](float x, float y, float z) noexcept {
    return math::basis_determinant(math::mul(turn, scaled(x, y, z)));
  };
  g_tests.check(std::fabs(volume(2.0F, 3.0F, 4.0F) - 24.0F) <= kVolumeRounding,
                "which turning it leaves");
  g_tests.check((volume(-2.0F, 3.0F, 4.0F) < 0.0F) &&
                    (volume(2.0F, -3.0F, 4.0F) < 0.0F) &&
                    (volume(2.0F, 3.0F, -4.0F) < 0.0F) &&
                    (volume(-2.0F, -3.0F, -4.0F) < 0.0F),
                "one negative axis or three give the mirror image");
  g_tests.check((volume(-2.0F, -3.0F, 4.0F) > 0.0F) &&
                    (volume(2.0F, -3.0F, -4.0F) > 0.0F),
                "two turn it back");
  const Mat4 mirror = scaled(1.0F, -1.0F, 1.0F);
  g_tests.check((math::basis_determinant(math::mul(mirror, turn)) < 0.0F) &&
                    (math::basis_determinant(
                         math::mul(mirror, math::mul(turn, mirror))) > 0.0F),
                "a parent's negative axis counts with the child's own");
  g_tests.check(math::basis_determinant(scaled(2.0F, 0.0F, 4.0F)) == 0.0F,
                "a flattened box has no volume");
}

/// EXPECTATION: a mesh is drawn as its mirror image where it or its parent is
/// mirrored, not where both are or where it is only turned, and a flattened
/// one is not its own mirror image.
void check_mirrors() noexcept {
  const Mat4 turn = turned(Vec3(1.0F, 2.0F, 3.0F), 50.0F);
  const Mat4 mirror = scaled(1.0F, -1.0F, 1.0F);
  g_tests.check(math::mirrors(math::mul(turn, mirror)) &&
                    math::mirrors(math::mul(mirror, turn)),
                "one mirror, the shape's own or its parent's");
  g_tests.check(!math::mirrors(turn) &&
                    !math::mirrors(math::mul(mirror, math::mul(turn, mirror))),
                "no mirror, or two");
  g_tests.check(!math::mirrors(scaled(2.0F, 0.0F, 4.0F)), "a flattened box");
}

/// How far the direction `value`, whatever its length, is from `expected`.
float direction_apart(const Vec3 &value, const Vec3 &expected) noexcept {
  return math::length(
      math::sub(math::normalize(value), math::normalize(expected)));
}

/// EXPECTATION: a direction on an object points where the object's matrix
/// takes it. Straight down on a thing turned a quarter about z is to the
/// right; to the left when its parent is mirrored; and three times as far
/// across as down when the parent stretches a thing turned half as much.
void check_turned_directions() noexcept {
  const Vec3 down(0.0F, -1.0F, 0.0F);
  const Vec3 z(0.0F, 0.0F, 1.0F);
  const Quat quarter = math::from_axis_angle(z, 90.0F * kDegree);
  const Quat eighth = math::from_axis_angle(z, 45.0F * kDegree);
  const Mat4 plain = math::compose_trs(Vec3(4.0F, 5.0F, 6.0F), quarter,
                                       Vec3(2.0F, 2.0F, 2.0F));
  g_tests.check(
      direction_apart(math::turned_direction(plain, quarter, down),
                      Vec3(1.0F, 0.0F, 0.0F)) <= kRounding,
      "as a plain thing is turned, wherever it stands and however large");
  g_tests.check(direction_apart(math::turned_direction(
                                    math::mul(scaled(-1.0F, 1.0F, 1.0F), plain),
                                    quarter, down),
                                Vec3(-1.0F, 0.0F, 0.0F)) <= kRounding,
                "the other way under a mirrored parent");
  g_tests.check(
      direction_apart(math::turned_direction(math::mul(scaled(3.0F, 1.0F, 1.0F),
                                                       math::to_mat4(eighth)),
                                             eighth, down),
                      Vec3(3.0F, -1.0F, 0.0F)) <= kRounding,
      "toward the length of a stretched parent");
}

/// EXPECTATION: an object that is scaled to nothing, or whose matrix takes
/// away just the axis the direction lies along, points it as it is turned; one
/// that is merely tiny as its matrix says.
void check_flattened_directions() noexcept {
  const Vec3 down(0.0F, -1.0F, 0.0F);
  const Quat quarter =
      math::from_axis_angle(Vec3(0.0F, 0.0F, 1.0F), 90.0F * kDegree);
  const Vec3 right(1.0F, 0.0F, 0.0F);
  const Vec3 gone[] = {Vec3(0.0F, 0.0F, 0.0F), Vec3(1.0F, 0.0F, 1.0F)};
  for (const Vec3 &scale : gone) {
    const Mat4 flat = math::compose_trs(Vec3(), quarter, scale);
    g_tests.check(direction_apart(math::turned_direction(flat, quarter, down),
                                  right) <= kRounding,
                  "flattened, as the rotation says");
  }
  const Mat4 tiny = math::mul(
      scaled(-1.0F, 1.0F, 1.0F),
      math::compose_trs(Vec3(), quarter, Vec3(1.0e-4F, 1.0e-4F, 1.0F)));
  g_tests.check(direction_apart(math::turned_direction(tiny, quarter, down),
                                Vec3(-1.0F, 0.0F, 0.0F)) <= kRounding,
                "tiny, as the matrix says");
}

/// EXPECTATION (#1690): below a parent mirrored along any of its axes a
/// child's world rotation and scale make up the matrix the two have together,
/// the local rotation comes out of the world one again, and the rotation a
/// view goes by looks along that matrix's -z with its +y up.
void check_mirrored_children() noexcept {
  const Quat parent =
      math::from_axis_angle(Vec3(0.0F, 0.6F, 0.8F), 50.0F * kDegree);
  const Quat local =
      math::from_axis_angle(Vec3(0.6F, 0.0F, 0.8F), 70.0F * kDegree);
  for (unsigned axes = 0U; axes < 8U; ++axes) {
    const Vec3 mirror(((axes & 1U) != 0U) ? -1.0F : 1.0F,
                      ((axes & 2U) != 0U) ? -1.0F : 1.0F,
                      ((axes & 4U) != 0U) ? -1.0F : 1.0F);
    const Mat4 together = math::mul(math::compose_trs(Vec3(), parent, mirror),
                                    math::to_mat4(local));
    const Quat world = math::child_rotation(parent, mirror, local);
    g_tests.check(basis_apart(math::compose_trs(Vec3(), world, mirror),
                              together) <= kRounding,
                  "rotation and scale make up the matrix");
    g_tests.check(
        basis_apart(math::to_mat4(math::local_rotation(parent, mirror, world)),
                    math::to_mat4(local)) <= kRounding,
        "the local rotation comes out again");
    const Quat facing = math::facing_rotation(world, mirror);
    g_tests.check((direction_apart(math::forward(facing),
                                   math::transform_vector(
                                       together, Vec3(0.0F, 0.0F, -1.0F))) <=
                   kRounding) &&
                      (direction_apart(math::up(facing),
                                       math::transform_vector(
                                           together, Vec3(0.0F, 1.0F, 0.0F))) <=
                       kRounding),
                  "a view looks the way the model does");
  }
}

/// EXPECTATION: without a mirror, or with all three axes mirrored, a child is
/// turned to the bit as the product of the two rotations says, and a view goes
/// by an unmirrored thing's rotation as it is.
void check_plain_children() noexcept {
  const auto same = [](const Quat &lhs, const Quat &rhs) noexcept {
    return (lhs.x == rhs.x) && (lhs.y == rhs.y) && (lhs.z == rhs.z) &&
           (lhs.w == rhs.w);
  };
  const Vec3 plain(2.0F, 1.0F, 3.0F);
  const Vec3 inverted(-2.0F, -1.0F, -3.0F);
  bool turned_alike = true;
  bool looked_alike = true;
  for (int i = 1; i <= 50; ++i) {
    const float turn = static_cast<float>(i) * kDegree;
    const Quat parent =
        math::from_axis_angle(Vec3(0.0F, 0.6F, 0.8F), 7.0F * turn);
    const Quat local =
        math::from_axis_angle(Vec3(0.6F, 0.0F, 0.8F), 11.0F * turn);
    const Quat product = math::normalize(math::mul(parent, local));
    turned_alike = turned_alike &&
                   same(math::child_rotation(parent, plain, local), product) &&
                   same(math::child_rotation(parent, inverted, local), product);
    looked_alike =
        looked_alike && same(math::facing_rotation(product, plain), product);
  }
  g_tests.check(turned_alike, "the product of the two");
  g_tests.check(looked_alike, "looked along as it is");
}

/// EXPECTATION: the axes of a child turned 45 degrees under a parent three
/// times as long stand at an angle whose cosine is 4/5, wherever the whole
/// has turned; those of what does not shear are square.
void check_axis_cosines() noexcept {
  const Mat4 child = math::mul(scaled(3.0F, 1.0F, 1.0F),
                               turned(Vec3(0.0F, 1.0F, 0.0F), 45.0F));
  const Vec3 leaning = math::axis_cosines(child);
  g_tests.check((std::fabs(leaning.x) <= kRounding) &&
                    (std::fabs(leaning.y - 0.8F) <= kRounding) &&
                    (std::fabs(leaning.z) <= kRounding),
                "a stretched child's axes lean");
  const Mat4 turn = turned(Vec3(1.0F, 2.0F, 3.0F), 50.0F);
  g_tests.check(
      math::same_shear(math::axis_cosines(math::mul(turn, child)), leaning),
      "alike however the whole has turned");
  g_tests.check(math::same_shear(math::axis_cosines(math::mul(
                                     turn, scaled(-1.0F, 2.0F, 3.0F))),
                                 Vec3()),
                "a mirrored box's axes are square");
  g_tests.check(!math::same_shear(leaning, Vec3()),
                "leaning axes are not square ones");
}

/// EXPECTATION: whatever its shape, an object has made the turn that takes the
/// one matrix to the other, wherever it went meanwhile; none when its basis is
/// the same, and none to or from a flattened one, which is not turned any way.
void check_turns_between() noexcept {
  const Mat4 before = turned(Vec3(0.0F, 1.0F, 1.0F), 35.0F);
  const Mat4 turn = turned(Vec3(1.0F, 2.0F, 3.0F), 50.0F);
  const Vec3 axes[] = {Vec3(1.0F, 0.0F, 0.0F), Vec3(0.0F, 1.0F, 0.0F),
                       Vec3(0.0F, 0.0F, 1.0F)};
  for (std::size_t shape = 0U; shape < kShapes; ++shape) {
    const Mat4 basis = math::mul(before, shapes()[shape].basis);
    const Mat4 from = at(basis, Vec3(1.0F, 2.0F, 3.0F));
    const Quat made = math::turn_between(
        from, at(math::mul(turn, basis), Vec3(-4.0F, 0.0F, 9.0F)));
    bool alike = true;
    for (const Vec3 &axis : axes) {
      alike = alike &&
              (math::length(math::sub(math::rotate_vector(axis, made),
                                      math::transform_vector(turn, axis))) <=
               kRounding);
    }
    g_tests.check(alike, shapes()[shape].name);
    const Quat none =
        math::turn_between(from, at(basis, Vec3(7.0F, 8.0F, 9.0F)));
    g_tests.check((none.x == 0.0F) && (none.y == 0.0F) && (none.z == 0.0F) &&
                      (none.w == 1.0F),
                  "what only moves has not turned");
  }
  const Mat4 flat = scaled(1.0F, 0.0F, 1.0F);
  g_tests.check((math::turn_between(flat, turn).w == 1.0F) &&
                    (math::turn_between(turn, flat).w == 1.0F),
                "nor what is flat before or after");
}

} // namespace

int main() {
  check_whole_turns();
  check_growing_turn();
  check_turn_under_stretched_parent();
  check_still_and_sliding();
  check_flip();
  check_vanishing();
  check_determinant();
  check_mirrors();
  check_turned_directions();
  check_flattened_directions();
  check_mirrored_children();
  check_plain_children();
  check_axis_cosines();
  check_turns_between();
  return g_tests.finish("transform_blend");
}
