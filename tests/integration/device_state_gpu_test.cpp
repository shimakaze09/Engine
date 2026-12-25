// GPU check of the render device's pipeline state on the real backend:
// each state draws into its own 16x16 tile along the top of the back
// buffer, which is read back and compared with what that state must
// leave there.
//
//   * Additive, Premultiplied and Multiply blends each draw one colour,
//     alpha included, over a cleared tile, so the tile holds the blend
//     equation's result and no other blend's.
//   * A second pass over a cleared tile clears it again under an 8x8
//     scissor, which only the inner square takes.
//   * A draw under a left-half scissor colours only the left half.
//   * Culling: two full-tile triangles, one wound each way, drawn in two
//     colours. Front culling keeps the clockwise one alone, Back culling
//     the counter-clockwise one alone; a wrong mapping or a winding the
//     contract does not promise shows the other colour. While the device
//     takes clockwise triangles as front faces, as for a mirrored mesh,
//     each keeps the other one alone.
//   * Stencil: a Depth24Stencil8 target is cleared, a draw under a
//     left-half scissor writes reference 1 without colour, and a draw
//     testing Equal 1 colours only where it was written. The present
//     program then carries the target to its tile.
//
// Every expected channel is a whole 8-bit level, so each texel must match
// to within the one level the readback rounds. Each tile's pattern is the
// same top to bottom, so the backend's row order is not under test. The
// probe's shaders are the tests' own (tests/gpu_shaders). A device without
// cooked programs or readback is a stated skip, and one without
// caps.stencil skips the stencil tile alone, saying so.

#include "../cooked_test_stages.h"
#include "../gpu_scene_fixture.h"

#include "command_buffer_context.h"
#include "present_pass.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <system_error>
#include <vector>

namespace {

namespace r = engine::renderer;
using engine::tests::CapturedFrame;

constexpr std::int32_t kSide = 16;
constexpr std::int32_t kHalf = kSide / 2;

enum Tile : std::int32_t {
  kAdditive = 0,
  kPremultiplied,
  kMultiply,
  kScissorClear,
  kScissorDraw,
  kCullFront,
  kCullBack,
  kTurnedCullFront,
  kTurnedCullBack,
  kStencil,
  kTileCount,
};

/// An 8-bit RGB level triple.
struct Levels final {
  int r = 0;
  int g = 0;
  int b = 0;
};

constexpr float level(int value) noexcept {
  return static_cast<float>(value) / 255.0F;
}

// Additive: src * alpha + dst = (128, 64, 0) * 0.5 + 64 = (128, 96, 64).
constexpr std::array<float, 4> kAdditiveDst = {level(64), level(64), level(64),
                                               1.0F};
constexpr std::array<float, 4> kAdditiveSrc = {level(128), level(64), 0.0F,
                                               0.5F};
// Premultiplied: src + dst * (1 - alpha) = (64, 32, 16) + (200, 100, 40)
// * 0.5 = (164, 82, 36); straight alpha would give (132, 66, 28).
constexpr std::array<float, 4> kPremultipliedDst = {level(200), level(100),
                                                    level(40), 1.0F};
constexpr std::array<float, 4> kPremultipliedSrc = {level(64), level(32),
                                                    level(16), 0.5F};
// Multiply: src * dst = (128, 128, 255) * (255, 128, 64) / 255
// = (128, 64.25, 64).
constexpr std::array<float, 4> kMultiplyDst = {1.0F, level(128), level(64),
                                               1.0F};
constexpr std::array<float, 4> kMultiplySrc = {level(128), level(128), 1.0F,
                                               1.0F};
constexpr std::array<float, 4> kBlue = {0.0F, 0.0F, 1.0F, 1.0F};
constexpr std::array<float, 4> kRed = {1.0F, 0.0F, 0.0F, 1.0F};
constexpr std::array<float, 4> kGreen = {0.0F, 1.0F, 0.0F, 1.0F};
constexpr std::array<float, 4> kWhite = {1.0F, 1.0F, 1.0F, 1.0F};
constexpr std::array<float, 4> kBlack = {0.0F, 0.0F, 0.0F, 1.0F};

// Two full-tile triangles in normalized device coordinates: vertices 0-2
// wind counter-clockwise (y up), 3-5 the same corners clockwise.
constexpr std::array<float, 18> kTriangles = {
    -1.0F, -1.0F, 0.0F, 3.0F,  -1.0F, 0.0F, -1.0F, 3.0F,  0.0F,
    -1.0F, -1.0F, 0.0F, -1.0F, 3.0F,  0.0F, 3.0F,  -1.0F, 0.0F};
constexpr std::int32_t kCounterClockwise = 0;
constexpr std::int32_t kClockwise = 3;

/// The probe's device resources, destroyed together.
struct Probe final {
  r::DeviceProgramHandle program{};
  r::ShaderParam color{};
  r::DeviceBufferHandle vertices{};
  r::DeviceGeometryHandle triangles{};
  r::DeviceTextureHandle stencilColor{};
  r::DeviceTextureHandle stencilDepth{};
  r::RenderTargetHandle stencilTarget{};

