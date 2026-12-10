// The physics operations scripting's bindings call: gravity, collision
// layers, ray, overlap and sweep queries, joints, sleep, character moves
// and the collider a primitive spawns with.

#pragma once

#include "engine/scripting/services/service_types.h"

namespace engine::scripting {

/// What a character's move found, as scripting sees it.
struct RuntimeCharacterMove final {
  bool grounded = false;
  /// physics::kCharacterCollided* bits: 1 below, 2 sides, 4 above.
  std::uint32_t flags = 0U;
  core::Entity ground{};
  float normalX = 0.0F;
  float normalY = 0.0F;
  float normalZ = 0.0F;
};

/// Raycast hit mirrored into scripting-friendly fields.
struct RuntimeRaycastHit final {
  core::Entity entity = core::kInvalidEntity;
  float distance = 0.0F;
  float pointX = 0.0F;
  float pointY = 0.0F;
  float pointZ = 0.0F;
  float normalX = 0.0F;
  float normalY = 0.0F;
  float normalZ = 0.0F;
};

/// Physics operations the runtime provides to scripting; null until
/// bound.
struct PhysicsServices {
  /// runtime::move_character: moves the character at once; false, with a
  /// logged reason and nothing changed, when it cannot.
  bool (*move_character_op)(runtime::World *world, core::Entity entity,
                            float dx, float dy, float dz,
                            RuntimeCharacterMove *out) noexcept = nullptr;

  /// The collider every spawn path gives a built-in primitive, hull
  /// provenance and offset included (runtime::primitive_collider).
  runtime::Collider (*primitive_collider)(math::PrimitiveShape shape) noexcept =
      nullptr;
  void (*set_gravity)(runtime::World *world, float x, float y,
                      float z) noexcept = nullptr;
  bool (*get_gravity)(runtime::World *world, float *outX, float *outY,
                      float *outZ) noexcept = nullptr;

  /// The bit of the project's collision layer named `name`, matched
  /// ignoring case; -1 when no layer has that name.
  int (*collision_layer_bit)(const char *name) noexcept = nullptr;

  /// Copies the name of collision layer `bit` into `out` whole; false when
  /// the layer is unnamed, the bit is past 31 or the name does not fit.
  bool (*collision_layer_name)(std::uint32_t bit, char *out,
                               std::size_t capacity) noexcept = nullptr;

  /// Ray queries take the same skipEntity as the sweeps (kInvalidEntity
  /// for none): that entity's colliders and the compound colliders it owns
  /// are excluded.
  bool (*raycast)(runtime::World *world, float ox, float oy, float oz, float dx,
                  float dy, float dz, float maxDistance,
                  RuntimeRaycastHit *outHit, core::Entity skipEntity,
                  std::uint32_t mask) noexcept = nullptr;
  std::size_t (*raycast_all)(runtime::World *world, float ox, float oy,
                             float oz, float dx, float dy, float dz,
                             float maxDistance, RuntimeRaycastHit *outHits,
                             std::size_t maxHits, std::uint32_t mask,
                             core::Entity skipEntity) noexcept = nullptr;
  std::size_t (*overlap_sphere)(runtime::World *world, float cx, float cy,
                                float cz, float radius,
                                core::Entity *outEntities,
                                std::size_t maxResults,
                                std::uint32_t mask) noexcept = nullptr;
  std::size_t (*overlap_box)(runtime::World *world, float cx, float cy,
                             float cz, float hx, float hy, float hz,
                             core::Entity *outEntities, std::size_t maxResults,
                             std::uint32_t mask) noexcept = nullptr;
  bool (*sweep_sphere)(runtime::World *world, float ox, float oy, float oz,
                       float radius, float dx, float dy, float dz,
                       float maxDistance, RuntimeRaycastHit *outHit,
                       std::uint32_t mask,
                       core::Entity skipEntity) noexcept = nullptr;
  bool (*sweep_box)(runtime::World *world, float cx, float cy, float cz,
                    float hx, float hy, float hz, float dx, float dy, float dz,
                    float maxDistance, RuntimeRaycastHit *outHit,
                    std::uint32_t mask,
                    core::Entity skipEntity) noexcept = nullptr;

  /// Capsule between hemisphere centers a and b of the given radius.
  bool (*sweep_capsule)(runtime::World *world, float ax, float ay, float az,
                        float bx, float by, float bz, float radius, float dx,
                        float dy, float dz, float maxDistance,
                        RuntimeRaycastHit *outHit, std::uint32_t mask,
                        core::Entity skipEntity) noexcept = nullptr;

  /// Joint constructors return the joint id or 0 for every failure —
  /// invalid entities, invalid parameters, self-joints, and a full joint
  /// table all share the one sentinel.
  std::uint32_t (*add_distance_joint)(runtime::World *world,
                                      core::Entity entityA,
                                      core::Entity entityB,
                                      float distance) noexcept = nullptr;
  std::uint32_t (*add_hinge_joint)(runtime::World *world, core::Entity entityA,
                                   core::Entity entityB, float pivotX,
                                   float pivotY, float pivotZ, float axisX,
                                   float axisY, float axisZ) noexcept = nullptr;
  std::uint32_t (*add_ball_socket_joint)(runtime::World *world,
                                         core::Entity entityA,
                                         core::Entity entityB, float pivotX,
                                         float pivotY,
                                         float pivotZ) noexcept = nullptr;
  std::uint32_t (*add_slider_joint)(runtime::World *world,
                                    core::Entity entityA, core::Entity entityB,
                                    float axisX, float axisY,
                                    float axisZ) noexcept = nullptr;
  std::uint32_t (*add_spring_joint)(runtime::World *world,
                                    core::Entity entityA, core::Entity entityB,
                                    float restLength, float stiffness,
                                    float damping) noexcept = nullptr;
  std::uint32_t (*add_fixed_joint)(runtime::World *world, core::Entity entityA,
                                   core::Entity entityB) noexcept = nullptr;

  // false on a stale/invalid joint id, wrong joint type,
  // out-of-range limits, or outside the Input phase, so a script can tell a
  // dropped write from an applied one.
  bool (*set_joint_limits)(runtime::World *world, std::uint32_t jointId,
                           float minLimit, float maxLimit) noexcept = nullptr;
  bool (*remove_joint)(runtime::World *world,
                       std::uint32_t jointId) noexcept = nullptr;
  void (*wake_body)(runtime::World *world,
                    core::Entity entity) noexcept = nullptr;
  bool (*is_sleeping)(runtime::World *world,
                      core::Entity entity) noexcept = nullptr;
};

} // namespace engine::scripting
