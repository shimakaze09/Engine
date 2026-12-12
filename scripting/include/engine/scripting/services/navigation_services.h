// The navigation operations scripting's navigation bindings call: path
// queries on the scene's baked meshes and navigation agents.

#pragma once

#include "engine/scripting/services/service_types.h"

namespace engine::scripting {

/// What a path query found, mirroring navigation::NavPathResult.
enum class RuntimePathResult : std::uint8_t {
  Found,
  /// The start or the end is not near a loaded mesh.
  OffMesh,
  /// Both are on the mesh but no walkable route joins them.
  Unreachable,
  /// The path has more corners than the output holds.
  TooLong,
};

/// One corner of a path.
struct RuntimePathPoint final {
  float x = 0.0F;
  float y = 0.0F;
  float z = 0.0F;
};

/// Where a navigation agent is in reaching its destination, mirroring
/// runtime::NavAgentStatus.
enum class RuntimeNavAgentStatus : std::uint8_t {
  Idle,
  Pending,
  Moving,
  Arrived,
  Failed,
};

/// Why an agent's destination failed, mirroring runtime::NavAgentFailure.
enum class RuntimeNavAgentFailure : std::uint8_t {
  None,
  OffMesh,
  Unreachable,
  TooLong,
  CannotMove,
};

/// A navigation agent as scripting reads it.
struct RuntimeNavAgentState final {
  RuntimeNavAgentStatus status = RuntimeNavAgentStatus::Idle;
  RuntimeNavAgentFailure failure = RuntimeNavAgentFailure::None;
  float remainingDistance = 0.0F;
  float speed = 0.0F;
};

/// Navigation operations the runtime provides to scripting; null until
/// bound.
struct NavigationServices {
  /// The scene's navigation path from start to end on the mesh whose bake
  /// volume holds the start: on Found, `out` holds up to `capacity`
  /// corners and *outCount their number. Allocates nothing.
  RuntimePathResult (*find_path_op)(runtime::World *world,
                                    RuntimePathPoint start,
                                    RuntimePathPoint end,
                                    RuntimePathPoint *out, std::size_t capacity,
                                    std::size_t *outCount) noexcept = nullptr;

  /// Sends the entity's navigation agent to (x, y, z); its path is found
  /// on its next fixed step. False, with a logged reason, when it has no
  /// Nav Agent, is parented, or the point is not finite.
  bool (*set_nav_destination_op)(runtime::World *world, core::Entity entity,
                                 float x, float y, float z) noexcept = nullptr;

  /// Stops the entity's navigation agent where it stands; false when it
  /// has none.
  bool (*stop_nav_agent_op)(runtime::World *world,
                            core::Entity entity) noexcept = nullptr;

  /// Reads the entity's navigation agent; false when it has none.
  bool (*nav_agent_state_op)(runtime::World *world, core::Entity entity,
                             RuntimeNavAgentState *out) noexcept = nullptr;
};

} // namespace engine::scripting
