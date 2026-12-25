// Verifies the render device's pipeline-state contract off the GPU: the
// exact bgfx bits for every cull, blend and stencil value and for the
// stencil clear and format, and, on the bgfx Noop renderer, what the
// device accepts and drops — a Depth24Stencil8 render target, the scissor
// rectangle's bounds and the view a scissored clear takes, and a stencil
// test or stencil format on a device without caps.stencil. The null device's
// state entries are checked too. What the states draw is the device-state GPU
// test's.

#include "engine/renderer/render_device.h"
#include "render_device_bgfx_context.h"
#include "render_device_bgfx_internal.h"
#include "render_device_null.h"

#include "../test_harness.h"

#include <array>
#include <cstdint>
#include <utility>

namespace {

using namespace engine::renderer;
using engine::tests::TestContext;

std::uint64_t dropped(const RenderDevice *dev) noexcept {
  return dev->debug_stats().droppedOperations;
}

void test_cull_and_blend_bits(TestContext &t) {
  using bgfx_detail::bgfx_state_bits;
  RenderState state{};
  state.depthWrite = false;
  state.colorWrite = false;
  const auto bits = [&state]() noexcept {
    return bgfx_state_bits(state, PrimitiveTopology::Triangles);
  };
  t.check(bits() == 0U, "no writes, test, blend or cull is zero bits");
  state.cull = CullMode::Back;
  t.check(bits() == BGFX_STATE_CULL_CW, "Back culls clockwise");
  state.cull = CullMode::Front;
  t.check(bits() == BGFX_STATE_CULL_CCW, "Front culls counter-clockwise");
  state.cull = CullMode::None;

  const std::array<std::pair<BlendMode, std::uint64_t>, 6> blends = {{
      {BlendMode::Disabled, 0U},
      {BlendMode::Alpha, BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_SRC_ALPHA,
                                               BGFX_STATE_BLEND_INV_SRC_ALPHA)},
      {BlendMode::Additive,
       BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_SRC_ALPHA, BGFX_STATE_BLEND_ONE)},
      {BlendMode::Premultiplied,
       BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE,
                             BGFX_STATE_BLEND_INV_SRC_ALPHA)},
      {BlendMode::Multiply, BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_DST_COLOR,
                                                  BGFX_STATE_BLEND_ZERO)},
      {BlendMode::AlphaColorOnly,
       BGFX_STATE_BLEND_FUNC_SEPARATE(
           BGFX_STATE_BLEND_SRC_ALPHA, BGFX_STATE_BLEND_INV_SRC_ALPHA,
           BGFX_STATE_BLEND_ZERO, BGFX_STATE_BLEND_ONE)},
  }};
  bool blendsExact = true;
  for (const auto &[mode, expected] : blends) {
    state.blend = mode;
    blendsExact = blendsExact && (bits() == expected);
  }
  t.check(blendsExact, "every blend mode's function pair exact");

  state.blend = BlendMode::Disabled;
  state.depthTest = DepthTest::Always;
  t.check(bits() == BGFX_STATE_DEPTH_TEST_ALWAYS, "depth Always exact");
}

void test_stencil_bits(TestContext &t) {
  using bgfx_detail::bgfx_stencil_bits;
  t.check(bgfx_stencil_bits(StencilState{}) == BGFX_STENCIL_NONE,
          "a disabled stencil test is BGFX_STENCIL_NONE");

  StencilState masked{};
  masked.test = StencilTest::Equal;
  masked.reference = 0x5AU;
  masked.readMask = 0x0FU;
  masked.stencilFail = StencilOp::Zero;
  masked.depthFail = StencilOp::IncrementWrap;
  masked.pass = StencilOp::Replace;
  t.check(bgfx_stencil_bits(masked) ==
              (BGFX_STENCIL_TEST_EQUAL | BGFX_STENCIL_FUNC_REF(0x5AU) |
               BGFX_STENCIL_FUNC_RMASK(0x0FU) | BGFX_STENCIL_OP_FAIL_S_ZERO |
               BGFX_STENCIL_OP_FAIL_Z_INCR | BGFX_STENCIL_OP_PASS_Z_REPLACE),
          "test, reference, mask and all three operations exact");

  const std::array<std::pair<StencilTest, std::uint32_t>, 8> tests = {{
      {StencilTest::Always, BGFX_STENCIL_TEST_ALWAYS},
      {StencilTest::Never, BGFX_STENCIL_TEST_NEVER},
      {StencilTest::Equal, BGFX_STENCIL_TEST_EQUAL},
      {StencilTest::NotEqual, BGFX_STENCIL_TEST_NOTEQUAL},
      {StencilTest::Less, BGFX_STENCIL_TEST_LESS},
      {StencilTest::LessEqual, BGFX_STENCIL_TEST_LEQUAL},
      {StencilTest::Greater, BGFX_STENCIL_TEST_GREATER},
      {StencilTest::GreaterEqual, BGFX_STENCIL_TEST_GEQUAL},
  }};
  bool testsExact = true;
  for (const auto &[test, expected] : tests) {
    StencilState state{};
    state.test = test;
    testsExact =
        testsExact &&
        ((bgfx_stencil_bits(state) & BGFX_STENCIL_TEST_MASK) == expected);
  }
  t.check(testsExact, "every stencil comparison exact");

  const std::array<std::pair<StencilOp, std::uint32_t>, 8> ops = {{
      {StencilOp::Keep, BGFX_STENCIL_OP_PASS_Z_KEEP},
      {StencilOp::Zero, BGFX_STENCIL_OP_PASS_Z_ZERO},
      {StencilOp::Replace, BGFX_STENCIL_OP_PASS_Z_REPLACE},
      {StencilOp::IncrementClamp, BGFX_STENCIL_OP_PASS_Z_INCRSAT},
      {StencilOp::DecrementClamp, BGFX_STENCIL_OP_PASS_Z_DECRSAT},
      {StencilOp::IncrementWrap, BGFX_STENCIL_OP_PASS_Z_INCR},
      {StencilOp::DecrementWrap, BGFX_STENCIL_OP_PASS_Z_DECR},
      {StencilOp::Invert, BGFX_STENCIL_OP_PASS_Z_INVERT},
  }};
  bool opsExact = true;
  for (const auto &[op, expected] : ops) {
    StencilState state{};
    state.test = StencilTest::Always;
    state.pass = op;
    opsExact =
        opsExact &&
        ((bgfx_stencil_bits(state) & BGFX_STENCIL_OP_PASS_Z_MASK) == expected);
  }
  t.check(opsExact, "every stencil operation exact");
}

