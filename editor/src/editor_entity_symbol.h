// Chooses the symbol that stands for an entity wherever the editor shows
// one, the Entities panel rows and the Scene view's icons alike, from the
// components it has, in one priority order: camera, light, mesh, script,
// then a plain entity, as Unity's Hierarchy picks a GameObject's icon; the
// symbol of each component the Inspector shows; and the symbol of each
// asset type the Assets panel lists.

#pragma once

#include <cstdint>

#include "editor_symbols.h"

#include "engine/content/asset_type_table.h"

#include "engine/runtime/world.h"

namespace engine::editor {

// Declared opaque so this header stays free of the runtime's private
// component table; editor_component_registry.h defines it.
enum class ComponentEditType : std::uint8_t;

/// The components that decide an entity's symbol.
struct EntityTypeFacts final {
  bool camera = false;
  /// A Light component of the directional type.
  bool directionalLight = false;
  /// A Point Light component, or a Light component of the point type.
  bool pointLight = false;
  bool spotLight = false;
  bool mesh = false;
  bool script = false;
};

/// The symbol for an entity with `facts`: Camera, then the light's kind
/// (Sun, Bulb, then Spot when it has more than one), Mesh, Script, and
/// Entity for none of them. Pure; any thread.
Symbol entity_type_symbol(const EntityTypeFacts &facts) noexcept;

/// The symbol a component's Inspector section shows. Every ComponentEditType has one: a new component does not compile
/// until it is given its symbol here. Pure; any thread.
Symbol component_symbol(ComponentEditType type) noexcept;

/// The symbol an asset of type `type` shows in the Assets panel. Every
/// asset type has one: a new type does not compile until it is given its
/// symbol here. Pure; any thread.
Symbol asset_type_symbol(content::AssetTypeTag type) noexcept;

/// Reads `entity`'s facts from `world`; all false for a dead handle. Main
/// thread, like every World read.
EntityTypeFacts entity_type_facts(const runtime::World &world,
                                  runtime::Entity entity) noexcept;

} // namespace engine::editor
