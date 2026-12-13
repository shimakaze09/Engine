// Implements gpu_memory, the console command an agent reads the render
// device's texture memory with (decision 0027): how many textures the
// device held at the end of the last frame, render targets' included, and
// their bytes by the renderer's account of each one's format and size.

#include "agent_commands.h"

#include "engine/core/console.h"
#include "engine/renderer/command_buffer.h"

#include <cstdint>
#include <cstdio>

namespace engine::runtime {

namespace {

constexpr core::ConsoleCommandSpec kGpuMemorySpec{
    "gpu_memory",
    "Report the render device's textures and their memory at the end of "
    "the last frame",
    nullptr,
    0U,
    core::ConsoleValueType::Integer,
    "Bytes the textures hold, by format and size; 0 before a frame or on a "
    "device that does not count them",
    false};

void cmd_gpu_memory(const char *const *, int, void *) noexcept {
  const renderer::RendererFrameStats stats =
      renderer::renderer_get_last_frame_stats();
  char text[128] = {};
  std::snprintf(text, sizeof(text), "%u textures, %.2f MB",
                stats.gpuTextures,
                static_cast<double>(stats.gpuTextureBytes) /
                    (1024.0 * 1024.0));
  core::console_print(text);
  core::console_return_integer(
      static_cast<std::int64_t>(stats.gpuTextureBytes));
}

} // namespace

void register_agent_render_commands() noexcept {
  static_cast<void>(
      core::console_register(kGpuMemorySpec, &cmd_gpu_memory, nullptr));
}

} // namespace engine::runtime