void test_clear_and_format(TestContext &t) {
  using bgfx_detail::bgfx_clear_flags;
  using bgfx_detail::bgfx_texel_upload;
  t.check(bgfx_clear_flags(ClearFlags::Stencil) == BGFX_CLEAR_STENCIL,
          "stencil clear flag translates");
  t.check(bgfx_clear_flags(ClearFlags::All) ==
              (BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH | BGFX_CLEAR_STENCIL),
          "All clears colour, depth and stencil");
  t.check(
      bgfx_texel_upload(TextureFormat::Depth24Stencil8, TexelData::U8).format ==
          bgfx::TextureFormat::D24S8,
      "Depth24Stencil8 maps to D24S8");
  t.check(is_depth_format(TextureFormat::Depth24) &&
              is_depth_format(TextureFormat::Depth24Stencil8) &&
              !is_depth_format(TextureFormat::R32F),
          "both depth formats, and only they, are depth formats");
}

DeviceTextureHandle make_texture(const RenderDevice *dev,
                                 TextureFormat format) noexcept {
  TextureDesc desc{};
  desc.format = format;
  desc.width = 8;
  desc.height = 8;
  return dev->create_texture(desc);
}

void test_stencil_target(TestContext &t, const RenderDevice *dev) {
  t.check(dev->caps.stencil, "Noop lists D24S8 as a framebuffer format");
  const DeviceTextureHandle color = make_texture(dev, TextureFormat::RGBA8);
  const DeviceTextureHandle depth =
      make_texture(dev, TextureFormat::Depth24Stencil8);
  RenderTargetDesc desc{};
  desc.colorCount = 1U;
  desc.colors[0].texture = color;
  desc.depth.texture = depth;
  const RenderTargetHandle target = dev->create_render_target(desc);
  t.check((depth.value != 0U) && (target.value != 0U),
          "a Depth24Stencil8 depth attachment makes a target");

  const std::uint64_t before = dropped(dev);
  const std::uint8_t texel[4] = {};
  TextureDesc withPixels{};
  withPixels.format = TextureFormat::Depth24Stencil8;
  withPixels.width = 1;
  withPixels.height = 1;
  withPixels.pixels = texel;
  t.check(dev->create_texture(withPixels).value == 0U,
          "Depth24Stencil8 refuses client texels");
  t.check(dropped(dev) == before + 1U, "the refusal is counted");
  dev->destroy_render_target(target);
  dev->destroy_texture(color);
  dev->destroy_texture(depth);
}

void test_scissor_bounds(TestContext &t, const RenderDevice *dev) {
  dev->bind_render_target(kBackBufferTarget);
  const std::uint64_t before = dropped(dev);
  dev->set_scissor(ScissorRect{0, 0, 16, 16});
  dev->set_scissor(ScissorRect{});
  dev->set_scissor(ScissorRect{0xFFFF, 0xFFFF, 0, 0});
  t.check(dropped(dev) == before, "in-range and zero-area scissors accepted");
  dev->set_scissor(ScissorRect{-1, 0, 4, 4});
  dev->set_scissor(ScissorRect{0, 0, 4, -4});
  dev->set_scissor(ScissorRect{0, 0, 0x10000, 4});
  t.check(dropped(dev) == before + 3U,
          "a negative or past-16-bit scissor is dropped and counted");
}

