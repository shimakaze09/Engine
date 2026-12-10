// Declares how the editor records an agent's scene edits (entity_create,
// entity_set and entity_delete arriving through MCP) while it is not in
// Play: each is one undo step in the editor's command history, so the
// author can undo it and the scene reads as modified until it is saved,
// as an Inspector edit does. The runtime brackets each edit through the
// editor bridge's begin_agent_edit and end_agent_edit, which these
// implement; the edit itself stays the runtime's, in the scene file's own
// JSON (#1337).

#pragma once

#include <cstddef>
#include <memory>

#include "editor_commands.h"
#include "engine/editor/command_history.h"

namespace engine::editor {

/// One agent edit: the subtree its entity rooted before and after, each a
/// record of every member's persistent id and components, parents first.
/// Undo takes the World back to `before`, redo forward to `after`: members
/// one side lacks are destroyed or re-created under their persistent ids,
/// and every member the target side holds is set to its recorded
/// components. A failed step puts back what it changed.
struct AgentEditCommand final : EditorCommand {
  std::unique_ptr<EntityDeleteRecord[]> before{};
  std::size_t beforeCount = 0U;
  std::unique_ptr<EntityDeleteRecord[]> after{};
  std::size_t afterCount = 0U;

  bool execute() noexcept override;
  bool undo() noexcept override;
  std::size_t memory_bytes() const noexcept override {
    return sizeof(*this) +
           ((beforeCount + afterCount) * sizeof(EntityDeleteRecord));
  }
};

/// The bridge's begin_agent_edit: captures the subtree `persistentId`
/// roots (nothing for kInvalidPersistentId) and returns true, or false,
/// recording nothing, in Play or with no World.
bool begin_agent_edit(core::PersistentId persistentId) noexcept;

/// The bridge's end_agent_edit: records the begun edit, the subtree
/// `persistentId` now roots captured as its after state, in the command
/// history; or drops it when `applied` is false.
void end_agent_edit(core::PersistentId persistentId, bool applied) noexcept;

} // namespace engine::editor
