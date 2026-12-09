// Declares the console commands an agent drives a run's simulation with:
// pause, step and hash, scene and entity editing, frame capture, play
// recording and replay, and the log journal's commands (decision 0027).

#pragma once

namespace engine::runtime {

/// Registers pause, step and hash, and the log journal's log_mark and
/// log_since, and makes the MCP server hold each
/// call that follows a step until the step's frames have run. A command
/// already registered keeps its registration. Main thread, after the
/// console is initialized.
void register_agent_commands() noexcept;

/// Whether `path` stays under the working directory: relative, with no ".."
/// component. Every agent command that writes or reads a file it names
/// checks this first.
bool agent_path_stays_inside(const char *path) noexcept;

/// Registers capture and capture_report (agent_capture_commands.cpp);
/// register_agent_commands calls it.
void register_agent_capture_commands() noexcept;
/// Whether a capture is still waiting for its frame, which holds the
/// agent's next call; agent_capture_commands.cpp owns it.
bool agent_capture_pending() noexcept;

/// Registers entities, entity_get, entity_create, entity_set,
/// entity_delete, scene_save and scene_open (agent_scene_commands.cpp);
/// register_agent_commands calls it.
void register_agent_scene_commands() noexcept;
/// Whether a scene_open is still waiting to replace the World, which holds
/// the agent's next call.
bool agent_scene_change_pending() noexcept;

/// Registers record, replay, record_stop and replay_report
/// (agent_replay_commands.cpp); register_agent_commands calls it.
void register_agent_replay_commands() noexcept;

} // namespace engine::runtime
