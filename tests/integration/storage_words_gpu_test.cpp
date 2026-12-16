// GPU check of the render device's GpuWords storage buffers (#1260) on the
// real backend: a dispatch appends to a list with an atomic counter, a
// second turns the counter into one indirect draw's instance count, and
// that draw's vertex stage reads the list, read back from the back
// buffer.
//
// The tests' own probes (tests/gpu_shaders/words_*.sc) clear the counter,
// append every index in [0, 256) that is a multiple of a modulus, write
// the draw, and place one quad per listed index on the texel of a 16x16
// viewport the index names:
//
//   * with modulus 3, exactly the texels of multiples of 3 are lit, so
//     every append took its own slot, the counter holds their number, and
//     a draw read both the count and the list;
//   * on the next frame with modulus 5, exactly the multiples of 5: the
//     clear restarts the list rather than adding to it.
//
// The rows may reach the back buffer either way up depending on the
// backend; which way is not under test, the set of lit texels is.
//
// A device without compute or indirect draws, or without readback, is a
// stated skip.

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

constexpr std::uint32_t kSide = 16U;
constexpr std::uint32_t kInvocations = kSide * kSide;
/// The counter and a slot for every invocation, four words an element.
constexpr std::uint32_t kWordElements = (1U + kInvocations + 3U) / 4U;

// clang-format off
/// A quad inset in its unit cell, so it covers the cell's texel centre
/// and never its neighbours'.
constexpr std::array<float, 4 * 3> kVertices = {
    0.1F, 0.1F, 0.0F,  0.9F, 0.1F, 0.0F,
    0.9F, 0.9F, 0.0F,  0.1F, 0.9F, 0.0F};
constexpr std::array<std::uint32_t, 6> kIndices = {0U, 1U, 2U, 0U, 2U, 3U};
// clang-format on

/// The probe's device resources, destroyed together.
struct Probe final {
  r::DeviceProgramHandle clear{};
  r::DeviceProgramHandle append{};
  r::DeviceProgramHandle args{};
  r::DeviceProgramHandle draw{};
  r::ShaderParam modulus{};
  r::ShaderParam color{};
  r::DeviceBufferHandle vertices{};
  r::DeviceBufferHandle indices{};
  r::DeviceGeometryHandle quad{};
  r::DeviceStorageBufferHandle words{};
  r::DeviceStorageBufferHandle arguments{};

  void destroy(const r::RenderDevice &dev) const noexcept {
    for (const r::DeviceProgramHandle program : {clear, append, args, draw}) {
      dev.destroy_program(program);
    }
    dev.destroy_geometry(quad);
    dev.destroy_buffer(vertices);
    dev.destroy_buffer(indices);
    dev.destroy_storage_buffer(words);
    dev.destroy_storage_buffer(arguments);
  }
};

std::ptrdiff_t size_of(const std::vector<char> &bytes) noexcept {
  return static_cast<std::ptrdiff_t>(bytes.size());
}

