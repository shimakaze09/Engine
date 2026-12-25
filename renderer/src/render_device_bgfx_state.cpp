// Implements the bgfx backend's pass-state entries: the render state each
// draw captures (depth, blend, cull, stencil), and the current pass's
// viewport, scissor and clear, which bgfx holds per view, so each applies
// to the whole pass a render-target bind began. Not every bgfx renderer
// clips a view's clear to its scissor (Direct3D 11 and OpenGL clear the
// whole view), so a clear under a scissor gets a view of its own. Each
// draw's pipeline key, from the state and the bound program and target, is
// counted here too, as each draw readies its submit.

#include "render_device_bgfx_context.h"
#include "render_device_bgfx_internal.h"

#include "engine/renderer/pipeline_key.h"

#include <algorithm>
#include <cstdint>

namespace engine::renderer::bgfx_backend {

namespace {

using bgfx_detail::bgfx_clear_flags;
using bgfx_detail::bgfx_clear_rgba;

// bgfx takes view rectangles in 16-bit pixels.
constexpr std::int32_t kMaxViewCoordinate = 0xFFFF;

bool device_has_stencil() noexcept {
  return (bgfx::getCaps()->formats[bgfx::TextureFormat::D24S8] &
          BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER) != 0U;
}

bool fits_view_coordinate(std::int32_t value) noexcept {
  return (value >= 0) && (value <= kMaxViewCoordinate);
}

void bgfx_apply_render_state(const RenderState &state) noexcept {
  BgfxDeviceContext &ctx = device_context();
  // Whole state is captured and applied per submit (bgfx's model); the
  // per-pass reset the contract promises falls out of that.
  ctx.currentState = state;
  if ((state.stencil.test != StencilTest::Disabled) &&
      !ctx.device.caps.stencil) {
    drop_operation("apply_render_state: stencil test without caps.stencil");
    ctx.currentState.stencil = StencilState{};
  }
}

void bgfx_set_front_face(FrontFace face) noexcept {
  device_context().frontFace = face;
}

/// The state the next draw is submitted with. bgfx culls by how a triangle
/// winds alone, so where front faces wind clockwise the culling of a side
/// goes out as that of the other.
RenderState submitted_state(const BgfxDeviceContext &ctx) noexcept {
  RenderState state = ctx.currentState;
  if ((ctx.frontFace == FrontFace::Clockwise) &&
      (state.cull != CullMode::None)) {
    state.cull =
        (state.cull == CullMode::Back) ? CullMode::Front : CullMode::Back;
  }
  return state;
}

/// The part of `a` inside `b`; zero width or height when they miss.
BgfxPassRect intersect(BgfxPassRect a, BgfxPassRect b) noexcept {
  const int left = std::max<int>(a.x, b.x);
  const int top = std::max<int>(a.y, b.y);
  const int right = std::min<int>(a.x + a.width, b.x + b.width);
  const int bottom = std::min<int>(a.y + a.height, b.y + b.height);
  if ((right <= left) || (bottom <= top)) {
    return BgfxPassRect{};
  }
  return BgfxPassRect{static_cast<std::uint16_t>(left),
                      static_cast<std::uint16_t>(top),
                      static_cast<std::uint16_t>(right - left),
                      static_cast<std::uint16_t>(bottom - top)};
}

bool is_empty(BgfxPassRect rect) noexcept {
  return (rect.width == 0U) || (rect.height == 0U);
}

/// Carries the pass on in a fresh view on `target` with `viewport` and
/// `scissor`, so what it records next lands after everything before.
void continue_pass(bgfx::FrameBufferHandle target, BgfxPassRect viewport,
                   BgfxPassRect scissor) noexcept {
  BgfxDeviceContext &ctx = device_context();
  std::uint16_t next = 0U;
  if (!claim_sequential_view(target, &next)) {
    return;
  }
  ctx.currentView = next;
  set_pass_viewport(next, viewport);
  ctx.passScissor = scissor;
  bgfx::setViewScissor(next, scissor.x, scissor.y, scissor.width,
                       scissor.height);
}

void bgfx_set_viewport(std::int32_t x, std::int32_t y, std::int32_t w,
                       std::int32_t h) noexcept {
  if ((w < 0) || (h < 0)) {
    drop_operation("set_viewport: negative extent");
    return;
  }
  // The rect is passed through in bgfx's top-left origin convention.
  set_pass_viewport(
      device_context().currentView,
      {static_cast<std::uint16_t>(x), static_cast<std::uint16_t>(y),
       static_cast<std::uint16_t>(w), static_cast<std::uint16_t>(h)});
}

void bgfx_set_scissor(const ScissorRect &rect) noexcept {
  if (!fits_view_coordinate(rect.x) || !fits_view_coordinate(rect.y) ||
      !fits_view_coordinate(rect.width) || !fits_view_coordinate(rect.height)) {
    drop_operation("set_scissor: rectangle outside 0..65535");
    return;
  }
  // bgfx clips the view's draws to the view scissor, and reads a
  // zero-area rectangle as none, the contract's own meaning. It clips the
  // whole view, so a view already holding work is left as it is.
  BgfxDeviceContext &ctx = device_context();
  const BgfxPassRect scissor{static_cast<std::uint16_t>(rect.x),
                             static_cast<std::uint16_t>(rect.y),
                             static_cast<std::uint16_t>(rect.width),
                             static_cast<std::uint16_t>(rect.height)};
  if (ctx.passViewUsed) {
    continue_pass(ctx.passFrameBuffer, ctx.passViewport, scissor);
    return;
  }
  ctx.passScissor = scissor;
  bgfx::setViewScissor(ctx.currentView, scissor.x, scissor.y, scissor.width,
                       scissor.height);
}

/// Clears the part of the pass's viewport inside its scissor on a view of
/// its own, then carries the pass on in a fresh view with the same
/// target, viewport and scissor, so draws recorded before the clear stay
/// under it and those after it land on top.
void clear_under_scissor(std::uint16_t flags, std::uint32_t rgba) noexcept {
  BgfxDeviceContext &ctx = device_context();
  const bgfx::FrameBufferHandle target = ctx.passFrameBuffer;
  const BgfxPassRect viewport = ctx.passViewport;
  const BgfxPassRect scissor = ctx.passScissor;
  const BgfxPassRect cleared = intersect(viewport, scissor);
  std::uint16_t clearView = 0U;
  if (is_empty(cleared) || !claim_sequential_view(target, &clearView)) {
    return;
  }
  bgfx::setViewRect(clearView, cleared.x, cleared.y, cleared.width,
                    cleared.height);
  bgfx::setViewClear(clearView, flags, rgba, 1.0F, 0U);
  bgfx::touch(clearView);
  continue_pass(target, viewport, scissor);
}

void bgfx_clear(ClearFlags flags, float r, float g, float b, float a) noexcept {
  BgfxDeviceContext &ctx = device_context();
  if (!view_accepts_draws("clear")) {
    return;
  }
  if (!is_empty(ctx.passScissor)) {
    clear_under_scissor(bgfx_clear_flags(flags), bgfx_clear_rgba(r, g, b, a));
    return;
  }
  bgfx::setViewClear(ctx.currentView, bgfx_clear_flags(flags),
                     bgfx_clear_rgba(r, g, b, a), 1.0f, 0U);
  bgfx::touch(ctx.currentView);
  ctx.passViewUsed = true;
}

} // namespace

void begin_pass_view(std::uint16_t view,
                     bgfx::FrameBufferHandle frameBuffer) noexcept {
  BgfxDeviceContext &ctx = device_context();
  ctx.passFrameBuffer = frameBuffer;
  ctx.passViewport = BgfxPassRect{};
  ctx.passScissor = BgfxPassRect{};
  ctx.passViewUsed = false;
  bgfx::setViewScissor(view);
}

void set_pass_viewport(std::uint16_t view, BgfxPassRect rect) noexcept {
  device_context().passViewport = rect;
  bgfx::setViewRect(view, rect.x, rect.y, rect.width, rect.height);
}

void record_draw_pipeline(std::uint64_t vertexInput, PrimitiveTopology topology,
                          const RenderState &state) noexcept {
  BgfxDeviceContext &ctx = device_context();
  const PipelineKey key = make_pipeline_key(ctx.currentProgram, vertexInput,
                                            topology, state, ctx.passFormats);
  // A full table refuses the key, and the frame's count holds at its
  // capacity, as DeviceDebugStats::framePipelines says.
  static_cast<void>(ctx.framePipelineKeys.insert(pipeline_key_hash(key), 0U));
}

void fill_bgfx_state_entries(RenderDevice *device) noexcept {
  device->caps.stencil = device_has_stencil();
  device->apply_render_state = &bgfx_apply_render_state;
  device->set_front_face = &bgfx_set_front_face;
  device->set_viewport = &bgfx_set_viewport;
  device->set_scissor = &bgfx_set_scissor;
  device->clear = &bgfx_clear;
}

BgfxProgramRecord *prepare_draw_submit(std::uint64_t vertexInput,
                                       PrimitiveTopology topology) noexcept {
  BgfxDeviceContext &ctx = device_context();
  BgfxProgramRecord *program = draw_program_record();
  if ((program == nullptr) || !apply_storage_bindings(*program)) {
    return nullptr;
  }
  const RenderState state = submitted_state(ctx);
  record_draw_pipeline(vertexInput, topology, state);
  bgfx::setState(bgfx_detail::bgfx_state_bits(state, topology));
  bgfx::setStencil(bgfx_detail::bgfx_stencil_bits(state.stencil));
  ctx.passViewUsed = true;
  apply_staged_uniforms();
  apply_program_samplers(*program);
  return program;
}

} // namespace engine::renderer::bgfx_backend
