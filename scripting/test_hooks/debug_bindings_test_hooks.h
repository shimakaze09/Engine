// The debug hook's test hook: the instruction limit in force, for the
// suites that check a project's limit reached the VM.

#pragma once

namespace engine::scripting {

/// The per-frame shared Lua instruction limit set last (0 = unlimited).
int get_instruction_limit() noexcept;

} // namespace engine::scripting
