// Implements the debug overlay pass's setup, reload and release declared
// in debug_overlay_pass.h, kept apart from its flush so a suite that draws
// the pass links without the shader system.

#include "debug_overlay_pass.h"

#include "command_buffer_init_internal.h"

#include "engine/core/logging.h"

#include <cstdint>

namespace engine::renderer {

namespace {

/// Re-reads the program and its REQUIRED view-projection parameter.
bool resolve_program(DebugOverlayPassResources &pass,
                     const RenderDevice *dev) noexcept {
  pass.program = shader_device_program(pass.shader);
  if (pass.program == kInvalidDeviceProgram) {
    return false;
  }
  bool ok = true;
  pass.viewProjection =
      required_param(&ok, dev, pass.program, "uViewProjection");
  return ok;
}

/// Creates the streamed vertex buffer and the line geometry over it:
/// position then colour, seven floats a vertex.
bool create_stream(DebugOverlayPassResources &pass,
                   const RenderDevice *dev) noexcept {
  BufferDesc buffer{};
  buffer.usage = BufferUsage::Vertex;
  buffer.access = BufferAccess::Stream;
  pass.vertices = dev->create_buffer(buffer);
  if (pass.vertices == kInvalidDeviceBuffer) {
    return false;
  }
  GeometryDesc geometry{};
  geometry.vertexBuffer = pass.vertices;
  geometry.layout.strideBytes = static_cast<std::int32_t>(sizeof(float) * 7U);
  geometry.layout.attributeCount = 2U;
  geometry.layout.attributes[0] = {VertexSemantic::Position, 3, 0};
  geometry.layout.attributes[1] = {
      VertexSemantic::Color, 4, static_cast<std::int32_t>(sizeof(float) * 3U)};
  pass.geometry = dev->create_geometry(geometry);
  return pass.geometry != kInvalidDeviceGeometry;
}

} // namespace

bool resolve_debug_overlay_pass(DebugOverlayPassResources &pass,
                                const RenderDevice *dev) noexcept {
  pass.available = resolve_program(pass, dev) &&
                   (pass.geometry != kInvalidDeviceGeometry) &&
                   (pass.lines != nullptr);
  return true;
}

bool init_debug_overlay_pass(DebugOverlayPassResources &pass,
                             const RenderDevice *dev) noexcept {
  pass.shader =
      load_configured_shader_program("debug_line.vert", "debug_line.frag");
  // Each piece is built whether or not the program resolves, so a reload
  // that brings the program back finds the rest in place.
  const bool program = resolve_program(pass, dev);
  const bool stream = (dev != nullptr) && create_stream(pass, dev);
  const bool scratch = allocate_debug_overlay_scratch(pass);
  pass.available = program && stream && scratch;
  if (!pass.available) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "debug overlay: its program, vertex stream or scratch "
                      "is unavailable; overlays are not drawn");
  }
  return true;
}

void release_debug_overlay_pass(DebugOverlayPassResources &pass,
                                const RenderDevice *dev) noexcept {
  if ((pass.geometry != kInvalidDeviceGeometry) && (dev != nullptr)) {
    dev->destroy_geometry(pass.geometry);
  }
  if ((pass.vertices != kInvalidDeviceBuffer) && (dev != nullptr)) {
    dev->destroy_buffer(pass.vertices);
  }
  if (pass.shader != kInvalidShaderProgram) {
    destroy_shader_program(pass.shader);
  }
  release_debug_overlay_scratch(pass);
  pass = DebugOverlayPassResources{};
}

} // namespace engine::renderer
