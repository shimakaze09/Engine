// Declares the console commands that run what the editor's action table
// and creation menus run, so an agent can undo, duplicate, delete, create
// a cube or play as an author would from a menu (decision 0027).

#pragma once

namespace engine::editor {

/// Registers three commands:
/// - `actions` prints each action-table row as its id, its label and
///   whether it can run now, and returns the row count;
/// - `action <id>` runs the row with that stable id ("edit.undo") as its
///   menu item does and returns true. It refuses an unknown id, a row
///   that cannot run now, and a row that would wait on a person (a file
///   dialog, an unsaved-change prompt, an inline rename), naming the
///   command an agent runs instead where there is one. A file.save that
///   writes nothing fails with the reason, leaving no prompt open;
/// - `create <what>` makes what the creation menu's item of that name
///   makes ("empty", "camera", "cube", …), as one undoable step at the
///   Scene camera's focus, selects it, and returns its persistent id.
/// False when the console refuses any of them, as it does a repeated
/// registration. Main thread.
bool register_action_commands() noexcept;

} // namespace engine::editor
