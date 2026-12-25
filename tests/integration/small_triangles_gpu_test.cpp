// GPU check that a dispatch can rasterize small triangles with no more than
// 32-bit atomics (#1395's software rasterizer), on the real backend. Doing it
// in one run takes a 64-bit atomic, a depth and its triangle written at once,
// which bgfx has none of; the probe (tests/gpu_shaders/raster_*.sc) runs twice
// instead, for the depths and then for the triangles that have them.
//
// Read back from the back buffer and held against the same integer arithmetic
// on the CPU:
//
//   * a surface of 14,112 triangles of about 4 pixels that share their edges:
//     every pixel has exactly the triangle the reference gives it, so there is
//     no crack and no pixel drawn by both sides of an edge;
//   * the same surface drawn by the hardware: the same picture, but for a
//     pixel whose centre an edge passes within 1/16 of a pixel, which some
//     APIs leave to the device. Where it prints that none differs, a mesh may
//     have some parts drawn one way and some the other;
//   * a pile of 16,384 overlapping triangles, each at a slope: every pixel any
//     of them covers has one, it covers the pixel, and none there is nearer;
//   * the pile again: the same picture, whatever order the threads came in.
//
// Then it prints what the device says either way of drawing the surface takes,
// which nothing asserts. A device without compute, or without readback, is a
// stated skip.

#include "../cooked_test_stages.h"
#include "../gpu_scene_fixture.h"

#include "command_buffer_context.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <utility>
#include <vector>

