// What the World keeps of a Camera, a Spring Arm or a Scene Capture that
// nothing could be seen with (#1703). It took any value: a near plane at
// the eye or behind it, a far plane before the near one, a view of no
// height. The camera manager then refused the Camera on every step, so the
// game showed another one or none, and said only that some camera was
// refused. Now such a value is stored as the nearest that works, with one
// Warning that names the object, the value and both numbers; a scene that
// holds one still loads, and a value that is not finite is refused with
// what the object had left as it was.

#include "engine/core/diagnostic.h"
#include "engine/core/logging.h"
#include "engine/math/camera_lens.h"
#include "engine/runtime/camera_component_update.h"
#include "engine/runtime/camera_manager.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"

#include "../test_harness.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <vector>

namespace {

namespace math = engine::math;
namespace rt = engine::runtime;

using engine::core::LogLevel;
using rt::CameraComponent;
using rt::Entity;
using rt::SceneCaptureComponent;
using rt::SpringArmComponent;
using rt::World;

engine::tests::TestContext g_tests;

constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
constexpr float kInfinity = std::numeric_limits<float>::infinity();
constexpr float kDegree = math::kDetPi / 180.0F;

/// One Warning or Error the engine logged.
struct Logged final {
  LogLevel level = LogLevel::Info;
  rt::PersistentId entity = rt::kInvalidPersistentId;
  std::string message;
};

std::vector<Logged> g_logged;

void note(const engine::core::Diagnostic &record, void *) noexcept {
  if ((record.level == LogLevel::Warning) ||
      (record.level == LogLevel::Error)) {
    g_logged.push_back(
        {record.level, record.entityPersistentId, record.message});
  }
}

bool add(World &world, Entity entity, const CameraComponent &camera) noexcept {
  return world.add_camera_component(entity, camera);
}
bool add(World &world, Entity entity, const SpringArmComponent &arm) noexcept {
  return world.add_spring_arm(entity, arm);
}
bool add(World &world, Entity entity,
         const SceneCaptureComponent &capture) noexcept {
  return world.add_scene_capture_component(entity, capture);
}

/// What `entity` holds; null when it has no such component.
const CameraComponent *held(const World &world, Entity entity,
                            const CameraComponent *) noexcept {
  return world.get_camera_component_ptr(entity);
}
const SpringArmComponent *held(const World &world, Entity entity,
                               const SpringArmComponent *) noexcept {
  return world.get_spring_arm_ptr(entity);
}
const SceneCaptureComponent *held(const World &world, Entity entity,
                                  const SceneCaptureComponent *) noexcept {
  return world.get_scene_capture_component_ptr(entity);
}

bool same(const CameraComponent &a, const CameraComponent &b) noexcept {
  return (a.projection == b.projection) && (a.fovRadians == b.fovRadians) &&
         (a.orthographicSize == b.orthographicSize) &&
         (a.nearPlane == b.nearPlane) && (a.farPlane == b.farPlane) &&
         (a.priority == b.priority) && (a.blendSpeed == b.blendSpeed) &&
         (a.active == b.active) && (a.cullingMask == b.cullingMask) &&
         (a.overlayMask == b.overlayMask);
}
bool same(const SpringArmComponent &a, const SpringArmComponent &b) noexcept {
  return (a.armLength == b.armLength) && (a.offset.x == b.offset.x) &&
         (a.offset.y == b.offset.y) && (a.offset.z == b.offset.z) &&
         (a.lagSpeed == b.lagSpeed) &&
         (a.collisionRadius == b.collisionRadius) &&
         (a.collisionEnabled == b.collisionEnabled);
}
bool same(const SceneCaptureComponent &a,
          const SceneCaptureComponent &b) noexcept {
  return (a.enabled == b.enabled) && (a.width == b.width) &&
         (a.height == b.height) && (a.fovRadians == b.fovRadians) &&
         (a.nearPlane == b.nearPlane) && (a.farPlane == b.farPlane) &&
         (a.cullingMask == b.cullingMask);
}

/// A value nothing could be seen with, under its name in a scene file, and
/// the nearest that works.
template <typename Component> struct Change final {
  const char *name = nullptr;
  float Component::*value = nullptr;
  float given = 0.0F;
  float kept = 0.0F;
};

/// Whether the engine has logged one Warning since the list was emptied: that
/// `entity` had the value `name` changed from `given` to `kept`.
bool warned_once(const World &world, Entity entity, const char *name,
                 float given, float kept) {
  const rt::PersistentId id = world.persistent_id(entity);
  char values[96] = {};
  std::snprintf(values, sizeof(values), "changed %s from %g to %g", name,
                static_cast<double>(given), static_cast<double>(kept));
  char object[32] = {};
  std::snprintf(object, sizeof(object), "(entity %u)", id);
  return (g_logged.size() == 1U) &&
         (g_logged.front().level == LogLevel::Warning) &&
         (g_logged.front().entity == id) &&
         (g_logged.front().message.find(values) != std::string::npos) &&
         (g_logged.front().message.find(object) != std::string::npos);
}

/// EXPECTATION: `whole` with one of its values made one of `changes` is
/// stored with the nearest value that works and all else as given, and said
/// once; what is stored is stored again without a word.
template <typename Component>
void check_changes(World &world, const Component &whole,
                   std::initializer_list<Change<Component>> changes) {
  for (const Change<Component> &change : changes) {
    const Entity entity = world.create_scene_object();
    Component given = whole;
    given.*change.value = change.given;
    g_logged.clear();
    const bool taken = add(world, entity, given);
    const Component *const now = held(world, entity, &whole);
    Component expected = whole;
    expected.*change.value = change.kept;
    g_tests.check(taken && (now != nullptr) && same(*now, expected),
                  change.name);
    g_tests.check(
        warned_once(world, entity, change.name, change.given, change.kept),
        "a Warning names the object, the value and both numbers");
    g_logged.clear();
    g_tests.check((now != nullptr) && add(world, entity, Component(*now)) &&
                      g_logged.empty(),
                  "what was stored is taken again without a word");
    g_tests.check(world.destroy_entity(entity), "the object goes");
  }
}

/// EXPECTATION: a value that is not finite is refused with an Error; an
/// object that had the component keeps it, one that had none gets none.
template <typename Component>
void check_refusals(World &world, const Component &whole,
                    std::initializer_list<float Component::*> values) {
  for (float Component::*const value : values) {
    for (const float bad : {kNaN, kInfinity, -kInfinity}) {
      const Entity with = world.create_scene_object();
      const Entity without = world.create_scene_object();
      Component given{};
      given.*value = bad;
      g_tests.check(add(world, with, whole), "a component that works");
      g_logged.clear();
      const bool refused =
          !add(world, with, given) && !add(world, without, given);
      const Component *const now = held(world, with, &whole);
      g_tests.check(refused && (g_logged.size() == 2U) &&
                        (g_logged.front().level == LogLevel::Error) &&
                        (g_logged.back().level == LogLevel::Error),
                    "a value that is not finite is refused with an Error");
      g_tests.check((now != nullptr) && same(*now, whole) &&
                        (held(world, without, &whole) == nullptr),
                    "and leaves the object as it was");
      g_tests.check(world.destroy_entity(with) && world.destroy_entity(without),
                    "the objects go");
    }
  }
}

/// A Camera each of whose values is its own.
CameraComponent own_camera(math::CameraProjection projection) noexcept {
  CameraComponent camera{};
  camera.projection = static_cast<std::uint32_t>(projection);
  camera.fovRadians = 1.25F;
  camera.orthographicSize = 3.0F;
  camera.nearPlane = 0.5F;
  camera.farPlane = 60.0F;
  camera.priority = 4.0F;
  camera.blendSpeed = 2.0F;
  camera.cullingMask = 5U;
  return camera;
}

void check_cameras(World &world) {
  const CameraComponent perspective =
      own_camera(math::CameraProjection::Perspective);
  check_changes<CameraComponent>(
      world, perspective,
      {{"fovRadians", &CameraComponent::fovRadians, 0.0F, kDegree},
       {"fovRadians", &CameraComponent::fovRadians, 3.5F, 179.0F * kDegree},
       {"nearPlane", &CameraComponent::nearPlane, 0.0F, 0.001F},
       {"nearPlane", &CameraComponent::nearPlane, -1.0F, 0.001F},
       {"farPlane", &CameraComponent::farPlane, 0.25F, 0.5F + 0.001F},
       {"farPlane", &CameraComponent::farPlane, -1.0F, 0.5F + 0.001F},
       {"blendSpeed", &CameraComponent::blendSpeed, -2.0F, 0.0F}});
  check_changes<CameraComponent>(
      world, own_camera(math::CameraProjection::Orthographic),
      {{"orthographicSize", &CameraComponent::orthographicSize, 0.0F, 0.01F},
       {"orthographicSize", &CameraComponent::orthographicSize, -2.0F, 0.01F},
       {"nearPlane", &CameraComponent::nearPlane, 0.0F, 0.001F}});
  check_refusals<CameraComponent>(
      world, perspective,
      {&CameraComponent::fovRadians, &CameraComponent::orthographicSize,
       &CameraComponent::nearPlane, &CameraComponent::farPlane,
       &CameraComponent::priority, &CameraComponent::blendSpeed});

  CameraComponent unknown = perspective;
  unknown.projection = 7U;
  const Entity entity = world.create_scene_object();
  g_logged.clear();
  g_tests.check(!world.add_camera_component(entity, unknown) &&
                    (g_logged.size() == 1U) &&
                    (g_logged.front().level == LogLevel::Error) &&
                    (g_logged.front().message.find("unknown projection 7") !=
                     std::string::npos) &&
                    !world.has_camera_component(entity),
                "a projection from a newer build is refused by its number");
  g_tests.check(world.destroy_entity(entity), "the object goes");
}

void check_arms(World &world) {
  SpringArmComponent arm{};
  arm.armLength = -3.0F;
  arm.offset = math::Vec3(1.0F, 2.0F, 3.0F);
  check_changes<SpringArmComponent>(
      world, arm,
      {{"lagSpeed", &SpringArmComponent::lagSpeed, -8.0F, 0.0F},
       {"collisionRadius", &SpringArmComponent::collisionRadius, -0.5F, 0.0F}});
  check_refusals<SpringArmComponent>(world, arm,
                                     {&SpringArmComponent::armLength,
                                      &SpringArmComponent::lagSpeed,
                                      &SpringArmComponent::collisionRadius});
}

void check_captures(World &world) {
  SceneCaptureComponent capture{};
  capture.width = 128U;
  capture.nearPlane = 0.5F;
  capture.farPlane = 60.0F;
  capture.cullingMask = 5U;
  check_changes<SceneCaptureComponent>(
      world, capture,
      {{"fovRadians", &SceneCaptureComponent::fovRadians, -1.0F, kDegree},
       {"nearPlane", &SceneCaptureComponent::nearPlane, 0.0F, 0.001F},
       {"farPlane", &SceneCaptureComponent::farPlane, 0.5F, 0.5F + 0.001F}});
  check_refusals<SceneCaptureComponent>(world, capture,
                                        {&SceneCaptureComponent::fovRadians,
                                         &SceneCaptureComponent::nearPlane,
                                         &SceneCaptureComponent::farPlane});
}

/// EXPECTATION: two values that do not work are both said, and the game
/// shows the Camera.
void check_shown() noexcept {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    g_tests.fail("a World");
    return;
  }
  const Entity entity = world->create_scene_object();
  CameraComponent camera{};
  camera.nearPlane = -1.0F;
  camera.farPlane = -2.0F;
  g_logged.clear();
  g_tests.check(
      world->add_camera_component(entity, camera) && (g_logged.size() == 2U) &&
          (g_logged.front().message.find("nearPlane") != std::string::npos) &&
          (g_logged.back().message.find("farPlane") != std::string::npos),
      "both planes are said");
  g_logged.clear();
  world->begin_transform_phase();
  world->end_frame_phase();
  rt::update_persistent_cameras(*world, 0.0F);
  const rt::CameraEntry *const live = world->camera_manager().active_camera();
  g_tests.check((live != nullptr) && (live->ownerEntity == entity) &&
                    g_logged.empty(),
                "the game shows the Camera");
}

