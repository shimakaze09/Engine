// Declares the model matrix an entity draws with between fixed steps:
// its composed world transform blended from the previous step's pose, so
// everything a frame draws for one entity (its mesh, its decal) sits in
// the same place.

#pragma once

#include "engine/math/mat4.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

/// `entity`'s model matrix at `alpha` of the way from its previous fixed
/// step's pose to `current`, its pose now. At an alpha of 1 or more, or
/// without a previous pose (a new entity, cleared history), `current`'s
/// matrix. Allocates nothing.
math::Mat4 interpolated_world_matrix(const World &world, Entity entity,
                                     const WorldTransform &current,
                                     float alpha) noexcept;

} // namespace engine::runtime