namespace {

namespace r = engine::renderer;
using engine::tests::CapturedFrame;

// raster_scene.sh's scenes.
constexpr std::int32_t kSide = 256;
constexpr std::uint32_t kPixels = 256U * 256U;
constexpr std::uint32_t kCells = 84U;
constexpr std::uint32_t kSurfaceTriangles = kCells * kCells * 2U;
constexpr std::uint32_t kPileTriangles = 16384U;
constexpr std::uint32_t kInvocationsPerGroup = 64U;
/// How often a timed frame draws the surface: 225,792 triangles.
constexpr std::uint32_t kTimedCopies = 16U;

/// Two depths the shader and the reference work out for one place may differ
/// by this: the dot product, the division and the conversions of the three
/// shares round at most eight times, by half of 2^-23 of a value below 1.
constexpr double kDepthTolerance = 8.0 * 0.5 / 8388608.0;

/// How close to a pixel's centre an edge may pass, in 1/256 of a pixel, for a
/// device to have the centre on its other side: Vulkan lets one place corners
/// on a grid of 1/16 of a pixel, which moves an edge by less than that.
constexpr double kDeviceGrid = 16.0;

/// A corner of a triangle: its place in 1/256 of a pixel, y down, and its
/// depth in 1/65536, more being nearer.
struct Corner final {
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::int32_t depth = 0;
};
using Triangle = std::array<Corner, 3>;

/// Twice the signed area of a, b, p, as raster_edge.
std::int32_t edge(const Corner &a, const Corner &b, const Corner &p) noexcept {
  return ((b.x - a.x) * (p.y - a.y)) - ((b.y - a.y) * (p.x - a.x));
}

/// raster_hash.
std::uint32_t hash(std::uint32_t value) noexcept {
  const std::uint32_t state = (value * 747796405U) + 2891336453U;
  const std::uint32_t word =
      ((state >> ((state >> 28U) + 4U)) ^ state) * 277803737U;
  return (word >> 22U) ^ word;
}

/// surface_vertex, at the surface's one depth.
Corner surface_vertex(std::uint32_t column, std::uint32_t row) noexcept {
  const std::uint32_t random = hash((row * (kCells + 1U)) + column);
  Corner at{static_cast<std::int32_t>(column * 768U) + 640,
            static_cast<std::int32_t>(row * 768U) + 640, 32768};
  if ((random & 3U) != 0U) {
    at.x += static_cast<std::int32_t>((random >> 2U) % 353U) - 176;
    at.y += static_cast<std::int32_t>((random >> 12U) % 353U) - 176;
  }
  return at;
}

/// surface_corner's three.
Triangle surface_triangle(std::uint32_t index) noexcept {
  const std::uint32_t column = (index >> 1U) % kCells;
  const std::uint32_t row = (index >> 1U) / kCells;
  if ((index & 1U) == 0U) {
    return {surface_vertex(column, row), surface_vertex(column + 1U, row),
            surface_vertex(column, row + 1U)};
  }
  return {surface_vertex(column + 1U, row + 1U),
          surface_vertex(column, row + 1U), surface_vertex(column + 1U, row)};
}

/// pile_corner's three.
Triangle pile_triangle(std::uint32_t index) noexcept {
  const std::uint32_t box = ((index >> 1U) & 31U) +
                            (((index >> 7U) & 31U) * 32U) +
                            ((index >> 13U) * 1024U);
  const std::uint32_t place = hash(box * 4U);
  Triangle corners{};
  for (std::uint32_t i = 0U; i < 3U; ++i) {
    const std::uint32_t shape = hash((index * 4U) + i + 1U);
    corners[i].x = static_cast<std::int32_t>(((place & 65535U) % 62464U) +
                                             ((shape & 1023U) * 3U));
    corners[i].y = static_cast<std::int32_t>(((place >> 16U) % 62464U) +
                                             (((shape >> 10U) & 1023U) * 3U));
    corners[i].depth = static_cast<std::int32_t>(((shape >> 20U) * 16U) + 1U);
  }
  if (edge(corners[0], corners[1], corners[2]) < 0) {
    std::swap(corners[1], corners[2]);
  }
  return corners;
}

/// Whether a triangle has a pixel, which for a centre on one of its edges the
/// top-left rule says, and whether an edge of it passes within kDeviceGrid.
struct Coverage final {
  bool inside = false;
  bool nearEdge = false;
  double depth = 0.0;
};

Coverage cover(const Triangle &t, std::int32_t x, std::int32_t y) noexcept {
  const std::int32_t area = edge(t[0], t[1], t[2]);
  if (area <= 0) {
    return {};
  }
  const Corner centre{(x * 256) + 128, (y * 256) + 128, 0};
  Coverage result{true, false, 0.0};
  for (std::size_t i = 0U; i < 3U; ++i) {
    const Corner &a = t[(i + 1U) % 3U];
    const Corner &b = t[(i + 2U) % 3U];
    const std::int32_t share = edge(a, b, centre);
    const double inward = share / std::hypot(b.x - a.x, b.y - a.y);
    if (inward < -kDeviceGrid) {
      return {};
    }
    result.nearEdge = result.nearEdge || (inward < kDeviceGrid);
    const bool topOrLeft = (b.y < a.y) || ((b.y == a.y) && (b.x > a.x));
    result.inside =
        result.inside && ((share > 0) || ((share == 0) && topOrLeft));
    result.depth += static_cast<double>(share) * t[i].depth;
  }
  result.depth /= static_cast<double>(area) * 65536.0;
  return result;
}

/// The pixels a triangle's box reaches, first to last.
struct Box final {
  std::int32_t firstX = 0;
  std::int32_t firstY = 0;
  std::int32_t lastX = 0;
  std::int32_t lastY = 0;
};

Box box_of(const Triangle &t) noexcept {
  const auto [lowX, highX] = std::minmax({t[0].x, t[1].x, t[2].x});
  const auto [lowY, highY] = std::minmax({t[0].y, t[1].y, t[2].y});
  return {std::max(lowX / 256 - 1, 0), std::max(lowY / 256 - 1, 0),
          std::min(highX / 256 + 1, kSide - 1),
          std::min(highY / 256 + 1, kSide - 1)};
}

/// What the reference says of each pixel.
struct Reference final {
  /// One more than the triangle that has the pixel, and the greatest depth.
  std::vector<std::uint32_t> triangle = std::vector<std::uint32_t>(kPixels);
  std::vector<double> depth = std::vector<double>(kPixels);
  /// How many triangles have the pixel, and whether an edge passes within
  /// kDeviceGrid of its centre.
  std::vector<std::uint32_t> count = std::vector<std::uint32_t>(kPixels);
  std::vector<bool> nearEdge = std::vector<bool>(kPixels);
};

Reference rasterize(Triangle (*make)(std::uint32_t) noexcept,
                    std::uint32_t triangles) {
  Reference result{};
  for (std::uint32_t index = 0U; index < triangles; ++index) {
    const Triangle t = make(index);
    const Box box = box_of(t);
    for (std::int32_t y = box.firstY; y <= box.lastY; ++y) {
      for (std::int32_t x = box.firstX; x <= box.lastX; ++x) {
        const Coverage coverage = cover(t, x, y);
        const auto at = static_cast<std::size_t>((y * kSide) + x);
        result.nearEdge[at] = result.nearEdge[at] || coverage.nearEdge;
        if (!coverage.inside) {
          continue;
        }
        ++result.count[at];
        if (coverage.depth >= result.depth[at]) {
          result.depth[at] = coverage.depth;
          result.triangle[at] = index + 1U;
        }
      }
    }
  }
  return result;
}

/// The probe's device resources, destroyed together.
struct Probe final {
  r::DeviceProgramHandle clear{};
  r::DeviceProgramHandle raster{};
  r::DeviceProgramHandle view{};
  r::DeviceProgramHandle hardware{};
  r::ShaderParam setup{};
  r::DeviceBufferHandle screenVertices{};
  r::DeviceGeometryHandle screen{};
  r::DeviceBufferHandle surfaceVertices{};
  r::DeviceGeometryHandle surface{};
  r::DeviceStorageBufferHandle pixels{};

