// GPU check of the render device's indirect draws (#1260) on the real
// backend: a dispatch writes two indexed draws' arguments into an
// IndirectArgs buffer, and one draw_indexed_indirect call draws both, read
// back from the back buffer.
//
// The geometry holds two quads, the left one's six indices first and the
// right one's after them. The tests' own compute probe
// (tests/gpu_shaders/indirect_args.cs.sc) gives draw 0 the left quad's
// run and draw 1 the right's, each with the instance count it is told:
//
//   * one instance for the left draw and none for the right: the left
//     quad shows and the right does not, so a draw a dispatch gave no
//     instances is culled;
//   * the other way round on the next frame: the right shows, so each
//     draw reads its own run from its arguments and the arguments are
//     rewritten each frame;
//   * the second draw alone (firstDraw 1, drawCount 1) with both visible:
//     only the right quad, so firstDraw selects among the arguments;
//   * a run past the buffer's end is dropped and counted.
//
// Each quad is read inside both its triangles, so a draw that read only
// part of its indices, as one would whose first index did not count from
// the geometry's own index buffer, shows.
//
// A device without indirect draws, or without readback, is a stated skip.

#include "../cooked_test_stages.h"
#include "../gpu_scene_fixture.h"

#include "command_buffer_context.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <vector>

namespace {

namespace r = engine::renderer;
using engine::tests::CapturedFrame;

/// The viewport the quads are drawn into, at the back buffer's top left.
constexpr std::int32_t kWidth = 32;
constexpr std::int32_t kHeight = 16;

// clang-format off
/// Two quads in normalized device coordinates, left then right.
constexpr std::array<float, 8 * 3> kVertices = {
    -0.9F, -0.5F, 0.0F,  -0.1F, -0.5F, 0.0F,
    -0.1F,  0.5F, 0.0F,  -0.9F,  0.5F, 0.0F,
     0.1F, -0.5F, 0.0F,   0.9F, -0.5F, 0.0F,
     0.9F,  0.5F, 0.0F,   0.1F,  0.5F, 0.0F};
constexpr std::array<std::uint32_t, 12> kIndices = {
    0U, 1U, 2U, 0U, 2U, 3U,  4U, 5U, 6U, 4U, 6U, 7U};
// clang-format on

/// The probe's device resources, destroyed together.
struct Probe final {
  r::DeviceProgramHandle compute{};
  r::DeviceProgramHandle draw{};
  r::ShaderParam visible{};
  r::ShaderParam color{};
  r::DeviceBufferHandle vertices{};
  r::DeviceBufferHandle indices{};
  r::DeviceGeometryHandle quads{};
  r::DeviceStorageBufferHandle arguments{};

