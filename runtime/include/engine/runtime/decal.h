// Declares the rules a decal (DecalComponent) keeps, which the World
// enforces when one is added and a scene load refuses to break.

#pragma once

#include "engine/runtime/world_component_types.h"

namespace engine::runtime {

/// True when every side of `decal`'s box is positive and finite. A box
/// with a zero, negative or non-finite side covers nothing a projection
/// can place, so it is refused rather than stored.
bool decal_is_valid(const DecalComponent &decal) noexcept;

} // namespace engine::runtime