  void destroy(const r::RenderDevice &dev) const noexcept {
    for (const r::DeviceProgramHandle program :
         {clear, raster, view, hardware}) {
      dev.destroy_program(program);
    }
    dev.destroy_geometry(screen);
    dev.destroy_geometry(surface);
    dev.destroy_buffer(screenVertices);
    dev.destroy_buffer(surfaceVertices);
    dev.destroy_storage_buffer(pixels);
  }
};

r::DeviceProgramHandle link_compute(const r::RenderDevice &dev,
                                    const char *output) {
  const engine::tests::CookedStage stage =
      engine::tests::load_cooked_stage(dev, ENGINE_TEST_SHADER_DIR, output);
  return stage.ok ? dev.create_compute_program_binary(
                        stage.binary.data(), std::ssize(stage.binary),
                        stage.meta.empty() ? nullptr : stage.meta.data(),
                        std::ssize(stage.meta))
                  : r::kInvalidDeviceProgram;
}

r::DeviceProgramHandle link_draw(const r::RenderDevice &dev, const char *vertex,
                                 const char *fragment) {
  using engine::tests::load_cooked_stage;
  const auto vs = load_cooked_stage(dev, ENGINE_TEST_SHADER_DIR, vertex);
  const auto fs = load_cooked_stage(dev, ENGINE_TEST_SHADER_DIR, fragment);
  if (!vs.ok || !fs.ok) {
    return r::kInvalidDeviceProgram;
  }
  if (vs.meta.empty() || (dev.create_program_binary_introspected == nullptr)) {
    return dev.create_program_binary(vs.binary.data(), std::ssize(vs.binary),
                                     fs.binary.data(), std::ssize(fs.binary));
  }
  return dev.create_program_binary_introspected(
      vs.binary.data(), std::ssize(vs.binary), fs.binary.data(),
      std::ssize(fs.binary), vs.meta.data(), std::ssize(vs.meta),
      fs.meta.data(), std::ssize(fs.meta));
}

/// Triangles of three floats a vertex, drawn without an index buffer.
r::DeviceGeometryHandle create_geometry(const r::RenderDevice &dev,
                                        const std::vector<float> &vertices,
                                        r::DeviceBufferHandle *buffer) {
  r::BufferDesc desc{};
  desc.sizeBytes =
      std::ssize(vertices) * static_cast<std::ptrdiff_t>(sizeof(float));
  desc.data = vertices.data();
  *buffer = dev.create_buffer(desc);
  r::GeometryDesc geometry{};
  geometry.vertexBuffer = *buffer;
  geometry.layout.strideBytes = 3 * static_cast<std::int32_t>(sizeof(float));
  geometry.layout.attributeCount = 1U;
  geometry.layout.attributes[0] = {r::VertexSemantic::Position, 3, 0};
  return dev.create_geometry(geometry);
}

/// The surface's corners by name: the triangle and which of its three.
std::vector<float> surface_corner_names() {
  std::vector<float> vertices;
  vertices.reserve(static_cast<std::size_t>(kSurfaceTriangles) * 9U);
  for (std::uint32_t index = 0U; index < kSurfaceTriangles; ++index) {
    for (std::uint32_t corner = 0U; corner < 3U; ++corner) {
      vertices.push_back(static_cast<float>(index));
      vertices.push_back(static_cast<float>(corner));
      vertices.push_back(0.0F);
    }
  }
  return vertices;
}

/// Creates the programs, the geometry and the picture's buffer; false, with
/// the reason printed, when one is refused.
bool create_probe(const r::RenderDevice &dev, Probe *probe) {
  probe->clear = link_compute(dev, "raster_clear.comp");
  probe->raster = link_compute(dev, "raster_triangles.comp");
  probe->view = link_draw(dev, "solid_color.vert", "raster_view.frag");
  probe->hardware =
      link_draw(dev, "raster_hardware.vert", "raster_hardware.frag");
  probe->setup = dev.shader_param(probe->raster, "u_raster");
  // One triangle over the whole viewport.
  probe->screen = create_geometry(
      dev, {-1.0F, -1.0F, 0.0F, 3.0F, -1.0F, 0.0F, -1.0F, 3.0F, 0.0F},
      &probe->screenVertices);
  probe->surface =
      create_geometry(dev, surface_corner_names(), &probe->surfaceVertices);
  probe->pixels = dev.create_storage_buffer(
      kPixels * 2U / 4U, r::StorageBufferUse::GpuWords, nullptr);
  const bool linked = (probe->clear != r::kInvalidDeviceProgram) &&
                      (probe->raster != r::kInvalidDeviceProgram) &&
                      (probe->view != r::kInvalidDeviceProgram) &&
                      (probe->hardware != r::kInvalidDeviceProgram);
  if (!linked || !probe->setup.valid() ||
      (probe->screen == r::kInvalidDeviceGeometry) ||
      (probe->surface == r::kInvalidDeviceGeometry) ||
      (probe->pixels == r::kInvalidDeviceStorageBuffer)) {
    std::fprintf(stderr, "FAIL: the device refused a probe resource\n");
    return false;
  }
  return true;
}

/// Opens a black frame the pictures are drawn into, one texel to a pixel.
void begin_picture(const r::RenderDevice &dev) noexcept {
  dev.bind_render_target(r::kBackBufferTarget);
  dev.set_viewport(0, 0, kSide, kSide);
  dev.clear(r::ClearFlags::ColorDepth, 0.0F, 0.0F, 0.0F, 1.0F);
  dev.apply_render_state(r::RenderState{
      r::DepthTest::Disabled, true, r::BlendMode::Disabled, r::CullMode::None});
}

/// Rasterizes scene `scene` of `triangles` with the dispatches, `copies` times
/// over, then draws the picture they left.
void record_compute(const r::RenderDevice &dev, const Probe &probe, float scene,
                    std::uint32_t triangles,
                    std::uint32_t copies = 1U) noexcept {
  dev.bind_program(probe.clear);
  dev.bind_storage_buffer(0U, probe.pixels, r::StorageAccess::ReadWrite);
  dev.dispatch(kPixels * 2U / kInvocationsPerGroup, 1U, 1U);
  dev.bind_program(probe.raster);
  const std::uint32_t threads = triangles * copies;
  for (const float run : {0.0F, 1.0F}) {
    const float setup[4] = {scene, run, static_cast<float>(triangles),
                            static_cast<float>(threads)};
    dev.set_param_vec4(probe.setup, setup);
    dev.dispatch((threads + kInvocationsPerGroup - 1U) / kInvocationsPerGroup,
                 1U, 1U);
  }
  begin_picture(dev);
  dev.bind_program(probe.view);
  dev.bind_storage_buffer(0U, probe.pixels, r::StorageAccess::Read);
  dev.draw(probe.screen, r::PrimitiveTopology::Triangles, 0, 3);
  dev.bind_program(r::kInvalidDeviceProgram);
}

/// Draws the surface with the hardware's rasterizer, `copies` times over.
void record_hardware(const r::RenderDevice &dev, const Probe &probe,
                     std::uint32_t copies = 1U) noexcept {
  begin_picture(dev);
  dev.bind_program(probe.hardware);
  for (std::uint32_t copy = 0U; copy < copies; ++copy) {
    dev.draw(probe.surface, r::PrimitiveTopology::Triangles, 0,
             static_cast<std::int32_t>(kSurfaceTriangles * 3U));
  }
  dev.bind_program(r::kInvalidDeviceProgram);
}

/// Presents until the frame recorded now has been read back, and says which
/// triangle each pixel shows; empty when the device gives no readback.
std::vector<std::uint32_t> read_picture() {
  const char *const path = "small_triangles.tga";
  std::error_code ec{};
  std::filesystem::remove(path, ec);
  if (!r::render_device_bgfx_request_screenshot(path)) {
    return {};
  }
  // Counted in presents, never in time: the pixels arrive a frame or two
  // after the one they were requested on.
  CapturedFrame frame{};
  bool read = false;
  for (int present = 0; (present < 16) && !read; ++present) {
    r::present_render_device();
    read = std::filesystem::exists(path, ec) &&
           engine::tests::load_captured_tga(path, &frame);
  }
  if (!read || (frame.width < static_cast<std::uint32_t>(kSide)) ||
      (frame.height < static_cast<std::uint32_t>(kSide))) {
    return {};
  }
  std::vector<std::uint32_t> picture(kPixels);
  for (std::uint32_t at = 0U; at < kPixels; ++at) {
    const std::uint32_t x = at % static_cast<std::uint32_t>(kSide);
    const std::uint32_t y = at / static_cast<std::uint32_t>(kSide);
    picture[at] = static_cast<std::uint32_t>(frame.channel(x, y, 2U)) +
                  (static_cast<std::uint32_t>(frame.channel(x, y, 1U)) * 256U);
  }
  return picture;
}

/// Pixels of `picture` that show another triangle than `reference`, all of
/// them and those whose centre no edge passes within kDeviceGrid.
struct Differences final {
  int all = 0;
  int offEdges = 0;
};

Differences compare(const std::vector<std::uint32_t> &picture,
                    const Reference &reference) noexcept {
  Differences found{};
  for (std::size_t at = 0U; at < kPixels; ++at) {
    if (picture[at] != reference.triangle[at]) {
      ++found.all;
      found.offEdges += reference.nearEdge[at] ? 0 : 1;
    }
  }
  return found;
}

/// The surface's own promise: no pixel is drawn twice, and none within its
/// outline is left out.
bool surface_is_whole(const Reference &surface) noexcept {
  for (std::int32_t y = 0; y < kSide; ++y) {
    for (std::int32_t x = 0; x < kSide; ++x) {
      const std::uint32_t count =
          surface.count[static_cast<std::size_t>((y * kSide) + x)];
      const bool within =
          (x >= 4) && (y >= 4) && (x < kSide - 4) && (y < kSide - 4);
      if ((count > 1U) || (within && (count != 1U))) {
        return false;
      }
    }
  }
  return true;
}

/// Pixels of the pile's `picture` that are wrong: covered and empty or the
/// other way round, given to a triangle that does not cover them, or to one
/// behind another.
int count_wrong(const std::vector<std::uint32_t> &picture,
                const Reference &pile) noexcept {
  int wrong = 0;
  for (std::size_t at = 0U; at < kPixels; ++at) {
    const bool covered = pile.count[at] != 0U;
    if ((picture[at] == 0U) || !covered) {
      wrong += (covered || (picture[at] != 0U)) ? 1 : 0;
      continue;
    }
    if (picture[at] > kPileTriangles) {
      ++wrong;
      continue;
    }
    const Coverage shown = cover(pile_triangle(picture[at] - 1U),
                                 static_cast<std::int32_t>(at) % kSide,
                                 static_cast<std::int32_t>(at) / kSide);
    const bool nearest =
        shown.inside && (shown.depth >= pile.depth[at] - kDepthTolerance);
    wrong += nearest ? 0 : 1;
  }
  return wrong;
}

int check_surface(const r::RenderDevice &dev, const Probe &probe) {
  const Reference reference = rasterize(&surface_triangle, kSurfaceTriangles);
  if (!surface_is_whole(reference)) {
    std::fprintf(stderr, "FAIL: the reference surface has a crack or draws a "
                         "pixel twice\n");
    return 21;
  }
  record_compute(dev, probe, 0.0F, kSurfaceTriangles);
  const std::vector<std::uint32_t> computed = read_picture();
  record_hardware(dev, probe);
  const std::vector<std::uint32_t> drawn = read_picture();
  if (computed.empty() || drawn.empty()) {
    return -1;
  }
  const Differences compute = compare(computed, reference);
  const Differences hardware = compare(drawn, reference);
  const auto close =
      std::count(reference.nearEdge.begin(), reference.nearEdge.end(), true);
  std::printf("small_triangles_gpu_test: surface of %u triangles, %d pixels "
              "differ; drawn by the hardware %d do, %d of them further than "
              "1/16 pixel from an edge (%d pixels are closer)\n",
              kSurfaceTriangles, compute.all, hardware.all, hardware.offEdges,
              static_cast<int>(close));
  if (compute.all != 0) {
    std::fprintf(stderr, "FAIL: the dispatch did not draw the surface\n");
    return 22;
  }
  if (hardware.offEdges != 0) {
    std::fprintf(stderr, "FAIL: the hardware draws the surface elsewhere\n");
    return 23;
  }
  return 0;
}

int check_pile(const r::RenderDevice &dev, const Probe &probe) {
  const Reference reference = rasterize(&pile_triangle, kPileTriangles);
  record_compute(dev, probe, 1.0F, kPileTriangles);
  const std::vector<std::uint32_t> first = read_picture();
  record_compute(dev, probe, 1.0F, kPileTriangles);
  const std::vector<std::uint32_t> second = read_picture();
  if (first.empty() || second.empty()) {
    return -1;
  }
  const int wrong = count_wrong(first, reference);
  const auto covered =
      std::count_if(reference.count.begin(), reference.count.end(),
                    [](std::uint32_t count) noexcept { return count != 0U; });
  std::printf("small_triangles_gpu_test: pile of %u triangles over %d pixels, "
              "up to %u deep, %d pixels are wrong\n",
              kPileTriangles, static_cast<int>(covered),
              *std::max_element(reference.count.begin(), reference.count.end()),
              wrong);
  if (wrong != 0) {
    std::fprintf(stderr, "FAIL: a pixel does not show its nearest triangle\n");
    return 31;
  }
  if (first != second) {
    std::fprintf(stderr, "FAIL: the same pile drew two pictures\n");
    return 32;
  }
  return 0;
}

/// Prints what the device's timers say of drawing the surface kTimedCopies
/// times: the dispatches' two runs, and the hardware. A time says something of
/// the device that took it and nothing of whether the picture is right.
void print_times(const r::RenderDevice &dev, const Probe &probe) noexcept {
  if ((dev.time_passes == nullptr) || (dev.gpu_times == nullptr)) {
    return;
  }
  dev.time_passes(true);
  r::GpuTimes times{};
  // Counted in presents: a full set of frames and the few that a device
  // takes to answer for one.
  for (int frame = 0; (frame < 120) && (times.frames == 0U); ++frame) {
    static_cast<void>(dev.label_passes({"probe", "dispatches"}));
    record_compute(dev, probe, 0.0F, kSurfaceTriangles, kTimedCopies);
    static_cast<void>(dev.label_passes({"probe", "hardware"}));
    record_hardware(dev, probe, kTimedCopies);
    r::present_render_device();
    times = dev.gpu_times();
  }
  if (times.frames == 0U) {
    std::printf("small_triangles_gpu_test: %s times no passes\n", dev.name);
  } else {
    std::printf("small_triangles_gpu_test: a timed frame takes %.3f ms\n",
                static_cast<double>(times.frame.averageMs));
  }
  for (const r::GpuPassTime &time : times.passes) {
    std::printf("small_triangles_gpu_test: %u triangles by the %s take %.3f "
                "ms on %s\n",
                kSurfaceTriangles * kTimedCopies, time.label.pass,
                static_cast<double>(time.averageMs), dev.name);
  }
  dev.time_passes(false);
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
  int result = check_surface(*dev, probe);
  if (result == 0) {
    result = check_pile(*dev, probe);
  }
  if (result == 0) {
    print_times(*dev, probe);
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
  return engine::tests::run_gpu_scene_test("small_triangles_gpu_test", &run);
}
