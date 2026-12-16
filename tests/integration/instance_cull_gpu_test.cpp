// GPU check of the engine's instance culling (#1260) on the real backend:
// 100,000 instances of a cube, a grid in front of the camera, are culled
// by the engine's dispatches (instance_cull.cs.sc appending the kept
// instances to a view's list, instance_list_args.cs.sc turning the list
// into one draw) against a narrower view's frustum and drawn with one
// indirect call through the list, read back from the back buffer:
//
//   * the image equals, pixel for pixel, the instances the CPU keeps by
//     math::frustum_excludes_box on the same frustum, drawn unculled;
//   * it differs from all 100,000 drawn unculled, which the wider camera
//     sees past the narrow frustum's edges, so the dispatch culled;
//   * two views culling one set each into its own list and draw
//     (InstanceCullDraw::view): the second view, culled after the first
//     kept everything, still draws the CPU's choice;
//   * recording the cull and the draw makes the same number of device
//     calls for 100,000 instances as for 1,000: the CPU's cost does not
//     grow with the set.
//
// A device without indirect draws, or without readback, is a stated skip.

#include "../cooked_test_stages.h"
#include "../gpu_scene_fixture.h"

#include "command_buffer_context.h"
#include "instance_cull.h"

#include "engine/math/aabb.h"
#include "engine/math/transform.h"
#include "engine/renderer/camera.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <vector>

namespace {

namespace r = engine::renderer;
namespace m = engine::math;
using engine::tests::CapturedFrame;

/// The viewport the cubes are drawn into, at the back buffer's top left.
constexpr std::int32_t kSize = 128;

/// The grid: kColumns x kRows x kLayers cubes kSpacing apart, the nearest
/// layer kNearestDepth in front of the camera and each layer kLayerDepth
/// further.
constexpr std::uint32_t kColumns = 100U;
constexpr std::uint32_t kRows = 100U;
constexpr std::uint32_t kLayers = 10U;
constexpr std::uint32_t kInstances = kColumns * kRows * kLayers;
constexpr float kSpacing = 3.0F;
constexpr float kNearestDepth = 10.0F;
constexpr float kLayerDepth = 20.0F;

/// The smaller set the CPU cost is compared against.
constexpr std::uint32_t kFewInstances = 1000U;

/// The camera's vertical field of view, and the narrower one the cull
/// uses, in radians.
constexpr float kCameraFov = 1.2217305F; // 70 degrees
constexpr float kCullFov = 0.6108652F;   // 35 degrees

// clang-format off
/// A unit cube about the origin, and its twelve triangles.
constexpr std::array<float, 8 * 3> kVertices = {
    -0.5F, -0.5F, -0.5F,   0.5F, -0.5F, -0.5F,
     0.5F,  0.5F, -0.5F,  -0.5F,  0.5F, -0.5F,
    -0.5F, -0.5F,  0.5F,   0.5F, -0.5F,  0.5F,
     0.5F,  0.5F,  0.5F,  -0.5F,  0.5F,  0.5F};
constexpr std::array<std::uint32_t, 36> kIndices = {
    0U, 2U, 1U, 0U, 3U, 2U,  4U, 5U, 6U, 4U, 6U, 7U,
    0U, 1U, 5U, 0U, 5U, 4U,  3U, 6U, 2U, 3U, 7U, 6U,
    0U, 4U, 7U, 0U, 7U, 3U,  1U, 2U, 6U, 1U, 6U, 5U};
// clang-format on

/// One instance's elements: the model's columns, then its parameters.
using InstanceElements = std::array<float, r::kInstanceElements * 4U>;

/// Instance `i` of the grid: a translation.
m::Vec3 grid_position(std::uint32_t i) noexcept {
  const std::uint32_t column = i % kColumns;
  const std::uint32_t row = (i / kColumns) % kRows;
  const std::uint32_t layer = i / (kColumns * kRows);
  const float half = 0.5F * static_cast<float>(kColumns - 1U);
  return m::Vec3((static_cast<float>(column) - half) * kSpacing,
                 (static_cast<float>(row) - half) * kSpacing,
                 -(kNearestDepth + (kLayerDepth * static_cast<float>(layer))));
}

InstanceElements instance_at(const m::Vec3 &position) noexcept {
  InstanceElements e{};
  e[0] = 1.0F;
  e[5] = 1.0F;
  e[10] = 1.0F;
  e[12] = position.x;
  e[13] = position.y;
  e[14] = position.z;
  e[15] = 1.0F;
  return e;
}

/// The camera at the origin looking down -z with `fov`, and its frustum.
struct View final {
  m::Mat4 viewProjection{};
  m::Frustum frustum{};
};

View view_with(float fov, bool depthZeroToOne) noexcept {
  r::CameraState camera{};
  camera.position = m::Vec3(0.0F, 0.0F, 0.0F);
  camera.target = m::Vec3(0.0F, 0.0F, -1.0F);
  camera.up = m::Vec3(0.0F, 1.0F, 0.0F);
  camera.fovRadians = fov;
  camera.nearPlane = 0.1F;
  camera.farPlane = 400.0F;
  View view{};
  view.viewProjection =
      m::mul(r::camera_projection_matrix(camera, 1.0F),
             m::look_at(camera.position, camera.target, camera.up));
  view.frustum =
      m::frustum_from_view_projection(view.viewProjection, depthZeroToOne);
  return view;
}

/// A frustum every box lies inside: each plane's normal is zero and its
/// offset positive.
m::Frustum keep_everything() noexcept {
  m::Frustum frustum{};
  for (m::Plane &plane : frustum.planes) {
    plane.d = 1.0F;
  }
  return frustum;
}

/// Views culling each probe set.
constexpr std::uint32_t kViews = 2U;

/// A GPU instance set, its lists and its draws, for kViews views.
struct InstanceSet final {
  r::DeviceStorageBufferHandle instances{};
  r::DeviceStorageBufferHandle words{};
  r::DeviceStorageBufferHandle arguments{};
  std::uint32_t count = 0U;

