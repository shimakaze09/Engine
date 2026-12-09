// Declares the console commands an agent drives a run's simulation with:
// pause, step and hash, play recording and replay, and the log journal's
// commands (decision 0027).

#pragma once

namespace engine::runtime {

/// Registers pause, step and hash, and the log journal's log_mark and
/// log_since, and makes the MCP server hold each
/// call that follows a step until the step's frames have run. A command
/// already registered keeps its registration. Main thread, after the
/// console is initialized.
void register_agent_commands() noexcept;

/// Registers record, replay, record_stop and replay_report
/// (agent_replay_commands.cpp); register_agent_commands calls it.
void register_agent_replay_commands() noexcept;

} // namespace engine::runtime
