// The entities the creation menus make, as one table: each one's name, which
// is its row's label and the word the `create` command takes, its symbol,
// the submenu it sits in, and what the new entity carries. The Entity menu,
// the Entities panel's menus and the Scene view's all draw from it, so none
// offers what another lacks.

#pragma once

#include "editor_commands.h"
#include "editor_component_registry.h"
#include "editor_symbols.h"

#include <cstdint>
#include <span>

namespace engine::editor {

/// Where a creation sits: on the menu itself or in one of its submenus.
enum class CreationGroup : std::uint8_t { Menu, Object3D, Light, Effects };

/// One entity a creation menu makes.
struct EntityCreation final {
  enum class Kind : std::uint8_t {
    /// An entity with a transform alone.
    Empty,
    /// `primitive`, with its mesh and collider.
    Primitive,
    /// An entity carrying `component` at its defaults.
    Component,
    /// A Camera looking at the point it is created at.
    Camera,
  };
  const char *name = "";
  CreationGroup group = CreationGroup::Menu;
  Symbol symbol = Symbol::Entity;
  Kind kind = Kind::Empty;
  EditorPrimitive primitive = EditorPrimitive::Cube;
  ComponentEditType component = ComponentEditType::Name;
  /// Metres a component's entity stands above the point it is created at,
  /// so a light shines on the ground rather than from inside it.
  float height = 0.0F;
};

/// Every creation, in the menus' order; the ones of a submenu are
/// neighbours.
std::span<const EntityCreation> entity_creations() noexcept;

/// The creation named `name`, compared ignoring case and with '_' standing
/// for a space ("Point Light", "point_light"); nullptr for any other name.
const EntityCreation *find_entity_creation(const char *name) noexcept;

/// Makes `creation` at `placement` as one undoable step. Without a
/// placement an empty entity goes to the origin, a camera looks at it, and
/// anything else goes under the editor camera's focus. The new entity, or
/// kInvalidEntity when it was refused. Main thread.
runtime::Entity
execute_entity_creation(const EntityCreation &creation,
                        const EntitySpawnPlacement &placement) noexcept;

/// Creates an active Camera through the command history, as Unity's
/// GameObject > Camera: named "Main Camera" when the scene has no camera
/// yet (else "Camera"), two metres up and five back from its target and
/// turned toward it. The target is the placement's position, the origin
/// without one, or the parent's origin under a parent. Returns the new
/// entity (kInvalidEntity on failure).
runtime::Entity
execute_camera_create(const EntitySpawnPlacement &placement = {}) noexcept;

} // namespace engine::editor
