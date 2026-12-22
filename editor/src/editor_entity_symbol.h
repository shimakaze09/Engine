// What stands for an entity wherever the editor shows one, the Entities
// panel rows, the Inspector and the Scene view's icons alike: the label it
// is called by, and the symbol and the word for its kind, chosen from the
// components it has in one priority order: a camera, a light, what an
// entity is made to be (a fog, a decal, a character), a mesh, an effect or
// a sound, a script, then a plain entity. Also the symbol of each asset
// type the Assets panel lists.

#pragma once

#include <cstddef>

#include "editor_symbols.h"

#include "engine/content/asset_type_table.h"

#include "engine/runtime/world.h"

namespace engine::editor {

/// The most bytes entity_display_label writes, its end included.
inline constexpr std::size_t kEntityLabelSize =
    runtime::NameComponent::kMaxNameLength + 1U;

/// Writes what the editor calls `entity` to `out`, `size` bytes of it and
/// always ended: its name, or "Entity [n]" with its index for one that has
/// none or an empty one, so that no row, field or message about an entity is
/// blank. Main thread, like every World read.
void entity_display_label(const runtime::World &world, runtime::Entity entity,
                          char *out, std::size_t size) noexcept;

/// The components that decide an entity's symbol.
struct EntityTypeFacts final {
  bool camera = false;
  /// A Light component of the directional type.
  bool directionalLight = false;
  /// A Point Light component, or a Light component of the point type.
  bool pointLight = false;
  bool spotLight = false;
  bool skyLight = false;
  bool fog = false;
  bool reflectionProbe = false;
  bool sceneCapture = false;
  bool postVolume = false;
  bool decal = false;
  bool navMeshSurface = false;
  bool foliagePatch = false;
  bool meshScatter = false;
  bool character = false;
  bool mesh = false;
  bool particleEmitter = false;
  bool audioSource = false;
  bool script = false;
};

/// The symbol for an entity with `facts`: the first of them in the order
/// they are declared that is true, so a camera comes before a light and a
/// mesh before the script on it; Entity for none. Pure; any thread.
Symbol entity_type_symbol(const EntityTypeFacts &facts) noexcept;

/// What entity_type_symbol's symbol stands for, in words: "Camera",
/// "Directional Light", "Particle Emitter"; "Entity" for one with none of
/// the facts. Pure; any thread.
const char *entity_type_name(const EntityTypeFacts &facts) noexcept;

/// The symbol an asset of type `type` shows in the Assets panel. Every
/// asset type has one: a new type does not compile until it is given its
/// symbol here. Pure; any thread.
Symbol asset_type_symbol(content::AssetTypeTag type) noexcept;

/// Reads `entity`'s facts from `world`; all false for a dead handle. Main
/// thread, like every World read.
EntityTypeFacts entity_type_facts(const runtime::World &world,
                                  runtime::Entity entity) noexcept;

} // namespace engine::editor
