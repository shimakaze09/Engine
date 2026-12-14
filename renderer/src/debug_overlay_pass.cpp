// Implements the debug overlay pass's flush and scratch declared in
// debug_overlay_pass.h: the frame's lines, and its wire spheres as three
// tessellated great circles, streamed through one line program in chunks
// over the scene colour; text primitives log a one-time unsupported
// diagnostic.

#include "debug_overlay_pass.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "pass_target.h"
#include "target_formats.h"

#include "engine/core/logging.h"
#include "engine/math/mat4.h"
#include "engine/renderer/pass_resources.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <new>
#include <numbers>

namespace engine::renderer {

namespace {

constexpr std::size_t kDebugSphereCircleSegments = 16U;

/// The segments gathered for the next upload, and where they go.
struct SegmentStream final {
  const RenderDevice *dev = nullptr;
  const DebugOverlayPassResources *pass = nullptr;
  std::size_t count = 0U;
};

/// Uploads and draws the gathered segments, and starts a new chunk.
void draw_chunk(SegmentStream &stream) noexcept {
  if (stream.count == 0U) {
    return;
  }
  const DebugOverlayPassResources &pass = *stream.pass;
  stream.dev->update_buffer(
      pass.vertices, pass.chunk,
      static_cast<std::ptrdiff_t>(stream.count * kDebugFloatsPerSegment *
                                  sizeof(float)));
  stream.dev->draw(pass.geometry, PrimitiveTopology::Lines, 0,
                   static_cast<std::int32_t>(stream.count * 2U));
  stream.count = 0U;
}

/// Adds one segment to the chunk, drawing the chunk once it is full.
void append_segment(SegmentStream &stream, const core::DebugVec3 &from,
                    const core::DebugVec3 &to,
                    const core::DebugColor &color) noexcept {
  const float endpoints[kDebugFloatsPerSegment] = {
      from.x, from.y, from.z, color.r, color.g, color.b, color.a,
      to.x,   to.y,   to.z,   color.r, color.g, color.b, color.a};
  float *out = stream.pass->chunk + (stream.count * kDebugFloatsPerSegment);
  for (std::size_t f = 0U; f < kDebugFloatsPerSegment; ++f) {
    out[f] = endpoints[f];
  }
  ++stream.count;
  if (stream.count == kDebugSegmentChunk) {
    draw_chunk(stream);
  }
}

/// A point on one of a sphere's three axis-aligned great circles.
core::DebugVec3 sphere_circle_point(const core::DebugSphere &sphere,
                                    std::size_t plane,
                                    std::size_t segment) noexcept {
  const float angle =
      (2.0F * std::numbers::pi_v<float> * static_cast<float>(segment)) /
      static_cast<float>(kDebugSphereCircleSegments);
  const float c = sphere.radius * std::cos(angle);
  const float s = sphere.radius * std::sin(angle);
  if (plane == 0U) {
    return {sphere.center.x + c, sphere.center.y + s, sphere.center.z};
  }
  if (plane == 1U) {
    return {sphere.center.x + c, sphere.center.y, sphere.center.z + s};
  }
  return {sphere.center.x, sphere.center.y + c, sphere.center.z + s};
}

/// Adds a sphere's three great circles, kDebugSphereCircleSegments
/// segments each.
void append_sphere(SegmentStream &stream,
                   const core::DebugSphere &sphere) noexcept {
  for (std::size_t plane = 0U; plane < 3U; ++plane) {
    core::DebugVec3 prev = sphere_circle_point(sphere, plane, 0U);
    for (std::size_t seg = 1U; seg <= kDebugSphereCircleSegments; ++seg) {
      const core::DebugVec3 next =
          sphere_circle_point(sphere, plane, seg % kDebugSphereCircleSegments);
      append_segment(stream, prev, next, sphere.color);
      prev = next;
    }
  }
}

/// Binds the scene colour, depth-tested and alpha-blended, and the line
/// program with the view's projection. Depth writes stay on: one line
/// hiding another drawn in the same frame is acceptable.
void begin_lines(const FrameFlushContext &ctx,
                 const DebugOverlayPassResources &pass) noexcept {
  const RenderDevice *dev = ctx.dev;
  bind_pass_target(dev, pass_resource_target(ctx.passRes.sceneColor),
                   {0, 0, ctx.drawableWidth, ctx.drawableHeight},
                   with_formats(kDrawOver, kSceneFormats));
  dev->apply_render_state(
      RenderState{DepthTest::Less, true, BlendMode::Alpha, CullMode::Back});
  dev->bind_program(pass.program);
  if (pass.viewProjection.valid()) {
    const math::Mat4 viewProjection = math::mul(ctx.projMat, ctx.viewMat);
    dev->set_param_mat4(pass.viewProjection, &viewProjection.columns[0].x);
  }
}

/// Draws the frame's lines and spheres, when it has any.
void draw_primitives(const FrameFlushContext &ctx,
                     const DebugOverlayPassResources &pass) noexcept {
  const std::size_t lineCount =
      core::debug_draw_get_lines(pass.lines, kMaxDebugLineDraws);
  const std::size_t sphereCount =
      core::debug_draw_get_spheres(pass.spheres, kMaxDebugSphereDraws);
  if ((lineCount == 0U) && (sphereCount == 0U)) {
    return;
  }
  begin_lines(ctx, pass);
  SegmentStream stream{ctx.dev, &pass, 0U};
  for (std::size_t i = 0U; i < lineCount; ++i) {
    append_segment(stream, pass.lines[i].from, pass.lines[i].to,
                   pass.lines[i].color);
  }
  for (std::size_t i = 0U; i < sphereCount; ++i) {
    append_sphere(stream, pass.spheres[i]);
  }
  draw_chunk(stream);
  ctx.dev->bind_program(kInvalidDeviceProgram);
  ctx.dev->apply_render_state(
      RenderState{DepthTest::Less, true, BlendMode::Disabled, CullMode::Back});
}

/// Says once that text primitives are gathered but not drawn.
void report_text(DebugOverlayPassResources &pass) noexcept {
  if (pass.textReported) {
    return;
  }
  core::DebugText probe[1]{};
  if (core::debug_draw_get_texts(probe, 1U) > 0U) {
    core::log_message(core::LogLevel::Warning, "renderer",
                      "debug text primitives are collected but not "
                      "rendered; no font pipeline exists yet");
    pass.textReported = true;
  }
}

} // namespace

bool allocate_debug_overlay_scratch(DebugOverlayPassResources &pass) noexcept {
  pass.lines = new (std::nothrow) core::DebugLine[kMaxDebugLineDraws];
  pass.spheres = new (std::nothrow) core::DebugSphere[kMaxDebugSphereDraws];
  pass.chunk =
      new (std::nothrow) float[kDebugSegmentChunk * kDebugFloatsPerSegment];
  if ((pass.lines == nullptr) || (pass.spheres == nullptr) ||
      (pass.chunk == nullptr)) {
    release_debug_overlay_scratch(pass);
    return false;
  }
  return true;
}

void release_debug_overlay_scratch(DebugOverlayPassResources &pass) noexcept {
  delete[] pass.lines;
  delete[] pass.spheres;
  delete[] pass.chunk;
  pass.lines = nullptr;
  pass.spheres = nullptr;
  pass.chunk = nullptr;
}

void flush_debug_overlay_pass(FrameFlushContext &ctx,
                              DebugOverlayPassResources &pass) noexcept {
  if (pass.available) {
    draw_primitives(ctx, pass);
  }
  report_text(pass);
  core::debug_draw_tick();
}

} // namespace engine::renderer
