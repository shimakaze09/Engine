// Declares the model matrix an entity draws with between fixed steps: its
// composed world matrix blended from the previous step's, so everything a
// frame shows of one entity (its mesh, its decal, its light, its plants, the
// editor's marks on it) sits in the same place and has the shape the hierarchy
// gives it.

#pragma once

#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

/// `entity`'s model matrix at `alpha` of the way from its previous fixed
/// step's to `current`'s, its matrix now (math::interpolate_transform). At an
/// alpha of 1 or more, or without a previous matrix (a new entity, cleared
/// history), `current`'s. Allocates nothing.
math::Mat4 interpolated_world_matrix(const World &world, Entity entity,
                                     const WorldTransform &current,
                                     float alpha) noexcept;

/// The place of `entity`'s interpolated_world_matrix `alpha` of the way
/// through the last fixed step; the origin without a world transform.
math::Vec3 interpolated_world_position(const World &world, Entity entity,
                                       float alpha) noexcept;

} // namespace engine::runtime