/// EXPECTATION: a scene written with such values loads, says which object
/// they are on, and once saved holds the ones that work.
void check_scene_file() noexcept {
  constexpr const char *kScene =
      "{\"version\":6,\"entities\":[{\"persistentId\":41,\"components\":{"
      "\"Transform\":{\"position\":[0,1,0],\"rotation\":[0,0,0,1],"
      "\"scale\":[1,1,1],\"parentId\":0},"
      "\"CameraComponent\":{\"projection\":1,\"fovRadians\":1,"
      "\"orthographicSize\":0,\"nearPlane\":2,\"farPlane\":1,"
      "\"priority\":3,\"blendSpeed\":-3,\"active\":true}}}]}";
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    g_tests.fail("a World");
    return;
  }
  g_logged.clear();
  g_tests.check(rt::load_scene(*world, kScene, std::strlen(kScene)),
                "a scene with a Camera nothing can be seen with loads");
  bool named = g_logged.size() == 3U;
  for (const Logged &logged : g_logged) {
    named =
        named && (logged.level == LogLevel::Warning) && (logged.entity == 41U);
  }
  g_tests.check(named, "each of its three values is said of its object");
  const Entity entity = world->find_entity_by_persistent_id(41U);
  const CameraComponent *const camera = world->get_camera_component_ptr(entity);
  g_tests.check((camera != nullptr) && (camera->orthographicSize == 0.01F) &&
                    (camera->nearPlane == 2.0F) &&
                    (camera->farPlane == (2.0F + (2.0F * 0.001F))) &&
                    (camera->blendSpeed == 0.0F) && (camera->priority == 3.0F),
                "the Camera has the nearest that work");
  std::unique_ptr<char[]> saved{};
  std::size_t size = 0U;
  g_tests.check(rt::save_scene(*world, &saved, &size), "the scene is saved");
  g_logged.clear();
  g_tests.check(rt::load_scene(*world, saved.get(), size) && g_logged.empty(),
                "and loads again without a word");
}

} // namespace

int main() {
  if (!engine::core::initialize_logging() ||
      !engine::core::log_register_diagnostic_sink(&note, nullptr)) {
    std::fprintf(stderr, "FAIL: logging\n");
    return 1;
  }
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 2;
  }
  check_cameras(*world);
  check_arms(*world);
  check_captures(*world);
  check_shown();
  check_scene_file();
  engine::core::log_unregister_diagnostic_sink(&note, nullptr);
  engine::core::shutdown_logging();
  return g_tests.finish("world_views");
}
