// GPU check of the render device's indirect instanced draws (#1260) on
// the real backend: a dispatch reads each instance of an Instances buffer
// and writes it a draw of its own, of one instance or none, and one
// draw_instances_indirect call draws them all with the buffer as their
// instance stream, read back from the back buffer.
//
// The geometry is one quad. Three instances place it at three heights of
// the same row, left to right, and their parameters halve its height. The
// tests' own compute probe (tests/gpu_shaders/instance_args.cs.sc) culls
// the instance whose translation lies where it is told:
//
//   * nowhere: all three quads show, each where its own model puts it and
//     half as tall, so the stream advances a whole instance per instance
//     and its fifth element reaches the program as the parameters;
//   * at the middle instance: the left and right show, so a draw takes
//     its instance from the first instance its arguments name;
//   * at the left one: the middle and right show.
//
// An update that splits an instance, and an instances buffer of another
// use, are dropped and counted. A device without indirect draws, or
// without readback, is a stated skip.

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
constexpr std::int32_t kWidth = 48;
constexpr std::int32_t kHeight = 16;

/// Instances in the set, and how far each is placed right of the one
/// before it, in normalized device coordinates.
constexpr std::uint32_t kInstances = 3U;
constexpr float kSpacing = 0.6F;

// clang-format off
/// One quad in normalized device coordinates, at the viewport's left.
constexpr std::array<float, 4 * 3> kVertices = {
    -0.9F, -0.5F, 0.0F,  -0.5F, -0.5F, 0.0F,
    -0.5F,  0.5F, 0.0F,  -0.9F,  0.5F, 0.0F};
constexpr std::array<std::uint32_t, 6> kIndices = {0U, 1U, 2U, 0U, 2U, 3U};
// clang-format on

/// The probe's device resources, destroyed together.
struct Probe final {
  r::DeviceProgramHandle compute{};
  r::DeviceProgramHandle draw{};
  r::ShaderParam cull{};
  r::ShaderParam color{};
  r::DeviceBufferHandle vertices{};
  r::DeviceBufferHandle indices{};
  r::DeviceGeometryHandle quad{};
  r::DeviceStorageBufferHandle instances{};
  r::DeviceStorageBufferHandle arguments{};

  void destroy(const r::RenderDevice &dev) const noexcept {
    dev.destroy_program(compute);
    dev.destroy_program(draw);
    dev.destroy_geometry(quad);
    dev.destroy_buffer(vertices);
    dev.destroy_buffer(indices);
    dev.destroy_storage_buffer(instances);
    dev.destroy_storage_buffer(arguments);
  }
};

std::ptrdiff_t size_of(const std::vector<char> &bytes) noexcept {
  return static_cast<std::ptrdiff_t>(bytes.size());
}

