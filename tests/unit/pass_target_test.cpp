// Verifies that a pass's bind derives its clears from the load ops it
// declares (pass_target.h): a colour or depth Clear clears that
// attachment once, with the declared colour, after the target, its
// rectangle and the pass's state; Load and DontCare clear nothing.

#include "pass_target.h"

#include "../test_harness.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace {

namespace r = engine::renderer;

engine::tests::TestContext g_tests;

/// The device calls a bind made, in order.
std::vector<std::string> g_calls;
r::ClearFlags g_clearFlags = r::ClearFlags::Color;
std::array<float, 4> g_clearColor{};

void record_bind(r::RenderTargetHandle) noexcept {
  g_calls.emplace_back("bind");
}
void record_viewport(std::int32_t, std::int32_t, std::int32_t,
                     std::int32_t) noexcept {
  g_calls.emplace_back("viewport");
}
void record_state(const r::RenderState &) noexcept {
  g_calls.emplace_back("state");
}
void record_clear(r::ClearFlags flags, float red, float green, float blue,
                  float alpha) noexcept {
  g_calls.emplace_back("clear");
  g_clearFlags = flags;
  g_clearColor = {red, green, blue, alpha};
}

r::RenderDevice recording_device() noexcept {
  r::RenderDevice dev{};
  dev.bind_render_target = &record_bind;
  dev.set_viewport = &record_viewport;
  dev.apply_render_state = &record_state;
  dev.clear = &record_clear;
  return dev;
}

constexpr r::TargetRect kRect{0, 0, 8, 8};
constexpr r::RenderTargetHandle kTarget{7U};

/// EXPECTATION: a colour and depth Clear is one clear of both, with the
/// declared colour, after the bind, the rectangle and the state.
void check_clear_both() noexcept {
  const r::RenderDevice dev = recording_device();
  constexpr r::PassAttachments kClear{.colorLoad = r::LoadOp::Clear,
                                      .depthLoad = r::LoadOp::Clear,
                                      .clearColor = {0.25F, 0.5F, 0.75F, 1.0F}};
  g_calls.clear();
  r::bind_pass_target(&dev, kTarget, kRect, kClear, r::RenderState{});
  g_tests.check(
      g_calls == std::vector<std::string>{"bind", "viewport", "state", "clear"},
      "the clear follows the bind, the rectangle and the state");
  g_tests.check(g_clearFlags == r::ClearFlags::ColorDepth,
                "a colour and depth Clear clears both");
  g_tests.check(g_clearColor == std::array<float, 4>{0.25F, 0.5F, 0.75F, 1.0F},
                "with the declared colour");
}

/// EXPECTATION: a Clear of one attachment clears only that one.
void check_clear_one() noexcept {
  const r::RenderDevice dev = recording_device();
  g_calls.clear();
  r::bind_pass_target(&dev, kTarget, kRect,
                      r::PassAttachments{.colorLoad = r::LoadOp::Clear});
  g_tests.check((g_calls.size() == 3U) &&
                    (g_clearFlags == r::ClearFlags::Color),
                "a colour Clear clears the colour alone");
  g_calls.clear();
  r::bind_pass_target(&dev, kTarget, kRect,
                      r::PassAttachments{.depthLoad = r::LoadOp::Clear});
  g_tests.check((g_calls.size() == 3U) &&
                    (g_clearFlags == r::ClearFlags::Depth),
                "a depth Clear clears the depth alone");
}

/// EXPECTATION: a pass that loads, or does not care, clears nothing.
void check_no_clear() noexcept {
  const r::RenderDevice dev = recording_device();
  g_calls.clear();
  r::bind_pass_target(&dev, kTarget, kRect, r::kDrawOver);
  r::bind_pass_target(&dev, kTarget, kRect, r::kOverwriteColor,
                      r::RenderState{});
  g_tests.check(g_calls == std::vector<std::string>{"bind", "viewport", "bind",
                                                    "viewport", "state"},
                "Load and DontCare clear nothing");
}

/// EXPECTATION: a missing device, or a device without a clear, is skipped
/// over rather than called.
void check_missing_entries() noexcept {
  g_calls.clear();
  r::bind_pass_target(nullptr, kTarget, kRect,
                      r::PassAttachments{.colorLoad = r::LoadOp::Clear});
  r::RenderDevice dev = recording_device();
  dev.clear = nullptr;
  r::bind_pass_target(&dev, kTarget, kRect,
                      r::PassAttachments{.colorLoad = r::LoadOp::Clear});
  g_tests.check(g_calls == std::vector<std::string>{"bind", "viewport"},
                "no device, or no clear entry point, issues no clear");
}

} // namespace

/// Runs this executable or test program.
int main() {
  check_clear_both();
  check_clear_one();
  check_no_clear();
  check_missing_entries();
  return g_tests.finish("pass_target");
}
