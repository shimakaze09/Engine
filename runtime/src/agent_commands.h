// Declares the console commands an agent drives a run's simulation with:
// pause, step and hash, scene and entity editing, frame capture, the
// window's pointer and keyboard, play recording and replay, AudioSource
// playback, Particle Emitter control, and the log journal's commands
// (decision 0027).

#pragma once

#include "engine/core/entity.h"
#include "engine/core/input.h"

namespace engine::runtime {

class ParticleEmitters;
class StartupHold;
class World;

/// Registers pause, step and hash, and the log journal's log_mark and
/// log_since, and makes the MCP server hold each call that follows a step
/// until the step's frames have run, and every call while `startup`, when
/// given, holds the run's first scene back. A command already registered
/// keeps its registration. Main thread, after the console is initialized.
/// `startup`, which is only read, is the run's, and the run calls
/// unregister_agent_hold before it goes.
void register_agent_commands(StartupHold *startup = nullptr) noexcept;
/// Has the MCP server hold calls for nothing any more. Main thread.
void unregister_agent_hold() noexcept;

/// Whether `path` stays under the working directory: relative, with no ".."
/// component. Every agent command that writes or reads a file it names
/// checks this first.
bool agent_path_stays_inside(const char *path) noexcept;

/// The World the running session simulates, or null with the console told
/// that `command` needs a run playing.
World *agent_world_or_fail(const char *command) noexcept;
/// The live entity whose persistent id is the decimal `token`, or
/// kInvalidEntity with the console told why.
core::Entity agent_entity_or_fail(const World &world, const char *command,
                                  const char *token) noexcept;

/// Marks in `wanted`, by scancode, each key that `args` names from
/// `args[first]` on; a token may hold several, split by spaces. False, with
/// the console told which name of `command`'s names no key.
bool agent_keys_or_fail(const char *command, const char *const *args,
                        int argCount, int first,
                        bool (&wanted)[core::kMaxKeyCode + 1]) noexcept;

/// Registers capture and capture_report (agent_capture_commands.cpp);
/// register_agent_commands calls it.
void register_agent_capture_commands() noexcept;
/// Whether a capture is still waiting for its frame, which holds the
/// agent's next call; agent_capture_commands.cpp owns it.
bool agent_capture_pending() noexcept;

/// Registers pointer_move, pointer_click, pointer_drag and pointer_scroll
/// (agent_pointer_commands.cpp); register_agent_commands calls it.
void register_agent_pointer_commands() noexcept;
/// Whether the window has pointer steps to take, or is drawing its answer
/// to the last one, which holds the agent's next call. Main thread, once a
/// frame: each call after the last step counts one frame of that answer.
bool agent_pointer_pending() noexcept;

/// Registers key_press and key_type (agent_keyboard_commands.cpp);
/// register_agent_commands calls it.
void register_agent_keyboard_commands() noexcept;
/// Whether the window is still drawing its answer to the last key or text,
/// which holds the agent's next call. Main thread, once a frame: each call
/// counts one frame of that answer.
bool agent_keyboard_pending() noexcept;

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

/// Registers audio_source (agent_audio_commands.cpp);
/// register_agent_commands calls it.
void register_agent_audio_commands() noexcept;

/// Registers cpu_times, which reports what the last frames cost the CPU
/// (agent_cpu_commands.cpp); register_agent_commands calls it.
void register_agent_cpu_commands() noexcept;

/// Registers gpu_times, gpu_memory, frame_passes, device_calls,
/// device_pipelines, pipeline_compiles, pipeline_warmup and decal_draws,
/// which report what the render device's last frames cost
/// (agent_render_commands.cpp); register_agent_commands calls it.
void register_agent_render_commands() noexcept;

/// Registers particle_emitter (agent_particle_commands.cpp) on `emitters`,
/// the publishing run's own, in place of any older run's: it acts on them
/// until unregister_agent_particle_commands(emitters), which the run calls
/// before they go. False only when the console refuses it.
bool register_agent_particle_commands(ParticleEmitters &emitters) noexcept;
/// Takes particle_emitter back from `emitters`; a newer run's registration
/// is left alone.
void unregister_agent_particle_commands(ParticleEmitters &emitters) noexcept;

} // namespace engine::runtime
