// Implements the hard-fail backend core initialization: render device,
// shader system, the engine's shaders being cooked at all, and the
// fullscreen attribute-less geometry. The forward programs are the forward
// path row's (forward_programs.h), required as the core's are.
#include "command_buffer_flush_internal.h"
#include "command_buffer_ibl.h"
#include "command_buffer_math.h"
#include "command_buffer_post_resources.h"
#include "command_buffer_sky.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "command_buffer_init_internal.h"
#include "engine/core/cvar.h"
#include "engine/core/logging.h"
#include "engine/core/platform.h"
#include "engine/core/vfs.h"
#include "engine/math/mat4.h"
#include "engine/math/transform.h"
#include "engine/renderer/camera.h"
#include "engine/renderer/gpu_profiler.h"
#include "engine/renderer/light_culling.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/renderer/pass_resources.h"
#include "engine/renderer/post_process_stack.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"
#include "engine/renderer/shadow_map.h"
#include "engine/renderer/texture_loader.h"
#include "forward_programs.h"

namespace engine::renderer {

void describe_shader_failure(const char *what, char *out,
                             std::size_t capacity) noexcept {
  const RenderDevice *dev = render_device();
  const char *profile =
      ((dev != nullptr) && (dev->cooked_program_profile != nullptr))
          ? dev->cooked_program_profile()
          : "unknown";
  const char *root = renderer_context().shaderRootPath;
  char osRoot[512] = {};
  if (!core::vfs_resolve_os_path(root, osRoot, sizeof(osRoot))) {
    static_cast<void>(std::snprintf(osRoot, sizeof(osRoot), "%s", root));
  }
  static_cast<void>(std::snprintf(
      out, capacity,
      "the engine's %s shader program did not load: its cooked binaries "
      "for the '%s' profile are missing or unreadable under %s/%s. "
      "Building engine_editor_app, engine_player or bgfx_shader_cook "
      "cooks them",
      what, profile, osRoot, kCookedShaderFolder));
}

namespace {

/// Releases the render device on a backend-init failure only when that
/// initialization opened it. A device bootstrap opened for a windowed run
/// already carries the editor overlay's device objects; tearing it down
/// from under them left the overlay submitting to a bgfx that was gone.
/// The device then stays up for its owner, which releases it in
/// shutdown_renderer.
void release_device_if_opened(bool backendOpenedDevice) noexcept {
  if (backendOpenedDevice) {
    shutdown_render_device();
  }
}

/// The 1x1 textures bound to disabled sampler slots. Soft-fail: without
/// them, Vulkan-family backends render undefined output whenever a declared
/// shadow/IBL sampler has no live texture.
void create_fallback_textures(BackendState &backend,
                              const RenderDevice *dev) noexcept {
  const std::uint8_t whiteTexel[4] = {255U, 255U, 255U, 255U};
  TextureDesc fallback2D{};
  fallback2D.width = 1;
  fallback2D.height = 1;
  fallback2D.pixels = whiteTexel;
  backend.fallbackTexture2D = dev->create_texture(fallback2D);

  const void *facePixels[6] = {whiteTexel, whiteTexel, whiteTexel,
                               whiteTexel, whiteTexel, whiteTexel};
  TextureDesc fallbackCube{};
  fallbackCube.kind = TextureKind::Cube;
  fallbackCube.width = 1;
  fallbackCube.height = 1;
  fallbackCube.facePixels = facePixels;
  backend.fallbackCubemap = dev->create_texture(fallbackCube);

  if ((backend.fallbackTexture2D == kInvalidDeviceTexture) ||
      (backend.fallbackCubemap == kInvalidDeviceTexture)) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "fallback sampler textures unavailable — disabled "
                      "shadow/IBL slots may render undefined on "
                      "Vulkan-family backends");
  }
}

/// Fails the core for `reason` once its shader system is up.
void fail_core(bool backendOpenedDevice, const char *reason) noexcept {
  shutdown_shader_system();
  release_device_if_opened(backendOpenedDevice);
  reset_backend_on_failure(reason);
}

} // namespace

bool init_backend_core(BackendState &backend) noexcept {
  const bool backendOpenedDevice = (render_device() == nullptr);
  if (!initialize_render_device()) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "failed to initialize render device");
    reset_backend_on_failure("the render device did not initialize");
    return false;
  }

  if (!initialize_shader_system()) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "failed to initialize shader system");
    release_device_if_opened(backendOpenedDevice);
    reset_backend_on_failure("the shader system did not initialize");
    return false;
  }

  const RenderDevice *dev = render_device();

  // Asked of the program no scene draws without, before any is loaded: a
  // build whose shaders were never cooked says so once, not once for each.
  if (!configured_shader_is_cooked(kForwardVertexShader)) {
    char reason[640] = {};
    describe_shader_failure(kForwardPathRow, reason, sizeof(reason));
    core::log_message(dev->caps.draws ? core::LogLevel::Error
                                      : core::LogLevel::Info,
                      "renderer", reason);
    fail_core(backendOpenedDevice, reason);
    return false;
  }

  core::cvar_register_int(
      "r_tonemap_operator", 1,
      "Tonemap operator (0=Reinhard, 1=ACES, 2=Uncharted2, 3=Neutral)");

  // Attribute-less geometry for fullscreen triangles: the backend
  // supplies the three-vertex stream the fullscreen vertex shader reads.
  backend.emptyGeometry = (dev->create_geometry != nullptr)
                              ? dev->create_geometry(GeometryDesc{})
                              : kInvalidDeviceGeometry;
  if (backend.emptyGeometry == kInvalidDeviceGeometry) {
    core::log_message(core::LogLevel::Error, "renderer",
                      "failed to create fullscreen-pass geometry");
    fail_core(backendOpenedDevice,
              "the render device could not create the fullscreen-pass "
              "geometry");
    return false;
  }

  create_fallback_textures(backend, dev);
  return true;
}

} // namespace engine::renderer
