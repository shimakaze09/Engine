// Reads and writes one entity in the scene file's own format, so a tool
// that shows or edits an entity -- an agent's entity_get and entity_set --
// speaks exactly the JSON a saved scene holds, through the same component
// codec (scene_component_codec.h).

#pragma once

#include <cstddef>

#include "engine/core/json.h"
#include "engine/runtime/world.h"

namespace engine::runtime {

/// Writes `entity` as a scene file writes one entity:
/// `{"persistentId":N,"components":{...}}`. False when the entity is not
/// alive, a component descriptor is missing or a component cannot be
/// encoded; `writer` is then incomplete.
bool write_scene_entity(const World &world, Entity entity,
                        core::JsonWriter &writer) noexcept;

/// Writes the scene keys of the components `entity` has into `out`, in
/// registry order, and returns how many there are (up to `capacity`
/// written). 0 for an entity that is not alive.
std::size_t scene_entity_component_keys(const World &world, Entity entity,
                                        const char **out,
                                        std::size_t capacity) noexcept;

/// Sets components on `entity` from an object shaped as a scene file's
/// "components": each key present is decoded as a scene load decodes it
/// and replaces the entity's component of that type, added when absent.
/// All or nothing: every key is decoded first, an unknown key or a
/// malformed value refuses the whole object, and a component the World
/// refuses to add restores every one replaced before it. False, with
/// `error` filled and the entity as it was, on any refusal. Main thread;
/// allocates the staging copy once per call.
bool apply_scene_components(World &world, Entity entity,
                            const core::JsonParser &parser,
                            const core::JsonValue &components, char *error,
                            std::size_t errorCapacity) noexcept;

} // namespace engine::runtime
