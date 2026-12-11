// Declares the console commands that read and set the editor's selection,
// so an agent selects what an author would click (decision 0027).

#pragma once

namespace engine::editor {

/// Registers `selection`, which prints the selected entities by persistent
/// id and name in pick order, the primary last, and returns how many there
/// are; and `select`, which replaces the selection with the entities whose
/// persistent ids it is given, all or none, an empty list clearing it, and
/// returns how many are selected. Both act on the attached World. False
/// when the console refuses either, as it does a repeated registration.
/// Main thread.
bool register_selection_commands() noexcept;

} // namespace engine::editor
