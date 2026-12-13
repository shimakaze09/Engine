// Implements the console commands an agent reads the render device's
// budgets with (decision 0027): gpu_memory, how many textures the device
// held at the end of the last frame, render targets' included, and their
// bytes by the renderer's account of each one's format and size, and the
// same for its buffers; and
// frame_passes, how many passes the last frame opened against how many
// one frame may.

#include "agent_commands.h"

#include "engine/core/console.h"
#include "engine/renderer/command_buffer.h"

#include <cstdint>
#include <cstdio>

namespace engine::runtime {

namespace {

constexpr core::ConsoleCommandSpec kGpuMemorySpec{
    "gpu_memory",
    "Report the render device's textures and buffers and their memory at "
    "the end of the last frame",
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
  std::snprintf(text, sizeof(text), "%u textures, %.2f MB; %u buffers, %.2f MB",
                stats.gpuTextures,
                static_cast<double>(stats.gpuTextureBytes) / (1024.0 * 1024.0),
                stats.gpuBuffers,
                static_cast<double>(stats.gpuBufferBytes) / (1024.0 * 1024.0));
  core::console_print(text);
  core::console_return_integer(
      static_cast<std::int64_t>(stats.gpuTextureBytes));
}

constexpr core::ConsoleCommandSpec kFramePassesSpec{
    "frame_passes",
    "Report the passes the render device's last frame opened, the most any "
    "frame has, and how many one frame may",
    nullptr,
    0U,
    core::ConsoleValueType::Integer,
    "Passes the last frame opened; 0 before a frame or on a device that "
    "does not count them",
    false};

void cmd_frame_passes(const char *const *, int, void *) noexcept {
  const renderer::RendererFrameStats stats =
      renderer::renderer_get_last_frame_stats();
  char text[128] = {};
  std::snprintf(text, sizeof(text), "%u passes, peak %u, budget %u",
                stats.framePasses, stats.peakFramePasses,
                stats.framePassBudget);
  core::console_print(text);
  core::console_return_integer(static_cast<std::int64_t>(stats.framePasses));
}

} // namespace

void register_agent_render_commands() noexcept {
  static_cast<void>(
      core::console_register(kGpuMemorySpec, &cmd_gpu_memory, nullptr));
  static_cast<void>(
      core::console_register(kFramePassesSpec, &cmd_frame_passes, nullptr));
}

} // namespace engine::runtime