  /// The cull and draw of view `view` (0 or 1).
  r::InstanceCullDraw draw(std::uint32_t view = 0U) const noexcept {
    r::InstanceCullDraw d{};
    d.instances = instances;
    d.words = words;
    d.arguments = arguments;
    d.instanceCount = count;
    d.capacity = count;
    d.views = kViews;
    d.view = view;
    d.section.indexCount = static_cast<std::uint32_t>(kIndices.size());
    d.boundsHalfExtents = m::Vec3(0.5F, 0.5F, 0.5F);
    return d;
  }
};

InstanceSet create_set(const r::RenderDevice &dev,
                       const std::vector<InstanceElements> &elements) {
  InstanceSet set{};
  set.count = static_cast<std::uint32_t>(elements.size());
  set.instances = dev.create_storage_buffer(set.count * r::kInstanceElements,
                                            r::StorageBufferUse::Instances,
                                            elements.front().data());
  set.words =
      dev.create_storage_buffer(r::instance_list_elements(kViews, set.count),
                                r::StorageBufferUse::GpuWords, nullptr);
  set.arguments =
      dev.create_storage_buffer(kViews * r::kIndirectDrawElements,
                                r::StorageBufferUse::IndirectArgs, nullptr);
  return set;
}

/// The device resources, destroyed together.
struct Probe final {
  r::InstanceCullProgram cull{};
  r::DeviceProgramHandle draw{};
  r::ShaderParam viewProjection{};
  r::ShaderParam color{};
  r::ShaderParam list{};
  r::DeviceBufferHandle vertices{};
  r::DeviceBufferHandle indices{};
  r::DeviceGeometryHandle cube{};
  InstanceSet all{};
  InstanceSet few{};
  InstanceSet kept{};