  void destroy(const r::RenderDevice &dev) const noexcept {
    dev.destroy_program(compute);
    dev.destroy_program(draw);
    dev.destroy_geometry(quads);
    dev.destroy_buffer(vertices);
    dev.destroy_buffer(indices);
    dev.destroy_storage_buffer(arguments);
  }
};

std::ptrdiff_t size_of(const std::vector<char> &bytes) noexcept {
  return static_cast<std::ptrdiff_t>(bytes.size());
}

r::DeviceProgramHandle link_compute(const r::RenderDevice &dev) {
  const engine::tests::CookedStage stage = engine::tests::load_cooked_stage(
      dev, ENGINE_TEST_SHADER_DIR, "indirect_args.comp");
  if (!stage.ok) {
    return r::kInvalidDeviceProgram;
  }
  return dev.create_compute_program_binary(
      stage.binary.data(), size_of(stage.binary),
      stage.meta.empty() ? nullptr : stage.meta.data(), size_of(stage.meta));
}

r::DeviceProgramHandle link_draw(const r::RenderDevice &dev) {
  using engine::tests::load_cooked_stage;
  const auto vs =
      load_cooked_stage(dev, ENGINE_TEST_SHADER_DIR, "solid_color.vert");
  const auto fs =
      load_cooked_stage(dev, ENGINE_TEST_SHADER_DIR, "solid_color.frag");
  if (!vs.ok || !fs.ok) {
    return r::kInvalidDeviceProgram;
  }
  if (vs.meta.empty() || (dev.create_program_binary_introspected == nullptr)) {
    return dev.create_program_binary(vs.binary.data(), size_of(vs.binary),
                                     fs.binary.data(), size_of(fs.binary));
  }
  return dev.create_program_binary_introspected(
      vs.binary.data(), size_of(vs.binary), fs.binary.data(),
      size_of(fs.binary), vs.meta.data(), size_of(vs.meta), fs.meta.data(),
      size_of(fs.meta));
}

/// Creates the programs, the quads and the arguments buffer; false, with
/// the reason printed, when one is refused.
bool create_probe(const r::RenderDevice &dev, Probe *probe) {
  probe->compute = link_compute(dev);
  probe->draw = link_draw(dev);
  probe->visible = dev.shader_param(probe->compute, "u_visible");
  probe->color = dev.shader_param(probe->draw, "u_color");
  r::BufferDesc vertices{};
  vertices.sizeBytes = static_cast<std::ptrdiff_t>(sizeof(kVertices));
  vertices.data = kVertices.data();
  probe->vertices = dev.create_buffer(vertices);
  r::BufferDesc indices{};
  indices.usage = r::BufferUsage::Index;
  indices.sizeBytes = static_cast<std::ptrdiff_t>(sizeof(kIndices));
  indices.data = kIndices.data();
  probe->indices = dev.create_buffer(indices);
  r::GeometryDesc geometry{};
  geometry.vertexBuffer = probe->vertices;
  geometry.indexBuffer = probe->indices;
  geometry.layout.strideBytes = 3 * static_cast<std::int32_t>(sizeof(float));
  geometry.layout.attributeCount = 1U;
  geometry.layout.attributes[0] = {r::VertexSemantic::Position, 3, 0};
  probe->quads = dev.create_geometry(geometry);
  probe->arguments =
      dev.create_storage_buffer(2U * r::kIndirectDrawElements,
                                r::StorageBufferUse::IndirectArgs, nullptr);
  if ((probe->compute == r::kInvalidDeviceProgram) ||
      (probe->draw == r::kInvalidDeviceProgram) || !probe->visible.valid() ||
      !probe->color.valid() || (probe->quads == r::kInvalidDeviceGeometry) ||
      (probe->arguments == r::kInvalidDeviceStorageBuffer)) {
    std::fprintf(stderr, "FAIL: the device refused a probe resource\n");
    return false;
  }
  return true;
}

/// Records one frame: the dispatch writing `left` and `right` instances
/// into the two draws, then draws [firstDraw, firstDraw + drawCount) of
/// them in white over black.
void record_frame(const r::RenderDevice &dev, const Probe &probe, float left,
                  float right, std::uint32_t firstDraw,
                  std::uint32_t drawCount) noexcept {
  dev.bind_program(probe.compute);
  const float visible[4] = {left, right, 0.0F, 0.0F};
  dev.set_param_vec4(probe.visible, visible);
  dev.bind_storage_buffer(0U, probe.arguments, r::StorageAccess::Write);
  dev.dispatch(1U, 1U, 1U);

  dev.bind_render_target(r::kBackBufferTarget);
  dev.set_viewport(0, 0, kWidth, kHeight);
  dev.clear(r::ClearFlags::ColorDepth, 0.0F, 0.0F, 0.0F, 1.0F);
  dev.apply_render_state(r::RenderState{
      r::DepthTest::Disabled, true, r::BlendMode::Disabled, r::CullMode::None});
  dev.bind_program(probe.draw);
  const float white[4] = {1.0F, 1.0F, 1.0F, 1.0F};
  dev.set_param_vec4(probe.color, white);
  dev.draw_indexed_indirect(probe.quads, probe.arguments, firstDraw, drawCount);
  dev.bind_program(r::kInvalidDeviceProgram);
}

/// Presents frames until the screenshot requested this frame arrives.
bool read_back(const char *path, CapturedFrame *out) noexcept {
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

/// Whether all of the quad whose left edge is `left` pixels in is lit:
/// a point inside each of its two triangles, so a draw that reads only
/// part of its run of indices shows.
bool quad_lit(const CapturedFrame &frame, std::uint32_t left) noexcept {
  const auto lit = [&frame](std::uint32_t x, std::uint32_t y) noexcept {
    // Any channel: the quads are white.
    return frame.channel(x, y, 1U) > 128;
  };
  return lit(left + 9U, 10U) && lit(left + 3U, 6U);
}

/// Whether the left and the right quad read lit as given, printed as
/// `name`.
bool shows(const CapturedFrame &frame, const char *name, bool left,
           bool right) noexcept {
  const bool leftLit = quad_lit(frame, 2U);
  const bool rightLit = quad_lit(frame, 18U);
  std::printf("draw_indirect_gpu_test: %s: left %s, right %s\n", name,
              leftLit ? "drawn" : "empty", rightLit ? "drawn" : "empty");
  return (leftLit == left) && (rightLit == right);
}

/// One frame's case: what the dispatch writes, which draws are drawn and
/// what the readback must show.
struct Case final {
  const char *name;
  float left;
  float right;
  std::uint32_t firstDraw;
  std::uint32_t drawCount;
  bool showsLeft;
  bool showsRight;
};

constexpr Case kCases[] = {
    {"left only", 1.0F, 0.0F, 0U, 2U, true, false},
    {"right only", 0.0F, 1.0F, 0U, 2U, false, true},
    {"second draw alone", 1.0F, 1.0F, 1U, 1U, false, true},
};

int run_cases(const r::RenderDevice &dev, const Probe &probe) noexcept {
  int result = 0;
  int code = 20;
  for (const Case &row : kCases) {
    ++code;
    record_frame(dev, probe, row.left, row.right, row.firstDraw, row.drawCount);
    CapturedFrame frame{};
    if (!read_back("draw_indirect.tga", &frame)) {
      std::printf("SKIPPED: the device returned no back-buffer readback\n");
      return 0;
    }
    if (!shows(frame, row.name, row.showsLeft, row.showsRight)) {
      std::fprintf(stderr, "FAIL: %s\n", row.name);
      result = code;
    }
  }
  return result;
}

int run(engine::EnginePipeline &pipeline, engine::runtime::World &) noexcept {
  if (!engine::tests::settle_frames(pipeline, 2)) {
    return 10;
  }
  const r::RenderDevice *dev = r::render_device();
  if (!dev->caps.drawIndirect) {
    std::printf("SKIPPED: %s reports no indirect draws\n", dev->name);
    return 0;
  }
  Probe probe{};
  if (!create_probe(*dev, &probe)) {
    probe.destroy(*dev);
    return 11;
  }
  const std::uint64_t dropsBefore = dev->debug_stats().droppedOperations;
  dev->bind_render_target(r::kBackBufferTarget);
  dev->bind_program(probe.draw);
  dev->draw_indexed_indirect(probe.quads, probe.arguments, 1U, 2U);
  dev->bind_program(r::kInvalidDeviceProgram);
  const std::uint64_t dropsAfter = dev->debug_stats().droppedOperations;
  int result = run_cases(*dev, probe);
  probe.destroy(*dev);
  if (dropsAfter != dropsBefore + 1U) {
    std::fprintf(stderr, "FAIL: draws past the arguments' end were not "
                         "dropped\n");
    result = 12;
  }
  return result;
}

} // namespace

/// Runs this executable or test program.
int main() {
  return engine::tests::run_gpu_scene_test("draw_indirect_gpu_test", &run);
}
