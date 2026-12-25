// GPU check of the render device's compute contract on the real backend:
// two dispatches in one compute pass, then a draw that shows what they
// left, read back from the back buffer.
//
//   * A CPU-written storage buffer is created with one colour in every
//     element, then update_storage_buffer overwrites [128, 192) with
//     another.
//   * The first dispatch fills a 256-element GPU-written buffer: [0, 128)
//     from a pattern and a uniform it is given, the rest copied from the
//     CPU-written buffer, so [128, 192) shows the update and [192, 256)
//     the initial contents.
//   * The second dispatch copies the GPU-written buffer into a 16x16
//     storage image, so it reads what the first wrote: dispatches run in
//     order, and a write is visible to the next dispatch.
//   * A draw recorded inside the compute pass is dropped and counted;
//     binding a render target leaves the pass, and the image, sampled by
//     the engine's present program, lands on the back buffer.
//   * On a device that times passes, one that only dispatches has a time
//     under its own name, not under that of the pass before it.
//
// Every expected channel is a whole 8-bit level, so each texel must match
// to within the one level the readback rounds. The image's rows may reach
// the back buffer either way up depending on the backend's texture
// origin; which way is not under test, its contents are.
//
// The compute shaders are the tests' own (tests/gpu_shaders), cooked into
// this build tree. A device without compute, or without readback, is a
// stated skip.

#include "../cooked_test_stages.h"
#include "../gpu_scene_fixture.h"

#include "command_buffer_context.h"
#include "present_pass.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <vector>

namespace {

namespace r = engine::renderer;
using engine::tests::CapturedFrame;

constexpr std::uint32_t kSide = 16U;
constexpr std::uint32_t kElements = kSide * kSide;
constexpr std::uint32_t kFilled = 128U;     // the first dispatch's range
constexpr std::uint32_t kUpdatedEnd = 192U; // update_storage_buffer's end
constexpr float kFillBlue = 200.0F / 255.0F;
constexpr float kUpdate[4] = {64.0F / 255.0F, 128.0F / 255.0F,
                              192.0F / 255.0F, 1.0F};
constexpr float kInitial[4] = {32.0F / 255.0F, 96.0F / 255.0F,
                               160.0F / 255.0F, 1.0F};

/// Links one probe as the shader system links a program, with the
/// stage's spirv sibling as its uniform table where the profile needs one.
r::DeviceProgramHandle link_probe(const r::RenderDevice &dev,
                                  const char *output) {
  const engine::tests::CookedStage stage = engine::tests::load_cooked_stage(
      dev, ENGINE_TEST_COMPUTE_SHADER_DIR, output);
  if (!stage.ok) {
    return r::kInvalidDeviceProgram;
  }
  return dev.create_compute_program_binary(
      stage.binary.data(), static_cast<std::ptrdiff_t>(stage.binary.size()),
      stage.meta.empty() ? nullptr : stage.meta.data(),
      static_cast<std::ptrdiff_t>(stage.meta.size()));
}

/// The RGB levels element `index` should end up holding.
void expected_levels(std::uint32_t index, int *rgb) noexcept {
  if (index < kFilled) {
    rgb[0] = static_cast<int>((index % kSide) * 16U);
    rgb[1] = static_cast<int>((index / kSide) * 16U);
    rgb[2] = 200;
  } else if (index < kUpdatedEnd) {
    rgb[0] = 64;
    rgb[1] = 128;
    rgb[2] = 192;
  } else {
    rgb[0] = 32;
    rgb[1] = 96;
    rgb[2] = 160;
  }
}

/// Counts the texels of the image's top-left kSide square on `frame` that
/// differ from the expected contents by more than one level, reading image
/// row y from frame row y, or from frame row kSide - 1 - y when `flipped`.
int count_mismatches(const CapturedFrame &frame, bool flipped) noexcept {
  int mismatches = 0;
  for (std::uint32_t y = 0U; y < kSide; ++y) {
    const std::uint32_t row = flipped ? (kSide - 1U - y) : y;
    for (std::uint32_t x = 0U; x < kSide; ++x) {
      int rgb[3] = {};
      expected_levels(y * kSide + x, rgb);
      // CapturedFrame channels are blue, green, red.
      for (std::uint32_t c = 0U; c < 3U; ++c) {
        const int got = frame.channel(x, row, 2U - c);
        if (std::abs(got - rgb[c]) > 1) {
          ++mismatches;
          break;
        }
      }
    }
  }
  return mismatches;
}

/// The probe's device resources, destroyed together.
struct Probe final {
  r::DeviceProgramHandle fill{};
  r::DeviceProgramHandle copy{};
  r::DeviceStorageBufferHandle uploaded{};
  r::DeviceStorageBufferHandle computed{};
  r::DeviceTextureHandle image{};