r::DeviceProgramHandle link_compute(const r::RenderDevice &dev,
                                    const char *output) {
  const engine::tests::CookedStage stage =
      engine::tests::load_cooked_stage(dev, ENGINE_TEST_SHADER_DIR, output);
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
      load_cooked_stage(dev, ENGINE_TEST_SHADER_DIR, "words_view.vert");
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

r::DeviceGeometryHandle create_quad(const r::RenderDevice &dev, Probe *probe) {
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

/// Creates the programs, the quad and the buffers; false, with the reason
/// printed, when one is refused.
bool create_probe(const r::RenderDevice &dev, Probe *probe) {
  probe->clear = link_compute(dev, "words_clear.comp");
  probe->append = link_compute(dev, "words_append.comp");
  probe->args = link_compute(dev, "words_args.comp");
  probe->draw = link_draw(dev);
  probe->modulus = dev.shader_param(probe->append, "u_append");
  probe->color = dev.shader_param(probe->draw, "u_color");
  probe->quad = create_quad(dev, probe);
  probe->words = dev.create_storage_buffer(
      kWordElements, r::StorageBufferUse::GpuWords, nullptr);
  probe->arguments = dev.create_storage_buffer(
      r::kIndirectDrawElements, r::StorageBufferUse::IndirectArgs, nullptr);
  const bool linked = (probe->clear != r::kInvalidDeviceProgram) &&
                      (probe->append != r::kInvalidDeviceProgram) &&
                      (probe->args != r::kInvalidDeviceProgram) &&
                      (probe->draw != r::kInvalidDeviceProgram);
  if (!linked || !probe->modulus.valid() || !probe->color.valid() ||
      (probe->quad == r::kInvalidDeviceGeometry) ||
      (probe->words == r::kInvalidDeviceStorageBuffer) ||
      (probe->arguments == r::kInvalidDeviceStorageBuffer)) {
    std::fprintf(stderr, "FAIL: the device refused a probe resource\n");
    return false;
  }
  return true;
}

/// Records one frame: clear, append the multiples of `modulus`, write the
/// draw, then draw the list in white over black.
void record_frame(const r::RenderDevice &dev, const Probe &probe,
                  std::uint32_t modulus) noexcept {
  dev.bind_program(probe.clear);
  dev.bind_storage_buffer(0U, probe.words, r::StorageAccess::ReadWrite);
  dev.dispatch(1U, 1U, 1U);
  dev.bind_program(probe.append);
  const float append[4] = {static_cast<float>(modulus), 0.0F, 0.0F, 0.0F};
  dev.set_param_vec4(probe.modulus, append);
  dev.dispatch(kInvocations / 64U, 1U, 1U);
  dev.bind_program(probe.args);
  dev.bind_storage_buffer(0U, probe.words, r::StorageAccess::Read);
  dev.bind_storage_buffer(1U, probe.arguments, r::StorageAccess::Write);
  dev.dispatch(1U, 1U, 1U);

  dev.bind_render_target(r::kBackBufferTarget);
  dev.set_viewport(0, 0, static_cast<std::int32_t>(kSide),
                   static_cast<std::int32_t>(kSide));
  dev.clear(r::ClearFlags::ColorDepth, 0.0F, 0.0F, 0.0F, 1.0F);
  dev.apply_render_state(r::RenderState{
      r::DepthTest::Disabled, true, r::BlendMode::Disabled, r::CullMode::None});
  dev.bind_program(probe.draw);
  dev.bind_storage_buffer(0U, probe.words, r::StorageAccess::Read);
  const float white[4] = {1.0F, 1.0F, 1.0F, 1.0F};
  dev.set_param_vec4(probe.color, white);
  dev.draw_indexed_indirect(probe.quad, probe.arguments, 0U, 1U);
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

/// Texels of the viewport whose lit state is not "a multiple of
/// `modulus`", reading row y from frame row y, or from kSide - 1 - y when
/// `flipped`.
int count_mismatches(const CapturedFrame &frame, std::uint32_t modulus,
                     bool flipped) noexcept {
  int mismatches = 0;
  for (std::uint32_t y = 0U; y < kSide; ++y) {
    const std::uint32_t row = flipped ? (kSide - 1U - y) : y;
    for (std::uint32_t x = 0U; x < kSide; ++x) {
      const bool lit = frame.channel(x, row, 1U) > 128;
      const bool listed = ((y * kSide + x) % modulus) == 0U;
      mismatches += (lit != listed) ? 1 : 0;
    }
  }
  return mismatches;
}

/// Draws one frame of the multiples of `modulus` and checks it; 0 when it
/// matches, -1 without a readback, `code` otherwise.
int check_frame(const r::RenderDevice &dev, const Probe &probe,
                std::uint32_t modulus, int code) noexcept {
  record_frame(dev, probe, modulus);
  CapturedFrame frame{};
  if (!read_back("storage_words.tga", &frame)) {
    return -1;
  }
  if ((frame.width < kSide) || (frame.height < kSide)) {
    std::fprintf(stderr, "FAIL: a %ux%u readback cannot hold the viewport\n",
                 frame.width, frame.height);
    return code;
  }
  const int upright = count_mismatches(frame, modulus, false);
  const int flipped = count_mismatches(frame, modulus, true);
  std::printf("storage_words_gpu_test: multiples of %u, %d texels differ "
              "(%d read the other way up)\n",
              modulus, upright, flipped);
  if ((upright != 0) && (flipped != 0)) {
    std::fprintf(stderr, "FAIL: the list drawn is not the multiples of %u\n",
                 modulus);
    return code;
  }
  return 0;
}

int run(engine::EnginePipeline &pipeline, engine::runtime::World &) noexcept {
  if (!engine::tests::settle_frames(pipeline, 2)) {
    return 10;
  }
  const r::RenderDevice *dev = r::render_device();
  if (!dev->caps.compute || !dev->caps.drawIndirect) {
    std::printf("SKIPPED: %s reports no compute or no indirect draws\n",
                dev->name);
    return 0;
  }
  Probe probe{};
  if (!create_probe(*dev, &probe)) {
    probe.destroy(*dev);
    return 11;
  }
  int result = check_frame(*dev, probe, 3U, 21);
  if (result == 0) {
    result = check_frame(*dev, probe, 5U, 22);
  }
  probe.destroy(*dev);
  if (result < 0) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return 0;
  }
  return result;
}

} // namespace

/// Runs this executable or test program.
int main() {
  return engine::tests::run_gpu_scene_test("storage_words_gpu_test", &run);
}
