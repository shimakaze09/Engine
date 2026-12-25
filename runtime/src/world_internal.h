// Declares World-private helpers shared by the world_* translation units:
// name-lookup slot states, local-to-world seeding, a warning about one
// entity, and the one way a call on the World is refused.

#pragma once

#include <cstdint>
#include <cstdio>

#include "engine/core/diagnostic.h"
#include "engine/core/logging.h"
#include "engine/core/status.h"
#include "engine/math/transform.h"
#include "engine/runtime/world_component_types.h"

namespace engine::runtime {

constexpr std::uint8_t kNameSlotEmpty = 0U;
constexpr std::uint8_t kNameSlotOccupied = 1U;
constexpr std::uint8_t kNameSlotTombstone = 2U;

/// Seeds a world transform (and cached matrix) from a local transform.
inline WorldTransform world_transform_from_local(
    const Transform &local) noexcept {
  WorldTransform world{};
  world.position = local.position;
  world.rotation = local.rotation;
  world.scale = local.scale;
  world.matrix = math::compose_trs(world.position, world.rotation, world.scale);
  return world;
}

/// Logs a world warning about one entity, with the entity's persistent id
/// carried in the record so the console can find it after a reload.
inline void log_entity_warning(PersistentId persistentId,
                               const char *message) noexcept {
  core::Diagnostic record =
      core::make_diagnostic(core::LogLevel::Warning, "world", message);
  record.entityPersistentId = persistentId;
  core::log_diagnostic(record);
}

/// Refuses one call on the World: logs an Error naming the call and the
/// reason, with the category in the record for whoever reads more than the
/// text. False, for the call to answer with.
inline bool refuse(core::FailureKind kind, const char *label,
                   const char *reason) noexcept {
  char message[256] = {};
  std::snprintf(message, sizeof(message), "%s %s", label, reason);
  core::Diagnostic record =
      core::make_diagnostic(core::LogLevel::Error, "world", message);
  record.kind = kind;
  core::log_diagnostic(record);
  return false;
}

/// Refuses an add whose component table has no slot left.
inline bool refuse_full(const char *label) noexcept {
  return refuse(core::FailureKind::CapacityExhausted, label,
                "component storage is full");
}

} // namespace engine::runtime
