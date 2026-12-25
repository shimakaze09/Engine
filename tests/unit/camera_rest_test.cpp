// What the cameras show while no time passes (#1699). An editor that is not
// playing has nothing to go on from: a cut shows the live camera fully live
// at once and every spring arm at the length it comes to rest at. A paused
// game stands still: a hand-over under way keeps its pose however often it
// is evaluated and then goes on as if there had been no pause. Before, both
// were an evaluation over zero seconds, in which a switch between two live
// cameras never began, a hand-over under way crept on with every frame
// drawn, and an arm changed its length only to come in before a wall, for
// good. The arm's length now is found by its updates and never authored, so
// a new arm starts at rest too. A speed of 0 is at rest in this sense as
// well (#1703): a camera with no blend speed is cut to and an arm with no
// lag speed has its length at once, where the one was never shown and the
// other never came out again.

#include "engine/core/logging.h"
#include "engine/core/service_locator.h"
#include "engine/math/interpolation.h"
#include "engine/runtime/camera_component_update.h"
#include "engine/runtime/camera_manager.h"
#include "engine/runtime/scripting_bridge.h"
#include "engine/runtime/spring_arm_update.h"
#include "engine/runtime/world.h"
#include "engine/scripting/scripting.h"
#include "scripting_test_hooks.h"

#include "../test_harness.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <new>