  void destroy(const r::RenderDevice &dev) const noexcept {
    // The empty handle names the back buffer, so it is never destroyed.
    if (stencilTarget != r::RenderTargetHandle{}) {
      dev.destroy_render_target(stencilTarget);
    }
    dev.destroy_texture(stencilColor);
    dev.destroy_texture(stencilDepth);
    dev.destroy_geometry(triangles);
    dev.destroy_buffer(vertices);
    dev.destroy_program(program);
  }
};

r::DeviceProgramHandle link_probe(const r::RenderDevice &dev) {
  using engine::tests::load_cooked_stage;
  const auto vs =
      load_cooked_stage(dev, ENGINE_TEST_SHADER_DIR, "solid_color.vert");
  const auto fs =
      load_cooked_stage(dev, ENGINE_TEST_SHADER_DIR, "solid_color.frag");
  if (!vs.ok || !fs.ok) {
    return r::kInvalidDeviceProgram;
  }
  const auto size = [](const std::vector<char> &bytes) noexcept {
    return static_cast<std::ptrdiff_t>(bytes.size());
  };
  if (vs.meta.empty() || (dev.create_program_binary_introspected == nullptr)) {
    return dev.create_program_binary(vs.binary.data(), size(vs.binary),
                                     fs.binary.data(), size(fs.binary));
  }
  return dev.create_program_binary_introspected(
      vs.binary.data(), size(vs.binary), fs.binary.data(), size(fs.binary),
      vs.meta.data(), size(vs.meta), fs.meta.data(), size(fs.meta));
}

/// Creates the stencil tile's 16x16 colour and Depth24Stencil8 target.
bool create_stencil_target(const r::RenderDevice &dev, Probe *probe) {
  r::TextureDesc color{};
  color.format = r::TextureFormat::RGBA8;
  color.width = kSide;
  color.height = kSide;
  color.filter = r::TextureFilter::Nearest;
  r::TextureDesc depth = color;
  depth.format = r::TextureFormat::Depth24Stencil8;
  probe->stencilColor = dev.create_texture(color);
  probe->stencilDepth = dev.create_texture(depth);
  r::RenderTargetDesc target{};
  target.colorCount = 1U;
  target.colors[0].texture = probe->stencilColor;
  target.depth.texture = probe->stencilDepth;
  probe->stencilTarget = dev.create_render_target(target);
  // A refused target comes back as the empty handle.
  return probe->stencilTarget != r::RenderTargetHandle{};
}

/// Creates the program, the triangles and, with caps.stencil, the
/// stencil target; false (with the reason printed) when one is refused.
bool create_probe(const r::RenderDevice &dev, Probe *probe) {
  probe->program = link_probe(dev);
  probe->color = dev.shader_param(probe->program, "u_color");
  r::BufferDesc buffer{};
  buffer.sizeBytes = static_cast<std::ptrdiff_t>(sizeof(kTriangles));
  buffer.data = kTriangles.data();
  probe->vertices = dev.create_buffer(buffer);
  r::GeometryDesc geometry{};
  geometry.vertexBuffer = probe->vertices;
  geometry.layout.strideBytes = 3 * static_cast<std::int32_t>(sizeof(float));
  geometry.layout.attributeCount = 1U;
  geometry.layout.attributes[0] = {r::VertexSemantic::Position, 3, 0};
  probe->triangles = dev.create_geometry(geometry);
  if ((probe->program == r::kInvalidDeviceProgram) || !probe->color.valid() ||
      (probe->triangles == r::kInvalidDeviceGeometry)) {
    std::fprintf(stderr, "FAIL: the device refused the probe program or "
                         "its triangles\n");
    return false;
  }
  if (dev.caps.stencil && !create_stencil_target(dev, probe)) {
    std::fprintf(stderr, "FAIL: caps.stencil is set but a Depth24Stencil8 "
                         "target was refused\n");
    return false;
  }
  return true;
}

void begin_pass(const r::RenderDevice &dev, r::RenderTargetHandle target,
                std::int32_t x) noexcept {
  dev.bind_render_target(target);
  dev.set_viewport(x, 0, kSide, kSide);
}

void begin_tile(const r::RenderDevice &dev, Tile tile,
                const std::array<float, 4> &clear) noexcept {
  begin_pass(dev, r::kBackBufferTarget, tile * kSide);
  dev.clear(r::ClearFlags::Color, clear[0], clear[1], clear[2], clear[3]);
}

void draw(const r::RenderDevice &dev, const Probe &probe,
          const r::RenderState &state, std::int32_t winding,
          const std::array<float, 4> &color) noexcept {
  dev.apply_render_state(state);
  dev.bind_program(probe.program);
  dev.set_param_vec4(probe.color, color.data());
  dev.draw(probe.triangles, r::PrimitiveTopology::Triangles, winding, 3);
}

r::RenderState flat(r::BlendMode blend, r::CullMode cull) noexcept {
  r::RenderState state{};
  state.depthWrite = false;
  state.blend = blend;
  state.cull = cull;
  return state;
}

void record_blends(const r::RenderDevice &dev, const Probe &probe) noexcept {
  begin_tile(dev, kAdditive, kAdditiveDst);
  draw(dev, probe, flat(r::BlendMode::Additive, r::CullMode::None),
       kCounterClockwise, kAdditiveSrc);
  begin_tile(dev, kPremultiplied, kPremultipliedDst);
  draw(dev, probe, flat(r::BlendMode::Premultiplied, r::CullMode::None),
       kCounterClockwise, kPremultipliedSrc);
  begin_tile(dev, kMultiply, kMultiplyDst);
  draw(dev, probe, flat(r::BlendMode::Multiply, r::CullMode::None),
       kCounterClockwise, kMultiplySrc);
}

void record_scissors(const r::RenderDevice &dev, const Probe &probe) noexcept {
  begin_tile(dev, kScissorClear, kBlue);
  begin_pass(dev, r::kBackBufferTarget, kScissorClear * kSide);
  dev.set_scissor(r::ScissorRect{kScissorClear * kSide + 4, 4, kHalf, kHalf});
  dev.clear(r::ClearFlags::Color, kRed[0], kRed[1], kRed[2], kRed[3]);

  begin_tile(dev, kScissorDraw, kBlue);
  dev.set_scissor(r::ScissorRect{kScissorDraw * kSide, 0, kHalf, kSide});
  draw(dev, probe, flat(r::BlendMode::Disabled, r::CullMode::None),
       kCounterClockwise, kWhite);
}

void record_culling(const r::RenderDevice &dev, const Probe &probe) noexcept {
  // Each tile draws the face its cull mode keeps first, so the second
  // draw shows only if the mode let the face it must cull through.
  begin_tile(dev, kCullFront, kBlack);
  const r::RenderState front = flat(r::BlendMode::Disabled, r::CullMode::Front);
  draw(dev, probe, front, kClockwise, kGreen);
  draw(dev, probe, front, kCounterClockwise, kRed);
  begin_tile(dev, kCullBack, kBlack);
  const r::RenderState back = flat(r::BlendMode::Disabled, r::CullMode::Back);
  draw(dev, probe, back, kCounterClockwise, kGreen);
  draw(dev, probe, back, kClockwise, kRed);

  dev.set_front_face(r::FrontFace::Clockwise);
  begin_tile(dev, kTurnedCullFront, kBlack);
  draw(dev, probe, front, kCounterClockwise, kGreen);
  draw(dev, probe, front, kClockwise, kRed);
  begin_tile(dev, kTurnedCullBack, kBlack);
  draw(dev, probe, back, kClockwise, kGreen);
  draw(dev, probe, back, kCounterClockwise, kRed);
  dev.set_front_face(r::FrontFace::CounterClockwise);
}

void record_stencil(const r::RenderDevice &dev, const Probe &probe) noexcept {
  begin_pass(dev, probe.stencilTarget, 0);
  dev.clear(r::ClearFlags::All, kBlue[0], kBlue[1], kBlue[2], kBlue[3]);
  dev.set_scissor(r::ScissorRect{0, 0, kHalf, kSide});
  r::RenderState write = flat(r::BlendMode::Disabled, r::CullMode::None);
  write.colorWrite = false;
  write.stencil.test = r::StencilTest::Always;
  write.stencil.reference = 1U;
  write.stencil.pass = r::StencilOp::Replace;
  draw(dev, probe, write, kCounterClockwise, kWhite);

  begin_pass(dev, probe.stencilTarget, 0);
  r::RenderState masked = flat(r::BlendMode::Disabled, r::CullMode::None);
  masked.stencil.test = r::StencilTest::Equal;
  masked.stencil.reference = 1U;
  draw(dev, probe, masked, kCounterClockwise, kRed);

  const r::BackendState &backend = r::backend_state();
  begin_tile(dev, kStencil, kBlack);
  dev.apply_render_state(flat(r::BlendMode::Disabled, r::CullMode::None));
  // The present row's blit copies the stencil probe's colour into the
  // tile; without it nothing is drawn there.
  const r::PresentProgram *present = r::engine_present_program(backend);
  const r::PresentProgram blit =
      (present != nullptr) ? *present : r::PresentProgram{};
  dev.bind_program(blit.program);
  dev.bind_texture_slot(0U, probe.stencilColor);
  if (blit.inputLoc.valid()) {
    dev.set_param_i32(blit.inputLoc, 0);
  }
  dev.draw(backend.emptyGeometry, r::PrimitiveTopology::Triangles, 0, 3);
  dev.bind_texture_slot(0U, r::kInvalidDeviceTexture);
}

/// What texel (x, y) of `tile` must hold.
Levels expected(Tile tile, std::int32_t x, std::int32_t y) noexcept {
  const bool inner = (x >= 4) && (x < 12) && (y >= 4) && (y < 12);
  const bool left = x < kHalf;
  switch (tile) {
  case kAdditive:
    return {128, 96, 64};
  case kPremultiplied:
    return {164, 82, 36};
  case kMultiply:
    return {128, 64, 64};
  case kScissorClear:
    return inner ? Levels{255, 0, 0} : Levels{0, 0, 255};
  case kScissorDraw:
    return left ? Levels{255, 255, 255} : Levels{0, 0, 255};
  case kStencil:
    return left ? Levels{255, 0, 0} : Levels{0, 0, 255};
  case kCullFront:
  case kCullBack:
  case kTurnedCullFront:
  case kTurnedCullBack:
  default:
    return {0, 255, 0};
  }
}

/// Texels of `tile` further than one level from what it must hold; the
/// first is printed.
int tile_mismatches(const CapturedFrame &frame, Tile tile,
                    const char *name) noexcept {
  int mismatches = 0;
  for (std::int32_t y = 0; y < kSide; ++y) {
    for (std::int32_t x = 0; x < kSide; ++x) {
      const Levels want = expected(tile, x, y);
      const auto px = static_cast<std::uint32_t>(tile * kSide + x);
      const auto py = static_cast<std::uint32_t>(y);
      // CapturedFrame channels are blue, green, red.
      const Levels got{frame.channel(px, py, 2U), frame.channel(px, py, 1U),
                       frame.channel(px, py, 0U)};
      if ((std::abs(got.r - want.r) <= 1) && (std::abs(got.g - want.g) <= 1) &&
          (std::abs(got.b - want.b) <= 1)) {
        continue;
      }
      if (mismatches == 0) {
        std::fprintf(stderr,
                     "FAIL: %s texel (%d, %d) is (%d, %d, %d), expected "
                     "(%d, %d, %d)\n",
                     name, x, y, got.r, got.g, got.b, want.r, want.g, want.b);
      }
      ++mismatches;
    }
  }
  return mismatches;
}

bool read_back(CapturedFrame *out) noexcept {
  const char *path = "device_state.tga";
  std::error_code ec{};
  std::filesystem::remove(path, ec);
  if (!r::render_device_bgfx_request_screenshot(path)) {
    return false;
  }
  // Counted in presents, never in time: the pixels arrive a frame or two
  // after the one they were requested on.
  for (int frame = 0; frame < 16; ++frame) {
    r::present_render_device();
    if (std::filesystem::exists(path, ec) &&
        engine::tests::load_captured_tga(path, out)) {
      return true;
    }
  }
  return false;
}

int check_tiles(const CapturedFrame &frame, bool stencil) noexcept {
  constexpr std::array<const char *, kTileCount> kNames = {
      "additive blend",
      "premultiplied blend",
      "multiply blend",
      "scissored clear",
      "scissored draw",
      "front culling",
      "back culling",
      "front culling of turned faces",
      "back culling of turned faces",
      "stencil mask"};
  int failed = 0;
  for (std::int32_t tile = 0; tile < kTileCount; ++tile) {
    if ((tile == kStencil) && !stencil) {
      std::printf("stencil mask: skipped, the device reports no stencil\n");
      continue;
    }
    const auto index = static_cast<std::size_t>(tile);
    const int bad =
        tile_mismatches(frame, static_cast<Tile>(tile), kNames[index]);
    std::printf("%s: %s\n", kNames[index], (bad == 0) ? "ok" : "failed");
    failed += (bad == 0) ? 0 : 1;
  }
  return failed;
}

int run(engine::EnginePipeline &pipeline, engine::runtime::World &) noexcept {
  if (!engine::tests::settle_frames(pipeline, 2)) {
    return 10;
  }
  const r::RenderDevice *dev = r::render_device();
  if (!dev->caps.cookedPrograms) {
    std::printf("SKIPPED: %s links no cooked programs\n", dev->name);
    return 0;
  }
  Probe probe{};
  if (!create_probe(*dev, &probe)) {
    probe.destroy(*dev);
    return 11;
  }
  record_blends(*dev, probe);
  record_scissors(*dev, probe);
  record_culling(*dev, probe);
  if (dev->caps.stencil) {
    record_stencil(*dev, probe);
  }
  dev->bind_program(r::kInvalidDeviceProgram);
  CapturedFrame frame{};
  const bool readBack = read_back(&frame);
  probe.destroy(*dev);
  if (!readBack) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  if ((frame.width < static_cast<std::uint32_t>(kTileCount * kSide)) ||
      (frame.height < static_cast<std::uint32_t>(kSide))) {
    std::fprintf(stderr, "FAIL: a %ux%u readback cannot hold the tiles\n",
                 frame.width, frame.height);
    return 12;
  }
  const int failed = check_tiles(frame, dev->caps.stencil);
  std::printf("device state on %s: %d of %d tiles failed\n", dev->name, failed,
              static_cast<int>(kTileCount));
  return (failed == 0) ? 0 : 13;
}

} // namespace

/// Runs this executable or test program.
int main() {
  return engine::tests::run_gpu_scene_test("device_state_gpu_test", &run);
}