  void destroy(const r::RenderDevice &dev) noexcept {
    r::release_instance_cull(cull, &dev);
    dev.destroy_program(draw);
    dev.destroy_geometry(cube);
    dev.destroy_buffer(vertices);
    dev.destroy_buffer(indices);
    for (const InstanceSet *set : {&all, &few, &kept}) {
      dev.destroy_storage_buffer(set->instances);
      dev.destroy_storage_buffer(set->words);
      dev.destroy_storage_buffer(set->arguments);
    }
  }
};

std::ptrdiff_t size_of(const std::vector<char> &bytes) noexcept {
  return static_cast<std::ptrdiff_t>(bytes.size());
}

r::DeviceProgramHandle link_draw(const r::RenderDevice &dev) {
  using engine::tests::load_cooked_stage;
  const auto vs =
      load_cooked_stage(dev, ENGINE_TEST_SHADER_DIR, "solid_view.vert");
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

r::DeviceGeometryHandle create_cube(const r::RenderDevice &dev,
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

/// The grid's instances, and those of them the CPU keeps inside `cull`.
void author_sets(const m::Frustum &cull, std::vector<InstanceElements> *all,
                 std::vector<InstanceElements> *kept) {
  all->reserve(kInstances);
  for (std::uint32_t i = 0U; i < kInstances; ++i) {
    const m::Vec3 position = grid_position(i);
    all->push_back(instance_at(position));
    if (!m::frustum_excludes_box(cull, position, m::Vec3(0.5F, 0.5F, 0.5F))) {
      kept->push_back(instance_at(position));
    }
  }
}

bool create_probe(const r::RenderDevice &dev, const m::Frustum &cull,
                  Probe *probe) {
  std::vector<InstanceElements> all;
  std::vector<InstanceElements> kept;
  author_sets(cull, &all, &kept);
  std::printf("instance_cull_gpu_test: the CPU keeps %zu of %zu instances\n",
              kept.size(), all.size());
  const std::vector<InstanceElements> few(all.begin(),
                                          all.begin() + kFewInstances);
  const bool culls = r::init_instance_cull(probe->cull, &dev);
  probe->draw = link_draw(dev);
  probe->viewProjection = dev.shader_param(probe->draw, "u_viewProjection");
  probe->color = dev.shader_param(probe->draw, "u_color");
  probe->list = dev.shader_param(probe->draw, "u_instanceList");
  probe->cube = create_cube(dev, probe);
  probe->all = create_set(dev, all);
  probe->few = create_set(dev, few);
  if (!kept.empty() && (kept.size() < all.size())) {
    probe->kept = create_set(dev, kept);
  }
  bool sets = true;
  for (const InstanceSet *set : {&probe->all, &probe->few, &probe->kept}) {
    sets = sets && (set->words != r::kInvalidDeviceStorageBuffer) &&
           (set->arguments != r::kInvalidDeviceStorageBuffer) &&
           r::record_instance_list_clear(&dev, probe->cull, set->words, kViews);
  }
  if (!culls || !sets || (probe->draw == r::kInvalidDeviceProgram) ||
      !probe->viewProjection.valid() || !probe->color.valid() ||
      !probe->list.valid() || (probe->cube == r::kInvalidDeviceGeometry)) {
    std::fprintf(stderr, "FAIL: a probe resource was refused, or the CPU "
                         "kept none or all of the instances\n");
    return false;
  }
  return true;
}

/// The device calls the last finished frame made that grow with what it
/// draws: binds, parameter uploads and draws.
std::uint64_t last_frame_calls(const r::RenderDevice &dev) noexcept {
  const r::DeviceDebugStats stats = dev.debug_stats();
  return static_cast<std::uint64_t>(stats.frameBinds) +
         stats.frameParamUploads + stats.frameDraws;
}

/// Records one frame: `set` culled against `cull` for view `run`, then
/// that view's list drawn white over black through `camera`. False when
/// the cull was not recorded.
bool record_frame(const r::RenderDevice &dev, const Probe &probe,
                  const InstanceSet &set, const m::Frustum &cull,
                  const m::Mat4 &camera, std::uint32_t run = 0U) noexcept {
  const bool recorded =
      r::record_instance_cull(&dev, probe.cull, set.draw(run), cull);
  dev.bind_render_target(r::kBackBufferTarget);
  dev.set_viewport(0, 0, kSize, kSize);
  dev.clear(r::ClearFlags::ColorDepth, 0.0F, 0.0F, 0.0F, 1.0F);
  dev.apply_render_state(r::RenderState{
      r::DepthTest::Less, true, r::BlendMode::Disabled, r::CullMode::None});
  dev.bind_program(probe.draw);
  dev.set_param_mat4(probe.viewProjection, &camera.columns[0].x);
  const float white[4] = {1.0F, 1.0F, 1.0F, 1.0F};
  dev.set_param_vec4(probe.color, white);
  r::draw_listed_instances(&dev, probe.cube, set.draw(run), probe.list);
  dev.bind_program(r::kInvalidDeviceProgram);
  return recorded;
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

/// Pixels of the viewport where `a` and `b` differ, and how many `a` lit.
struct Comparison final {
  int differing = 0;
  int lit = 0;
};

Comparison compare(const CapturedFrame &a, const CapturedFrame &b) noexcept {
  Comparison result{};
  for (std::uint32_t y = 0U; y < static_cast<std::uint32_t>(kSize); ++y) {
    for (std::uint32_t x = 0U; x < static_cast<std::uint32_t>(kSize); ++x) {
      const int levelA = a.channel(x, y, 1U);
      result.differing += (levelA != b.channel(x, y, 1U)) ? 1 : 0;
      result.lit += (levelA > 128) ? 1 : 0;
    }
  }
  return result;
}

/// Renders `set` culled against `cull` and reads it back; false when the
/// device gave no readback.
bool render(const r::RenderDevice &dev, const Probe &probe,
            const InstanceSet &set, const m::Frustum &cull,
            const m::Mat4 &camera, CapturedFrame *out) noexcept {
  // create_probe found the program available, and every set fits.
  static_cast<void>(record_frame(dev, probe, set, cull, camera));
  return read_back("instance_cull.tga", out);
}

/// Renders `set` culled against `cull` for its second view, after the
/// first view is culled keeping everything, and reads it back; false when
/// the device gave no readback.
bool render_second_run(const r::RenderDevice &dev, const Probe &probe,
                       const InstanceSet &set, const m::Frustum &cull,
                       const m::Mat4 &camera, CapturedFrame *out) noexcept {
  static_cast<void>(r::record_instance_cull(&dev, probe.cull, set.draw(0U),
                                            keep_everything()));
  static_cast<void>(record_frame(dev, probe, set, cull, camera, 1U));
  return read_back("instance_cull.tga", out);
}

int check_images(const r::RenderDevice &dev, const Probe &probe,
                 const View &camera, const m::Frustum &cull) noexcept {
  CapturedFrame culled{};
  CapturedFrame chosen{};
  CapturedFrame unculled{};
  CapturedFrame second{};
  if (!render(dev, probe, probe.all, cull, camera.viewProjection, &culled) ||
      !render_second_run(dev, probe, probe.all, cull, camera.viewProjection,
                         &second) ||
      !render(dev, probe, probe.kept, keep_everything(), camera.viewProjection,
              &chosen) ||
      !render(dev, probe, probe.all, keep_everything(), camera.viewProjection,
              &unculled)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return -1;
  }
  const Comparison same = compare(culled, chosen);
  const Comparison wider = compare(unculled, culled);
  std::printf("instance_cull_gpu_test: culled on the GPU, %d pixels lit, %d "
              "differ from the CPU's choice; unculled, %d lit, %d differ\n",
              same.lit, same.differing, wider.lit, wider.differing);
  if ((same.lit == 0) || (same.differing != 0)) {
    std::fprintf(stderr, "FAIL: the GPU's cull is not the CPU's\n");
    return 21;
  }
  if (wider.differing == 0) {
    std::fprintf(stderr, "FAIL: the dispatch culled nothing the camera "
                         "sees\n");
    return 22;
  }
  const Comparison run = compare(second, chosen);
  std::printf("instance_cull_gpu_test: the second view differs from the "
              "CPU's choice in %d pixels\n",
              run.differing);
  if (run.differing != 0) {
    std::fprintf(stderr, "FAIL: a set's second view does not draw its own "
                         "cull\n");
    return 24;
  }
  return 0;
}

/// Records and presents a frame of `set` alone; the device calls it made,
/// or 0 when the cull was not recorded.
std::uint64_t frame_calls(const r::RenderDevice &dev, const Probe &probe,
                          const InstanceSet &set, const m::Frustum &cull,
                          const m::Mat4 &camera) noexcept {
  const bool recorded = record_frame(dev, probe, set, cull, camera);
  r::present_render_device();
  return recorded ? last_frame_calls(dev) : 0U;
}

int check_cpu_cost(const r::RenderDevice &dev, const Probe &probe,
                   const View &camera, const m::Frustum &cull) noexcept {
  const std::uint64_t many =
      frame_calls(dev, probe, probe.all, cull, camera.viewProjection);
  const std::uint64_t few =
      frame_calls(dev, probe, probe.few, cull, camera.viewProjection);
  std::printf("instance_cull_gpu_test: %llu device calls for %u instances, "
              "%llu for %u\n",
              static_cast<unsigned long long>(many), kInstances,
              static_cast<unsigned long long>(few), kFewInstances);
  if ((many == 0U) || (many != few)) {
    std::fprintf(stderr, "FAIL: the CPU's cost grows with the set\n");
    return 23;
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
  const View camera = view_with(kCameraFov, dev->caps.depthZeroToOne);
  const m::Frustum cull = view_with(kCullFov, dev->caps.depthZeroToOne).frustum;
  Probe probe{};
  if (!create_probe(*dev, cull, &probe)) {
    probe.destroy(*dev);
    return 11;
  }
  int result = check_images(*dev, probe, camera, cull);
  if (result == 0) {
    result = check_cpu_cost(*dev, probe, camera, cull);
  }
  probe.destroy(*dev);
  return (result < 0) ? 0 : result;
}

} // namespace

/// Runs this executable or test program.
int main() {
  return engine::tests::run_gpu_scene_test("instance_cull_gpu_test", &run);
}