namespace {

namespace math = engine::math;
namespace rt = engine::runtime;

using engine::math::Vec3;

engine::tests::TestContext g_tests;

constexpr rt::Entity kFirst{1U, 1U};
constexpr rt::Entity kSecond{2U, 1U};
/// A frame of play. With the blend speeds below every share of the view and
/// every pose between two cameras is a float exactly.
constexpr float kStep = 1.0F / 16.0F;
constexpr float kBlendSpeed = 2.0F;
constexpr float kShare = kBlendSpeed * kStep;

bool same(const Vec3 &a, const Vec3 &b) noexcept {
  return (a.x == b.x) && (a.y == b.y) && (a.z == b.z);
}

/// Whether two evaluated cameras draw the same view.
bool same_view(const rt::CameraEntry &a, const rt::CameraEntry &b) noexcept {
  return same(a.position, b.position) && same(a.target, b.target) &&
         same(a.up, b.up) && (a.fovRadians == b.fovRadians) &&
         (a.nearPlane == b.nearPlane) && (a.farPlane == b.farPlane) &&
         (a.orthographicSize == b.orthographicSize) &&
         (a.projection == b.projection);
}

/// A camera at `x` whose every part differs from another place's.
rt::CameraEntry camera_at(float x) noexcept {
  rt::CameraEntry entry{};
  entry.position = Vec3(x, 1.0F, 0.0F);
  entry.target = Vec3(x, 1.0F, -1.0F);
  entry.fovRadians = 1.0F + (x / 64.0F);
  entry.nearPlane = 1.0F + (x / 32.0F);
  entry.farPlane = 128.0F + x;
  entry.orthographicSize = 4.0F + (x / 16.0F);
  entry.blendSpeed = kBlendSpeed;
  return entry;
}

/// The view `share` of the way from `from` to `to`.
rt::CameraEntry between(const rt::CameraEntry &from, const rt::CameraEntry &to,
                        float share) noexcept {
  rt::CameraEntry view = to;
  view.position = math::lerp(from.position, to.position, share);
  view.target = math::lerp(from.target, to.target, share);
  view.fovRadians = math::lerp(from.fovRadians, to.fovRadians, share);
  view.nearPlane = math::lerp(from.nearPlane, to.nearPlane, share);
  view.farPlane = math::lerp(from.farPlane, to.farPlane, share);
  view.orthographicSize =
      math::lerp(from.orthographicSize, to.orthographicSize, share);
  return view;
}

rt::CameraEntry evaluated(rt::CameraManager &cameras, float dt) noexcept {
  rt::CameraEntry view{};
  cameras.evaluate(dt, &view);
  return view;
}

/// EXPECTATION: after a cut the live camera is the whole view at once, and
/// the one shown before has no share left, so going back to it in play is a
/// hand-over from its start.
void check_cut() noexcept {
  const rt::CameraEntry first = camera_at(8.0F);
  const rt::CameraEntry second = camera_at(-16.0F);
  rt::CameraManager cameras{};
  g_tests.check(cameras.push_camera(kFirst, first, 1.0F) &&
                    same_view(evaluated(cameras, 0.0F), first),
                "the first camera is shown");
  g_tests.check(cameras.push_camera(kSecond, second, 2.0F),
                "a second is preferred");
  cameras.cut();
  g_tests.check(same_view(evaluated(cameras, 0.0F), second),
                "after a cut the preferred camera is the whole view");
  g_tests.check((cameras.active_camera() != nullptr) &&
                    (cameras.active_camera()->blendWeight == 1.0F),
                "and it is fully live, so its image is finished as it says");

  g_tests.check(cameras.push_camera(kSecond, second, 0.0F),
                "the first is preferred again");
  g_tests.check(
      same_view(evaluated(cameras, kStep), between(second, first, kShare)),
      "going back to it in play begins a hand-over");

  g_tests.check(cameras.pop_camera(kFirst), "the first camera goes");
  cameras.cut();
  g_tests.check(same_view(evaluated(cameras, 0.0F), second),
                "after a cut the camera left is the whole view");
}

/// EXPECTATION: a hand-over keeps its pose while no time passes, and is
/// afterwards where one that was never paused is.
void check_paused_hand_over() noexcept {
  const rt::CameraEntry first = camera_at(8.0F);
  const rt::CameraEntry second = camera_at(-16.0F);
  rt::CameraManager paused{};
  rt::CameraManager running{};
  for (rt::CameraManager *cameras : {&paused, &running}) {
    g_tests.check(cameras->push_camera(kFirst, first, 1.0F) &&
                      same_view(evaluated(*cameras, 0.0F), first) &&
                      cameras->push_camera(kSecond, second, 2.0F),
                  "a hand-over is due");
  }
  g_tests.check(same_view(evaluated(paused, 0.0F), first) &&
                    same_view(evaluated(paused, 0.0F), first),
                "with no time passing it does not begin");
  for (int step = 0; step < 3; ++step) {
    static_cast<void>(evaluated(paused, kStep));
    static_cast<void>(evaluated(running, kStep));
  }
  const rt::CameraEntry held = evaluated(paused, 0.0F);
  g_tests.check((held.position.x < first.position.x) &&
                    (held.position.x > second.position.x),
                "it is under way");
  bool still = true;
  for (int frame = 0; frame < 8; ++frame) {
    still = still && same_view(evaluated(paused, 0.0F), held);
  }
  g_tests.check(still, "under way it stands still while no time passes");
  bool together = true;
  for (int step = 0; step < 8; ++step) {
    together = together &&
               same_view(evaluated(paused, kStep), evaluated(running, kStep));
  }
  g_tests.check(together, "and goes on as if there had been no pause");
  // Each step rounds what is left of the way at most once per part.
  constexpr float kRounding = 1.0e-5F;
  g_tests.check(std::fabs(evaluated(paused, 0.0F).position.x -
                          second.position.x) <= kRounding,
                "it ends at the second camera");
}

/// EXPECTATION: a camera that is fully live is followed with no time
/// passing, so what an edit does to it shows while the game is paused.
void check_live_camera_is_followed() noexcept {
  rt::CameraManager cameras{};
  g_tests.check(cameras.push_camera(kFirst, camera_at(8.0F), 1.0F) &&
                    same_view(evaluated(cameras, kStep), camera_at(8.0F)) &&
                    cameras.push_camera(kFirst, camera_at(12.0F), 1.0F),
                "the live camera is moved");
  g_tests.check(same_view(evaluated(cameras, 0.0F), camera_at(12.0F)),
                "the view moves with it at once");
}

/// EXPECTATION: a camera with a blend speed of 0 is the whole view at the
/// next evaluate, whether time passes or not, and gives the view up as
/// quickly; and the evaluate that cut to it, and only that one, says so.
void check_no_blend_speed() noexcept {
  const rt::CameraEntry first = camera_at(8.0F);
  rt::CameraEntry second = camera_at(-16.0F);
  second.blendSpeed = 0.0F;
  for (const float dt : {kStep, 0.0F}) {
    rt::CameraManager cameras{};
    g_tests.check(cameras.push_camera(kFirst, first, 1.0F) &&
                      same_view(evaluated(cameras, dt), first) &&
                      same_view(evaluated(cameras, dt), first) &&
                      !cameras.view_cut() &&
                      cameras.push_camera(kSecond, second, 2.0F),
                  "a camera with no blend speed is preferred");
    g_tests.check(same_view(evaluated(cameras, dt), second) &&
                      (cameras.active_camera()->blendWeight == 1.0F) &&
                      cameras.view_cut(),
                  "it is cut to at once");
    g_tests.check(same_view(evaluated(cameras, dt), second) &&
                      !cameras.view_cut(),
                  "and from then on followed like any other");
  }

  rt::CameraManager cameras{};
  g_tests.check(cameras.push_camera(kSecond, second, 1.0F) &&
                    same_view(evaluated(cameras, kStep), second) &&
                    cameras.push_camera(kFirst, first, 2.0F) &&
                    same_view(evaluated(cameras, kStep),
                              between(second, first, kShare)) &&
                    !cameras.view_cut(),
                "a camera with a blend speed is still blended to from it");
  g_tests.check(cameras.push_camera(kFirst, first, 0.0F) &&
                    same_view(evaluated(cameras, kStep), second) &&
                    cameras.view_cut(),
                "and going back to it is a cut again");
}

/// EXPECTATION: a hand-over that takes no longer than the time passing is a
/// cut, and one that takes any longer is not, not even where it ends.
void check_what_is_a_cut() noexcept {
  const rt::CameraEntry first = camera_at(8.0F);
  rt::CameraManager cameras{};
  static_cast<void>(evaluated(cameras, kStep));
  g_tests.check(!cameras.view_cut(), "no camera is no cut");
  g_tests.check(cameras.push_camera(kFirst, first, 1.0F) &&
                    same_view(evaluated(cameras, kStep), first) &&
                    cameras.view_cut(),
                "the first camera is cut to");
  cameras.cut();
  g_tests.check(same_view(evaluated(cameras, 0.0F), first) &&
                    cameras.view_cut(),
                "and so is the live one after cut");

  rt::CameraEntry quick = camera_at(-16.0F);
  quick.blendSpeed = 1.0F / kStep;
  g_tests.check(cameras.push_camera(kSecond, quick, 2.0F) &&
                    same_view(evaluated(cameras, kStep), quick) &&
                    cameras.view_cut(),
                "a hand-over as long as the step is a cut");

  g_tests.check(cameras.pop_camera(kFirst) && cameras.pop_camera(kSecond),
                "both cameras go");
  static_cast<void>(evaluated(cameras, kStep));
  g_tests.check(!cameras.view_cut(), "no camera left is no cut");

  // Added to the way there from that far off, the second's place is not
  // itself any more; a cut takes it to the bit.
  rt::CameraEntry distant = first;
  distant.position.x = 1.0e6F;
  quick.position.x = 0.1F;
  g_tests.check(math::lerp(distant.position, quick.position, 1.0F).x !=
                    quick.position.x,
                "a way that ends beside the camera");
  g_tests.check(cameras.push_camera(kFirst, distant, 1.0F) &&
                    same_view(evaluated(cameras, kStep), distant) &&
                    cameras.push_camera(kSecond, quick, 2.0F) &&
                    same_view(evaluated(cameras, kStep), quick),
                "and a cut that ends on it");
  g_tests.check(cameras.view_cut(), "it was a cut");
  cameras.clear();
  g_tests.check(!cameras.view_cut(), "a cleared manager has made none");

  quick = camera_at(-16.0F);
  rt::CameraManager slower{};
  quick.blendSpeed = 0.5F / kStep;
  g_tests.check(slower.push_camera(kFirst, first, 1.0F) &&
                    same_view(evaluated(slower, kStep), first) &&
                    slower.push_camera(kSecond, quick, 2.0F),
                "a hand-over of two steps is due");
  g_tests.check(
      same_view(evaluated(slower, kStep), between(first, quick, 0.5F)) &&
          !slower.view_cut(),
      "its first step stands between the two cameras");
  g_tests.check(same_view(evaluated(slower, kStep), quick) &&
                    !slower.view_cut(),
                "and its last comes from there");
}

constexpr float kArmLength = 7.0F;
constexpr float kShortArm = 3.0F;
/// How near a sweep's hit is to the distance worked out by hand.
constexpr float kSweepTolerance = 1.0e-4F;
/// A box this far behind the pivot, 1 m thick, meets a camera 0.25 m round
/// 0.75 m before its middle.
constexpr float kWallPlace = 4.0F;
constexpr float kWallDistance = 3.25F;

/// A Camera on a spring arm that turns about the World's origin and trails
/// along +z, and the World it is in.
struct Rig final {
  std::unique_ptr<rt::World> world;
  rt::Entity camera = rt::kInvalidEntity;
  rt::Entity wall = rt::kInvalidEntity;

