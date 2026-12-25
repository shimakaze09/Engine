// Declares what the stages of one collision step share (resolve_collisions
// in physics.cpp): the colliders the step is over, and the workspace and
// physics context the stages hand their results on in.

#pragma once

#include "engine/physics/physics_world_view.h"
#include "physics_internal.h"

#include <cstddef>

namespace engine::physics {

/// One collision step as its stages see it. It borrows all it refers to,
/// for as long as resolve_collisions runs; `scratch` holds a slot for each
/// collider, at its index in `colliders`.
struct CollisionStep final {
  PhysicsWorldView &world;
  const PhysicsWorldView::SimulationAccessToken &simToken;
  PhysicsContext &context;
  ResolveScratch &scratch;
  /// The World's colliders and their entities, in storage order.
  const Entity *entities = nullptr;
  const Collider *colliders = nullptr;
  std::size_t colliderCount = 0U;
  float deltaSeconds = 0.0F;
};

} // namespace engine::physics
