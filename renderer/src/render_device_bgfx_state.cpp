// Implements the bgfx backend's pass-state entries: the render state each
// draw captures (depth, blend, cull, stencil), and the current pass's
// viewport, scissor and clear, which bgfx holds per view, so each applies
// to the whole pass a render-target bind began.

#include "render_device_bgfx_context.h"
#include "render_device_bgfx_internal.h"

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

void bgfx_set_viewport(std::int32_t x, std::int32_t y, std::int32_t w,
                       std::int32_t h) noexcept {
  BgfxDeviceContext &ctx = device_context();
  if ((w < 0) || (h < 0)) {
    drop_operation("set_viewport: negative extent");
    return;
  }
  // The rect is passed through in bgfx's top-left origin convention.
  bgfx::setViewRect(ctx.currentView, static_cast<std::uint16_t>(x),
                    static_cast<std::uint16_t>(y),
                    static_cast<std::uint16_t>(w),
                    static_cast<std::uint16_t>(h));
}

void bgfx_set_scissor(const ScissorRect &rect) noexcept {
  if (!fits_view_coordinate(rect.x) || !fits_view_coordinate(rect.y) ||
      !fits_view_coordinate(rect.width) || !fits_view_coordinate(rect.height)) {
    drop_operation("set_scissor: rectangle outside 0..65535");
    return;
  }
  // bgfx clips both the view's clear and its draws to the view scissor,
  // and reads a zero-area rectangle as none, the contract's own meaning.
  bgfx::setViewScissor(device_context().currentView,
                       static_cast<std::uint16_t>(rect.x),
                       static_cast<std::uint16_t>(rect.y),
                       static_cast<std::uint16_t>(rect.width),
                       static_cast<std::uint16_t>(rect.height));
}

void bgfx_clear(ClearFlags flags, float r, float g, float b, float a) noexcept {
  BgfxDeviceContext &ctx = device_context();
  if (!view_accepts_draws("clear")) {
    return;
  }
  bgfx::setViewClear(ctx.currentView, bgfx_clear_flags(flags),
                     bgfx_clear_rgba(r, g, b, a), 1.0f, 0U);
  bgfx::touch(ctx.currentView);
}

} // namespace

void fill_bgfx_state_entries(RenderDevice *device) noexcept {
  device->caps.stencil = device_has_stencil();
  device->apply_render_state = &bgfx_apply_render_state;
  device->set_viewport = &bgfx_set_viewport;
  device->set_scissor = &bgfx_set_scissor;
  device->clear = &bgfx_clear;
}

} // namespace engine::renderer::bgfx_backend