  rt::SpringArmComponent &arm() const noexcept {
    return *world->get_spring_arm_ptr(camera);
  }
  rt::CameraComponent &lens() const noexcept {
    return *world->get_camera_component_ptr(camera);
  }
  /// The length the arm has after an update `dt` seconds on.
  float length_after(float dt) const noexcept {
    world->begin_transform_phase();
    world->end_frame_phase();
    rt::update_spring_arm_cameras(*world, dt);
    return arm().currentLength;
  }
  /// How far behind the pivot the view stands, evaluated over no time.
  float view_distance() const noexcept {
    static_cast<void>(length_after(0.0F));
    rt::update_persistent_cameras(*world, 0.0F);
    return evaluated(world->camera_manager(), 0.0F).position.z;
  }
  bool put_wall_up() noexcept {
    rt::Transform place{};
    place.position = Vec3(0.0F, 0.0F, kWallPlace);
    wall = world->create_scene_object(place);
    rt::Collider box{};
    box.halfExtents = Vec3(2.0F, 2.0F, 0.5F);
    return (wall != rt::kInvalidEntity) && world->add_collider(wall, box);
  }
  bool take_wall_down() const noexcept { return world->remove_collider(wall); }
};

bool make_rig(Rig *out) noexcept {
  out->world.reset(new (std::nothrow) rt::World());
  if (out->world == nullptr) {
    return false;
  }
  out->camera = out->world->create_scene_object();
  rt::CameraComponent lens{};
  lens.priority = 1.0F;
  rt::SpringArmComponent arm{};
  arm.armLength = kArmLength;
  arm.offset = Vec3();
  return (out->camera != rt::kInvalidEntity) &&
         out->world->add_camera_component(out->camera, lens) &&
         out->world->add_spring_arm(out->camera, arm);
}

bool at_wall(float length) noexcept {
  return std::fabs(length - kWallDistance) <= kSweepTolerance;
}

/// EXPECTATION: an arm's first update stands it where it comes to rest, and
/// only then has it a length to ease from.
void check_first_update() noexcept {
  Rig rig{};
  if (!make_rig(&rig)) {
    g_tests.fail("a rig");
    return;
  }
  g_tests.check(rig.length_after(kStep) == kArmLength,
                "a new arm starts at its length");
  rig.arm().armLength = kShortArm;
  const float lag = rig.arm().lagSpeed;
  g_tests.check(rig.length_after(0.0F) == kArmLength,
                "with no time passing it does not ease to a new one");
  g_tests.check(rig.length_after(kStep) ==
                    math::exp_decay(kArmLength, kShortArm, lag, kStep),
                "with time it does");

  Rig walled{};
  if (!make_rig(&walled) || !walled.put_wall_up()) {
    g_tests.fail("a rig before a wall");
    return;
  }
  g_tests.check(at_wall(walled.length_after(kStep)),
                "a new arm starts before the wall in its way");
}

/// EXPECTATION: in play an arm comes in at once before a wall, and eases out
/// again as far as there is room.
void check_wall_in_play() noexcept {
  Rig rig{};
  if (!make_rig(&rig) || (rig.length_after(kStep) != kArmLength) ||
      !rig.put_wall_up()) {
    g_tests.fail("a rig before a wall");
    return;
  }
  const float lag = rig.arm().lagSpeed;
  float before = rig.length_after(kStep);
  g_tests.check(at_wall(before), "a wall that comes up brings the arm in");
  rt::Transform place{};
  place.position = Vec3(0.0F, 0.0F, kWallPlace + 1.0F);
  g_tests.check(rig.world->add_transform(rig.wall, place) &&
                    (std::fabs(rig.length_after(kStep) -
                               math::exp_decay(before, kWallDistance + 1.0F,
                                               lag, kStep)) <= kSweepTolerance),
                "a wall further off lets it ease out to there");
  before = rig.arm().currentLength;
  g_tests.check(rig.take_wall_down() &&
                    (rig.length_after(kStep) ==
                     math::exp_decay(before, kArmLength, lag, kStep)),
                "with the wall gone it eases out to its length");
}

/// EXPECTATION: an arm with no lag speed is at rest after every update,
/// whether time passed or not.
void check_arm_without_lag() noexcept {
  for (const float dt : {kStep, 0.0F}) {
    Rig rig{};
    if (!make_rig(&rig)) {
      g_tests.fail("a rig");
      return;
    }
    rig.arm().lagSpeed = 0.0F;
    g_tests.check(rig.length_after(dt) == kArmLength, "it has its length");
    rig.arm().armLength = kShortArm;
    g_tests.check(rig.length_after(dt) == kShortArm, "a shorter one at once");
    rig.arm().armLength = kArmLength;
    g_tests.check(rig.length_after(dt) == kArmLength, "a longer one at once");
    g_tests.check(rig.put_wall_up() && at_wall(rig.length_after(dt)),
                  "a wall brings it in");
    g_tests.check(rig.take_wall_down() && (rig.length_after(dt) == kArmLength),
                  "and with the wall gone it is out again");
  }
}

/// EXPECTATION: an arm whose Camera is off stands nowhere, so switching the
/// Camera on again shows it at rest, not on its way from where it was.
void check_camera_switched_off() noexcept {
  Rig rig{};
  if (!make_rig(&rig) || !rig.put_wall_up()) {
    g_tests.fail("a rig before a wall");
    return;
  }
  g_tests.check(at_wall(rig.length_after(kStep)), "the wall holds the arm in");
  rig.lens().active = false;
  g_tests.check((rig.length_after(kStep) == math::kSpringArmNotPlaced) &&
                    (rig.world->camera_manager().camera_count() == 0U),
                "with its Camera off the arm stands nowhere");
  g_tests.check(rig.take_wall_down(), "the wall goes meanwhile");
  rig.lens().active = true;
  g_tests.check(rig.length_after(kStep) == kArmLength,
                "switched on again the arm is at its length");
}

/// EXPECTATION: cut, a World at rest shows what its cameras and arms are
/// now, whatever they were a frame ago.
void check_world_at_rest() noexcept {
  Rig rig{};
  if (!make_rig(&rig)) {
    g_tests.fail("a rig");
    return;
  }
  rt::Transform place{};
  place.position = Vec3(0.0F, 0.0F, -20.0F);
  const rt::Entity other = rig.world->create_scene_object(place);
  rt::CameraComponent lens{};
  lens.priority = 0.0F;
  if ((other == rt::kInvalidEntity) ||
      !rig.world->add_camera_component(other, lens)) {
    g_tests.fail("a second camera");
    return;
  }
  const auto shown = [&rig]() noexcept {
    rt::cut_cameras(*rig.world);
    return rig.view_distance();
  };
  g_tests.check(shown() == kArmLength, "the rig is shown at its length");
  rig.arm().armLength = kShortArm;
  g_tests.check(shown() == kShortArm, "a shorter arm shows at once");
  rig.arm().armLength = kArmLength;
  g_tests.check(shown() == kArmLength, "a longer arm shows at once");
  g_tests.check(rig.put_wall_up() && at_wall(shown()),
                "a wall in the way brings the camera in");
  g_tests.check(rig.take_wall_down() && (shown() == kArmLength),
                "with the wall gone it is out again");
  rig.world->get_camera_component_ptr(other)->priority = 2.0F;
  g_tests.check(shown() == place.position.z,
                "another camera preferred is shown at once");
  rig.world->get_camera_component_ptr(other)->active = false;
  g_tests.check(shown() == kArmLength, "and so is the one left when it is off");
}

/// Whether some entity carries the name a script reports by.
bool named(const rt::World &world, const char *name) noexcept {
  return world.find_entity_by_name(name) != rt::kInvalidEntity;
}

/// EXPECTATION: a script reads the length the arm has now, which until the
/// arm stands anywhere is the one it was given.
void check_script() noexcept {
  constexpr const char *kPath = "camera_rest_test.lua";
  constexpr const char *kScript =
      "local function report(ok, name)\n"
      "  engine.set_name(engine.spawn_entity(), ok and name or 'wrong')\n"
      "end\n"
      "function on_add()\n"
      "  rig = engine.spawn_entity()\n"
      "  local ok = engine.add_camera_component(rig, 1.0, 0.1, 100, 1.0)\n"
      "  ok = engine.add_spring_arm(rig, 6, 0, 0, 0) and ok\n"
      "  local given, now = engine.get_spring_arm(rig)\n"
      "  engine.set_name(rig, 'rig')\n"
      "  report(ok and given == 6 and now == 6, 'given')\n"
      "end\n"
      "function on_look()\n"
      "  local given, now = engine.get_spring_arm(rig)\n"
      "  report(given == 6 and now == 2.5, 'now')\n"
      "end\n";
  std::unique_ptr<rt::World> world(new (std::nothrow) rt::World());
  std::ofstream(kPath, std::ios::binary) << kScript;
  engine::core::ServiceLocator locator{};
  if ((world == nullptr) || !engine::scripting::initialize_scripting()) {
    g_tests.fail("scripting starts");
    return;
  }
  world->end_frame_phase();
  rt::bind_scripting_runtime(world.get(), locator);
  g_tests.check(engine::scripting::load_script(kPath) &&
                    engine::scripting::call_script_function("on_add") &&
                    named(*world, "given"),
                "a new arm's length is the one it was given");
  rt::SpringArmComponent *arm =
      world->get_spring_arm_ptr(world->find_entity_by_name("rig"));
  if (arm != nullptr) {
    arm->currentLength = 2.5F;
  }
  g_tests.check((arm != nullptr) &&
                    engine::scripting::call_script_function("on_look") &&
                    named(*world, "now"),
                "a placed arm's is the one it has come to");
  rt::unbind_scripting_runtime(locator);
  engine::scripting::shutdown_scripting();
  static_cast<void>(std::remove(kPath));
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  check_cut();
  check_paused_hand_over();
  check_live_camera_is_followed();
  check_no_blend_speed();
  check_what_is_a_cut();
  check_first_update();
  check_wall_in_play();
  check_arm_without_lag();
  check_camera_switched_off();
  check_world_at_rest();
  check_script();
  engine::core::shutdown_logging();
  return g_tests.finish("camera_rest");
}
