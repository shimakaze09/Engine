// The levels and channels a log line carries, and their names: the lowest
// part of logging, so a diagnostic record can name its level and channel
// without depending on the log that delivers it.

#pragma once

#include <cstdint>

namespace engine::core {

/// Enumerates log level values used by the engine.
enum class LogLevel : std::uint8_t {
    Trace,
    Info,
    Warning,
    Error,
    Fatal
};

/// Returns a short human-readable name for a log level ("Trace".."Fatal").
const char *log_level_to_string(LogLevel level) noexcept;

/// The log channels the engine writes under, one spelling each, so a
/// consumer that filters by channel compares against the name the enum
/// owns instead of a literal repeated at every call site.
enum class LogChannel : std::uint8_t {
  Engine,
  Runtime,
  World,
  Renderer,
  RenderDevice,
  RenderPrep,
  Shader,
  Shadow,
  ShadowMap,
  PassResources,
  Bgfx,
  Scripting,
  Dap,
  Editor,
  Assets,
  AssetStreaming,
  Streaming,
  Save,
  Prefab,
  Audio,
  Physics,
  Animation,
  EntityPool,
  Jobs,
  Slice,
};

/// The channel's name as sinks receive it; never null.
const char *log_channel_name(LogChannel channel) noexcept;

} // namespace engine::core