/// A clear under a scissor takes a view of its own, since not every bgfx
/// renderer clips a view's clear to its scissor, and the pass carries on
/// in a fresh view after it; an unclipped clear, or one whose scissor
/// misses the viewport, takes none. A scissor set after recorded work
/// starts a fresh view, since some renderers clip a view's whole clear.
void test_scissored_clear_views(TestContext &t, const RenderDevice *dev) {
  const std::uint16_t &views = bgfx_backend::device_context().viewsUsed;
  const std::uint16_t &current = bgfx_backend::device_context().currentView;
  dev->bind_render_target(kBackBufferTarget);
  dev->set_viewport(0, 0, 64, 64);
  std::uint16_t before = views;
  dev->clear(ClearFlags::Color, 0.0F, 0.0F, 0.0F, 1.0F);
  t.check(views == before, "an unclipped clear stays in its pass's view");
  dev->set_scissor(ScissorRect{8, 8, 16, 16});
  before = views;
  dev->clear(ClearFlags::Color, 1.0F, 0.0F, 0.0F, 1.0F);
  t.check((views == before + 2U) && (current == views - 1U),
          "a scissored clear takes a view, and the pass a fresh one after it");
  dev->set_scissor(ScissorRect{100, 100, 8, 8});
  before = views;
  dev->clear(ClearFlags::Color, 1.0F, 0.0F, 0.0F, 1.0F);
  t.check(views == before,
          "a scissor outside the viewport clears nothing and takes no view");

  // bgfx scissors a whole view, so a scissor set after a clear or a draw
  // continues the pass in a fresh view and leaves those unclipped.
  dev->bind_render_target(kBackBufferTarget);
  dev->set_viewport(0, 0, 64, 64);
  dev->clear(ClearFlags::Color, 0.0F, 0.0F, 1.0F, 1.0F);
  before = views;
  dev->set_scissor(ScissorRect{0, 0, 32, 64});
  t.check(views == before + 1U,
          "a scissor after a clear continues the pass in a fresh view");
  before = views;
  dev->set_scissor(ScissorRect{0, 0, 16, 64});
  t.check(views == before,
          "a scissor over a view that holds nothing yet takes none");
}

/// A device without stencil: the backend's own caps flag is cleared for
/// the duration, as a device whose GPU lacks D24S8 targets reports it.
void test_without_stencil(TestContext &t, const RenderDevice *dev) {
  bool &stencil = bgfx_backend::device_context().device.caps.stencil;
  stencil = false;
  const std::uint64_t before = dropped(dev);
  t.check(make_texture(dev, TextureFormat::Depth24Stencil8).value == 0U,
          "Depth24Stencil8 refused without caps.stencil");
  RenderState state{};
  state.stencil.test = StencilTest::Equal;
  dev->apply_render_state(state);
  t.check(dropped(dev) == before + 2U,
          "the format and a stencil test are dropped and counted");
  t.check(bgfx_backend::device_context().currentState.stencil.test ==
              StencilTest::Disabled,
          "the dropped stencil test is not applied to later draws");
  state.stencil.test = StencilTest::Disabled;
  dev->apply_render_state(state);
  t.check(dropped(dev) == before + 2U, "a disabled stencil test is accepted");
  stencil = true;
}

void test_null_device(TestContext &t) {
  RenderDevice device{};
  fill_null_render_device(&device);
  t.check(device.caps.stencil && (device.set_scissor != nullptr),
          "the null device reports stencil and fills set_scissor");
  t.check(device.set_front_face != nullptr,
          "and set_front_face, which a mirrored draw calls");
}

/// Headless runs take no path that no drawing device takes: every optional
/// feature the null device reports is one the bgfx backend has.
void test_null_device_claims_what_bgfx_has(TestContext &t,
                                           const DeviceCaps &bgfx) {
  RenderDevice device{};
  fill_null_render_device(&device);
  const DeviceCaps &null = device.caps;
  t.check(!null.instancing || bgfx.instancing, "instancing");
  t.check(!null.timestampQueries || bgfx.timestampQueries, "timestamps");
  t.check(!null.cookedPrograms || bgfx.cookedPrograms, "cooked programs");
  t.check(!null.compute || bgfx.compute, "compute");
  t.check(!null.drawIndirect || bgfx.drawIndirect, "indirect draws");
}

} // namespace

int main() {
  TestContext t{};
  test_cull_and_blend_bits(t);
  test_stencil_bits(t);
  test_clear_and_format(t);
  test_null_device(t);
  t.check(initialize_render_device(), "initialize succeeds on Noop");
  const RenderDevice *dev = render_device();
  if (dev != nullptr) {
    test_null_device_claims_what_bgfx_has(t, dev->caps);
    test_stencil_target(t, dev);
    test_scissor_bounds(t, dev);
    test_scissored_clear_views(t, dev);
    test_without_stencil(t, dev);
  }
  shutdown_render_device();
  return t.finish("render_device_state");
}