r::DeviceProgramHandle link_compute(const r::RenderDevice &dev) {
  const engine::tests::CookedStage stage = engine::tests::load_cooked_stage(
      dev, ENGINE_TEST_SHADER_DIR, "instance_args.comp");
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
      load_cooked_stage(dev, ENGINE_TEST_SHADER_DIR, "solid_instanced.vert");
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

/// The three instances: an identity model translated kSpacing further
/// right each, then parameters whose x halves the quad's height.
std::array<float, kInstances * r::kInstanceElements * 4U>
instance_elements() noexcept {
  std::array<float, kInstances * r::kInstanceElements * 4U> elements{};
  for (std::uint32_t i = 0U; i < kInstances; ++i) {
    float *at = elements.data() + (i * r::kInstanceElements * 4U);
    at[0] = 1.0F;  // column 0
    at[5] = 1.0F;  // column 1
    at[10] = 1.0F; // column 2
    at[12] = kSpacing * static_cast<float>(i);
    at[15] = 1.0F; // column 3: the translation
    at[16] = 0.5F; // the parameters
  }
  return elements;
}

r::DeviceGeometryHandle create_quad(const r::RenderDevice &dev,
                                    Probe *probe) noexcept {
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
  return dev.create_geometry(geometry);
}

/// Creates the programs, the quad, the instances and the arguments; false,
/// with the reason printed, when one is refused.
bool create_probe(const r::RenderDevice &dev, Probe *probe) {
  probe->compute = link_compute(dev);
  probe->draw = link_draw(dev);
  probe->cull = dev.shader_param(probe->compute, "u_cull");
  probe->color = dev.shader_param(probe->draw, "u_color");
  probe->quad = create_quad(dev, probe);
  const auto elements = instance_elements();
  probe->instances = dev.create_storage_buffer(
      kInstances * r::kInstanceElements, r::StorageBufferUse::Instances,
      elements.data());
  probe->arguments =
      dev.create_storage_buffer(kInstances * r::kIndirectDrawElements,
                                r::StorageBufferUse::IndirectArgs, nullptr);
  if ((probe->compute == r::kInvalidDeviceProgram) ||
      (probe->draw == r::kInvalidDeviceProgram) || !probe->cull.valid() ||
      !probe->color.valid() || (probe->quad == r::kInvalidDeviceGeometry) ||
      (probe->instances == r::kInvalidDeviceStorageBuffer) ||
      (probe->arguments == r::kInvalidDeviceStorageBuffer)) {
    std::fprintf(stderr, "FAIL: the device refused a probe resource\n");
    return false;
  }
  return true;
}

/// Records one frame: the dispatch culling the instance at `culledAt`,
/// then every instance's draw, in white over black.
void record_frame(const r::RenderDevice &dev, const Probe &probe,
                  float culledAt) noexcept {
  dev.bind_program(probe.compute);
  const float cull[4] = {culledAt, static_cast<float>(kInstances), 0.0F, 0.0F};
  dev.set_param_vec4(probe.cull, cull);
  dev.bind_storage_buffer(0U, probe.instances, r::StorageAccess::Read);
  dev.bind_storage_buffer(1U, probe.arguments, r::StorageAccess::Write);
  dev.dispatch(1U, 1U, 1U);

  dev.bind_render_target(r::kBackBufferTarget);
  dev.set_viewport(0, 0, kWidth, kHeight);
  dev.clear(r::ClearFlags::ColorDepth, 0.0F, 0.0F, 0.0F, 1.0F);
  dev.apply_render_state(r::RenderState{
      r::DepthTest::Disabled, true, r::BlendMode::Disabled, r::CullMode::None});
  dev.bind_program(probe.draw);
  const float white[4] = {1.0F, 1.0F, 1.0F, 1.0F};
  dev.set_param_vec4(probe.color, white);
  dev.draw_instances_indirect(probe.quad, probe.instances, probe.arguments, 0U,
                              kInstances);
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

/// Whether instance `i`'s quad is drawn where its model puts it, half as
/// tall: lit inside both its triangles at its middle rows, and dark in
/// the row the unhalved quad would still cover.
bool quad_drawn(const CapturedFrame &frame, std::uint32_t i) noexcept {
  const auto lit = [&frame](std::uint32_t x, std::uint32_t y) noexcept {
    // Any channel: the quads are white.
    return frame.channel(x, y, 1U) > 128;
  };
  // Column of the quad's left edge: 2.4 pixels in, then 14.4 per instance.
  const std::uint32_t left = 3U + (i * 14U) + ((i * 2U) / 5U);
  return lit(left + 7U, 9U) && lit(left + 2U, 7U) && !lit(left + 4U, 5U);
}

/// Whether each instance reads drawn as `drawn` says, printed as `name`.
bool shows(const CapturedFrame &frame, const char *name,
           const std::array<bool, kInstances> &drawn) noexcept {
  bool matches = true;
  std::printf("instances_indirect_gpu_test: %s:", name);
  for (std::uint32_t i = 0U; i < kInstances; ++i) {
    const bool seen = quad_drawn(frame, i);
    std::printf(" %s", seen ? "drawn" : "empty");
    matches = matches && (seen == drawn[i]);
  }
  std::printf("\n");
  return matches;
}

/// One frame's case: where the dispatch culls and what must show.
struct Case final {
  const char *name;
  float culledAt;
  std::array<bool, kInstances> drawn;
};

constexpr Case kCases[] = {
    {"none culled", 5.0F, {true, true, true}},
    {"middle culled", kSpacing, {true, false, true}},
    {"left culled", 0.0F, {false, true, true}},
};

int run_cases(const r::RenderDevice &dev, const Probe &probe) noexcept {
  int result = 0;
  int code = 20;
  for (const Case &row : kCases) {
    ++code;
    record_frame(dev, probe, row.culledAt);
    CapturedFrame frame{};
    if (!read_back("instances_indirect.tga", &frame)) {
      std::printf("SKIPPED: the device returned no back-buffer readback\n");
      return 0;
    }
    if (!shows(frame, row.name, row.drawn)) {
      std::fprintf(stderr, "FAIL: %s\n", row.name);
      result = code;
    }
  }
  return result;
}

/// The two refusals: an update that splits an instance, and arguments
/// passed as the instances. Each drops one operation.
int check_refusals(const r::RenderDevice &dev, const Probe &probe) noexcept {
  const std::uint64_t before = dev.debug_stats().droppedOperations;
  const float element[4] = {0.0F, 0.0F, 0.0F, 0.0F};
  dev.update_storage_buffer(probe.instances, 1U, element, 1U);
  dev.bind_render_target(r::kBackBufferTarget);
  dev.bind_program(probe.draw);
  dev.draw_instances_indirect(probe.quad, probe.arguments, probe.arguments, 0U,
                              1U);
  dev.bind_program(r::kInvalidDeviceProgram);
  const std::uint64_t dropped = dev.debug_stats().droppedOperations - before;
  if (dropped != 2U) {
    std::fprintf(stderr,
                 "FAIL: %llu of the two refused operations were dropped\n",
                 static_cast<unsigned long long>(dropped));
    return 12;
  }
  return 0;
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
  int result = check_refusals(*dev, probe);
  if (result == 0) {
    result = run_cases(*dev, probe);
  }
  probe.destroy(*dev);
  return result;
}

} // namespace

/// Runs this executable or test program.
int main() {
  return engine::tests::run_gpu_scene_test("instances_indirect_gpu_test", &run);
}