  void destroy(const r::RenderDevice &dev) const noexcept {
    dev.destroy_program(fill);
    dev.destroy_program(copy);
    dev.destroy_storage_buffer(uploaded);
    dev.destroy_storage_buffer(computed);
    dev.destroy_texture(image);
  }
};

/// The present row's blit, which draws the image onto the back buffer;
/// none before the frame pass set is built.
r::PresentProgram present_blit() noexcept {
  const r::PresentProgram *present =
      r::engine_present_program(r::backend_state());
  return (present != nullptr) ? *present : r::PresentProgram{};
}

/// Records the two dispatches, and a draw inside their compute pass;
/// false when a uniform or a dispatch's resources were refused.
bool record_dispatches(const r::RenderDevice &dev, const Probe &probe,
                       std::uint64_t *dropsBeforeDraw) noexcept {
  const r::ShaderParam fillParam = dev.shader_param(probe.fill, "u_fill");
  if (!fillParam.valid()) {
    std::fprintf(stderr, "FAIL: the fill probe exposes no u_fill\n");
    return false;
  }
  std::vector<float> update((kUpdatedEnd - kFilled) * 4U);
  for (std::size_t i = 0U; i < update.size(); ++i) {
    update[i] = kUpdate[i % 4U];
  }
  dev.update_storage_buffer(probe.uploaded, kFilled, update.data(),
                            kUpdatedEnd - kFilled);

  dev.bind_program(probe.fill);
  const float fill[4] = {static_cast<float>(kFilled), kFillBlue, 0.0F, 0.0F};
  dev.set_param_vec4(fillParam, fill);
  dev.bind_storage_buffer(0U, probe.computed, r::StorageAccess::Write);
  dev.bind_storage_buffer(1U, probe.uploaded, r::StorageAccess::Read);
  dev.dispatch(kElements / 64U, 1U, 1U);

  dev.bind_program(probe.copy);
  dev.bind_storage_buffer(0U, probe.computed, r::StorageAccess::Read);
  dev.bind_storage_image(1U, probe.image, 0, r::StorageAccess::Write);
  dev.dispatch(kSide / 8U, kSide / 8U, 1U);

  // A draw in the compute pass is refused, not drawn into the pass.
  *dropsBeforeDraw = dev.debug_stats().droppedOperations;
  dev.bind_program(present_blit().program);
  dev.draw(r::backend_state().emptyGeometry, r::PrimitiveTopology::Triangles,
           0, 3);
  return true;
}

/// Leaves the compute pass, draws the image onto the back buffer's
/// top-left kSide square with the present program, and reads it back.
bool show_and_read_back(const r::RenderDevice &dev, const Probe &probe,
                        CapturedFrame *out) noexcept {
  const r::BackendState &backend = r::backend_state();
  const char *path = "compute_dispatch.tga";
  std::error_code ec{};
  std::filesystem::remove(path, ec);
  dev.bind_render_target(r::kBackBufferTarget);
  dev.set_viewport(0, 0, static_cast<std::int32_t>(kSide),
                   static_cast<std::int32_t>(kSide));
  dev.clear(r::ClearFlags::ColorDepth, 1.0F, 0.0F, 1.0F, 1.0F);
  dev.apply_render_state(r::RenderState{r::DepthTest::Disabled, true,
                                        r::BlendMode::Disabled,
                                        r::CullMode::None});
  const r::PresentProgram blit = present_blit();
  dev.bind_program(blit.program);
  dev.bind_texture_slot(0U, probe.image);
  if (blit.inputLoc.valid()) {
    dev.set_param_i32(blit.inputLoc, 0);
  }
  dev.draw(backend.emptyGeometry, r::PrimitiveTopology::Triangles, 0, 3);
  dev.bind_texture_slot(0U, r::kInvalidDeviceTexture);
  dev.bind_program(r::kInvalidDeviceProgram);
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

/// Whether a pass that only dispatches is timed under its own name, or the
/// device says that it times no passes. bgfx's Vulkan backend started a timer
/// only where something is drawn, which gave the dispatches' time to the pass
/// before.
bool times_dispatches(const r::RenderDevice &dev, const Probe &probe) noexcept {
  if ((dev.time_passes == nullptr) || (dev.gpu_times == nullptr)) {
    return true;
  }
  dev.time_passes(true);
  r::GpuTimes times{};
  times.state = r::GpuTimesState::Waiting;
  // Counted in presents: a device answers some frames after it drew one.
  for (int frame = 0;
       (frame < 60) && (times.state == r::GpuTimesState::Waiting); ++frame) {
    static_cast<void>(dev.label_passes({"probe", "clear"}));
    dev.bind_render_target(r::kBackBufferTarget);
    dev.clear(r::ClearFlags::ColorDepth, 0.0F, 0.0F, 0.0F, 1.0F);
    static_cast<void>(dev.label_passes({"probe", "dispatch"}));
    std::uint64_t ignored = 0U;
    static_cast<void>(record_dispatches(dev, probe, &ignored));
    r::present_render_device();
    times = dev.gpu_times();
  }
  bool timed = times.state == r::GpuTimesState::Unsupported;
  for (const r::GpuPassTime &time : times.passes) {
    timed = timed || (std::strcmp(time.label.pass, "dispatch") == 0);
  }
  dev.time_passes(false);
  if (!timed) {
    std::fprintf(stderr,
                 "FAIL: %s has no time for a pass that only dispatches\n",
                 dev.name);
  }
  return timed;
}

/// Creates the probe's programs, buffer and image; false (with the reason
/// printed) when any is refused.
bool create_probe(const r::RenderDevice &dev, Probe *probe) noexcept {
  probe->fill = link_probe(dev, "compute_fill.comp");
  probe->copy = link_probe(dev, "compute_to_image.comp");
  std::vector<float> initial(kElements * 4U);
  for (std::size_t i = 0U; i < initial.size(); ++i) {
    initial[i] = kInitial[i % 4U];
  }
  probe->uploaded = dev.create_storage_buffer(
      kElements, r::StorageBufferUse::CpuWritten, initial.data());
  probe->computed = dev.create_storage_buffer(
      kElements, r::StorageBufferUse::GpuWritten, nullptr);
  r::TextureDesc image{};
  image.format = r::TextureFormat::RGBA8;
  image.width = static_cast<std::int32_t>(kSide);
  image.height = static_cast<std::int32_t>(kSide);
  image.filter = r::TextureFilter::Nearest;
  image.storage = true;
  probe->image = dev.create_texture(image);
  if ((probe->fill == r::kInvalidDeviceProgram) ||
      (probe->copy == r::kInvalidDeviceProgram) ||
      (probe->uploaded == r::kInvalidDeviceStorageBuffer) ||
      (probe->computed == r::kInvalidDeviceStorageBuffer) ||
      (probe->image == r::kInvalidDeviceTexture)) {
    std::fprintf(stderr, "FAIL: the device refused a compute resource\n");
    return false;
  }
  return true;
}

int run(engine::EnginePipeline &pipeline, engine::runtime::World &) noexcept {
  if (!engine::tests::settle_frames(pipeline, 2)) {
    return 10;
  }
  const r::RenderDevice *dev = r::render_device();
  if (!dev->caps.compute) {
    std::printf("SKIPPED: %s reports no compute\n", dev->name);
    return 0;
  }
  Probe probe{};
  if (!create_probe(*dev, &probe)) {
    probe.destroy(*dev);
    return 11;
  }
  std::uint64_t dropsBeforeDraw = 0U;
  if (!record_dispatches(*dev, probe, &dropsBeforeDraw)) {
    probe.destroy(*dev);
    return 12;
  }
  const std::uint64_t dropsAfterDraw = dev->debug_stats().droppedOperations;
  CapturedFrame frame{};
  const bool readBack = show_and_read_back(*dev, probe, &frame);
  int result = times_dispatches(*dev, probe) ? 0 : 16;
  probe.destroy(*dev);
  if (dropsAfterDraw != dropsBeforeDraw + 1U) {
    std::fprintf(stderr,
                 "FAIL: a draw inside the compute pass was not refused "
                 "(%llu drops, expected one)\n",
                 static_cast<unsigned long long>(dropsAfterDraw -
                                                 dropsBeforeDraw));
    result = 13;
  }
  if (!readBack) {
    if (result == 0) {
      std::printf("SKIPPED: the device returned no back-buffer readback\n");
    }
    return result;
  }
  if ((frame.width < kSide) || (frame.height < kSide)) {
    std::fprintf(stderr, "FAIL: a %ux%u readback cannot hold the image\n",
                 frame.width, frame.height);
    return 14;
  }
  const int upright = count_mismatches(frame, false);
  const int flipped = count_mismatches(frame, true);
  if ((upright != 0) && (flipped != 0)) {
    std::fprintf(stderr,
                 "FAIL: %d of %u texels differ from what the dispatches and "
                 "the update wrote (%d read the other way up)\n",
                 upright, kElements, flipped);
    result = 15;
  }
  std::printf("compute dispatch on %s: %s\n", dev->name,
              (result == 0) ? "ok" : "failed");
  return result;
}

} // namespace

/// Runs this executable or test program.
int main() {
  return engine::tests::run_gpu_scene_test("compute_dispatch_gpu_test", &run);
}
