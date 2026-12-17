// Declares how a scene's Fog component becomes the fog its views draw:
// which settings a Fog may hold, what renderer settings it stands for, and
// which Fog of the World is the scene's. Whether a view uses it is the
// renderer's r_fog_source: "scene" (the default) draws the scene's Fog, or
// none when it has none; "cvars" draws the r_fog_* and r_height_fog_*
// cvars instead, a debug override; "off" draws none.

#pragma once

#include "engine/renderer/render_settings.h"
#include "engine/runtime/world_component_types.h"

namespace engine::runtime {

class World;

/// False for a mode this build does not know, a non-finite value, a
/// negative density or falloff, a linear end before its start, or a
/// colour channel outside [0, 1].
bool fog_is_valid(const FogComponent &fog) noexcept;

/// The renderer's settings for `fog`; its height fog's step count is the
/// default, since the renderer takes the step count from r_height_fog_steps.
renderer::SceneFog scene_fog_settings(const FogComponent &fog) noexcept;

/// The scene's fog: that of the World's first Fog, in its storage order.
/// False, with `out` untouched, when the World has none.
bool find_scene_fog(const World &world, renderer::SceneFog *out) noexcept;

} // namespace engine::runtime
