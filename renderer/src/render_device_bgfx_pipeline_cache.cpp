// Implements the start and the end of the bgfx device's pipeline cache:
// which backends keep pipelines, whose those are, and where.

#include "render_device_bgfx_pipeline_cache.h"

#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/core/string_util.h"
#include "render_device_bgfx_context.h"

#include <cstdio>

namespace engine::renderer::bgfx_backend {

namespace {

/// The name the running backend's pipelines are kept under; nullptr for one
/// that keeps none.
const char *pipeline_backend() noexcept {
  switch (bgfx::getRendererType()) {
  case bgfx::RendererType::Vulkan:
    return "vulkan";
  case bgfx::RendererType::Direct3D12:
    return "d3d12";
  default:
    // bgfx offers OpenGL's programs too, but takes one it is handed for
    // linked without asking, so one the driver refuses would draw nothing.
    // It offers none of Direct3D 11's or Metal's.
    return nullptr;
  }
}

/// Whose pipelines this run's device creates.
PipelineCacheOwner pipeline_owner(const char *backend) noexcept {
  const bgfx::Caps *caps = bgfx::getCaps();
  PipelineCacheOwner owner{};
  core::copy_string(owner.backend, sizeof(owner.backend), backend);
  owner.vendorId = caps->vendorId;
  owner.deviceId = caps->deviceId;
  owner.driverVersion =
      core::platform_gpu_driver_version(caps->vendorId, caps->deviceId);
  owner.idVersion = BGFX_API_VERSION;
  return owner;
}

} // namespace

void open_pipeline_cache() noexcept {
  const char *backend = pipeline_backend();
  if ((backend == nullptr) || !core::cvar_get_bool("r_pipeline_cache", true)) {
    return;
  }
  char userDir[1024] = {};
  char folder[1100] = {};
  if (!core::platform_get_save_dir(userDir, sizeof(userDir)) ||
      (std::snprintf(folder, sizeof(folder), "%s/pipelines", userDir) <= 0)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "pipelines are not kept: no per-user directory");
    return;
  }
  PipelineCache &cache = device_context().pipelineCache;
  if (!cache.open(folder, pipeline_owner(backend))) {
    return;
  }
  char text[128] = {};
  std::snprintf(text, sizeof(text), "pipelines: %u kept by earlier runs, %u KB",
                static_cast<unsigned>(cache.count()),
                static_cast<unsigned>(cache.bytes() / 1024U));
  core::log_message(core::LogLevel::Trace, "renderer", text);
}

void close_pipeline_cache() noexcept {
  PipelineCache &cache = device_context().pipelineCache;
  const PipelineCacheCounts counts = cache.counts();
  if ((counts.reused + counts.compiled) > 0U) {
    char text[128] = {};
    std::snprintf(text, sizeof(text),
                  "pipelines: this run compiled %u and reused %u",
                  counts.compiled, counts.reused);
    core::log_message(core::LogLevel::Trace, "renderer", text);
  }
  static_cast<void>(cache.save());
  cache.close();
}

} // namespace engine::renderer::bgfx_backend
