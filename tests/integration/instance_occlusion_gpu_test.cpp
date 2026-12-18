// GPU check of the engine's occlusion culling of instance sets (#1260) on
// the real backend: a wall is drawn into a depth target, the engine's
// depth pyramid dispatches (depth_pyramid.h) reduce that depth, and the
// engine's occluding cull (instance_cull_occlusion.cs.sc) culls a set of
// cubes against the pyramid. The kept cubes are then drawn without the
// wall and read back from the back buffer:
//
//   * the image equals, pixel for pixel, the cubes the wall does not hide
//     drawn unculled: every cube wholly behind it is dropped, and the
//     cubes beside it, in front of it and straddling its edge are kept;
//   * culling the same set by the frustum alone draws the hidden cubes
//     too, so the occlusion test is what dropped them;
//   * the second phase (record_instance_reveal), testing what the first
//     set aside against a pyramid rebuilt from a depth without the wall,
//     draws exactly the hidden cubes, and against the wall's pyramid again
//     draws none.
//
// The wall sits above the view's centre and the cubes are laid out
// unevenly, so a pyramid read upside down culls the wrong cubes.
// A device without indirect draws, compute or readback is a stated skip.

#include "../cooked_test_stages.h"
#include "../gpu_scene_fixture.h"

#include "depth_pyramid.h"
#include "instance_cull.h"

#include "engine/math/transform.h"
#include "engine/renderer/camera.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <vector>

namespace {

namespace r = engine::renderer;
namespace m = engine::math;
using engine::tests::CapturedFrame;

/// The viewport and the depth target, at the back buffer's top left: not
/// a power of two, so the pyramid's level 0 (64 x 64) spans nearly two
/// depth texels each way.
constexpr std::int32_t kSize = 120;

/// Views each probe set's lists hold: the first phase's, the instances it
/// sets aside, and the second phase's.
constexpr std::uint32_t kFirstView = 0U;
constexpr std::uint32_t kOccludedView = 1U;
constexpr std::uint32_t kRevealedView = 2U;
constexpr std::uint32_t kViews = 3U;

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

/// A cube scaled by `scale` about its centre at `position`.
InstanceElements instance_at(const m::Vec3 &position,
                             const m::Vec3 &scale) noexcept {
  InstanceElements e{};
  e[0] = scale.x;
  e[5] = scale.y;
  e[10] = scale.z;
  e[12] = position.x;
  e[13] = position.y;
  e[14] = position.z;
  e[15] = 1.0F;
  return e;
}

InstanceElements unit_cube(const m::Vec3 &position) noexcept {
  return instance_at(position, m::Vec3(1.0F, 1.0F, 1.0F));
}

/// The wall: 6 x 6 units, 10 in front of the camera, its centre 2 above
/// the view's. Behind it, 30 in front of the camera, it hides x within
/// 9 of the centre and y from -3 to 15.
const InstanceElements kWall =
    instance_at(m::Vec3(0.0F, 2.0F, -10.0F), m::Vec3(6.0F, 6.0F, 0.2F));

/// The cubes the wall hides: a 5 x 5 grid 30 in front of the camera, each
/// at least four units inside the hidden region.
std::vector<InstanceElements> hidden_cubes() {
  std::vector<InstanceElements> cubes;
  for (int row = 0; row < 5; ++row) {
    for (int column = 0; column < 5; ++column) {
      cubes.push_back(
          unit_cube(m::Vec3(static_cast<float>(column - 2) * 2.0F,
                            static_cast<float>(row + 1) * 2.0F, -30.0F)));
    }
  }
  return cubes;
}

/// The cubes it does not: beside it to the right, below and to the left,
/// one straddling its right edge, and one in front of it.
std::vector<InstanceElements> visible_cubes() {
  return {unit_cube(m::Vec3(14.0F, 0.0F, -30.0F)),
          unit_cube(m::Vec3(0.0F, -9.0F, -30.0F)),
          unit_cube(m::Vec3(-14.0F, 6.0F, -30.0F)),
          unit_cube(m::Vec3(9.0F, 6.0F, -30.0F)),
          unit_cube(m::Vec3(1.0F, 1.0F, -5.0F))};
}

/// The camera at the origin looking down -z, and its frustum.
struct View final {
  m::Mat4 viewProjection{};
  m::Frustum frustum{};
};

View camera_view(bool depthZeroToOne) noexcept {
  r::CameraState camera{};
  camera.position = m::Vec3(0.0F, 0.0F, 0.0F);
  camera.target = m::Vec3(0.0F, 0.0F, -1.0F);
  camera.up = m::Vec3(0.0F, 1.0F, 0.0F);
  camera.fovRadians = 1.2217305F; // 70 degrees
  camera.nearPlane = 0.1F;
  camera.farPlane = 100.0F;
  View view{};
  view.viewProjection =
      m::mul(r::camera_projection_matrix(camera, 1.0F),
             m::look_at(camera.position, camera.target, camera.up));
  view.frustum =
      m::frustum_from_view_projection(view.viewProjection, depthZeroToOne);
  return view;
}

/// A GPU instance set, its list and its draw.
struct InstanceSet final {
  r::DeviceStorageBufferHandle instances{};
  r::DeviceStorageBufferHandle words{};
  r::DeviceStorageBufferHandle arguments{};
  std::uint32_t count = 0U;

  r::InstanceCullDraw draw(std::uint32_t view = kFirstView) const noexcept {
    r::InstanceCullDraw d{};
    d.view = view;
    d.instances = instances;
    d.words = words;
    d.arguments = arguments;
    d.instanceCount = count;
    d.capacity = count;
    d.views = kViews;
    d.section.indexCount = static_cast<std::uint32_t>(kIndices.size());
    d.boundsHalfExtents = m::Vec3(0.5F, 0.5F, 0.5F);
    return d;
  }

  void destroy(const r::RenderDevice &dev) const noexcept {
    dev.destroy_storage_buffer(instances);
    dev.destroy_storage_buffer(words);
    dev.destroy_storage_buffer(arguments);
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

/// The depth target the wall is drawn into.
struct DepthTarget final {
  r::DeviceTextureHandle color{};
  r::DeviceTextureHandle depth{};
  r::RenderTargetHandle target{};
};

DepthTarget create_depth_target(const r::RenderDevice &dev) noexcept {
  DepthTarget out{};
  r::TextureDesc color{};
  color.width = kSize;
  color.height = kSize;
  out.color = dev.create_texture(color);
  r::TextureDesc depth = color;
  depth.format = r::TextureFormat::Depth24;
  depth.filter = r::TextureFilter::Nearest;
  out.depth = dev.create_texture(depth);
  r::RenderTargetDesc target{};
  target.colorCount = 1U;
  target.colors[0].texture = out.color;
  target.depth.texture = out.depth;
  out.target = dev.create_render_target(target);
  return out;
}

/// The device resources, destroyed together.
struct Probe final {
  r::InstanceCullProgram cull{};
  r::DepthPyramidProgram reduce{};
  r::DepthPyramid pyramid{};
  DepthTarget depth{};
  r::DeviceProgramHandle draw{};
  r::ShaderParam viewProjection{};
  r::ShaderParam color{};
  r::ShaderParam list{};
  r::DeviceBufferHandle vertices{};
  r::DeviceBufferHandle indices{};
  r::DeviceGeometryHandle cube{};
  InstanceSet wall{};
  InstanceSet all{};
  InstanceSet visible{};
  InstanceSet hidden{};

  void destroy(const r::RenderDevice &dev) noexcept {
    r::release_instance_cull(cull, &dev);
    r::release_depth_pyramid_program(reduce, &dev);
    r::release_depth_pyramid(pyramid, &dev);
    dev.destroy_render_target(depth.target);
    dev.destroy_texture(depth.color);
    dev.destroy_texture(depth.depth);
    dev.destroy_program(draw);
    dev.destroy_geometry(cube);
    dev.destroy_buffer(vertices);
    dev.destroy_buffer(indices);
    for (const InstanceSet *set : {&wall, &all, &visible, &hidden}) {
      set->destroy(dev);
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

bool create_sets(const r::RenderDevice &dev, Probe *probe) {
  const std::vector<InstanceElements> hidden = hidden_cubes();
  const std::vector<InstanceElements> visible = visible_cubes();
  std::vector<InstanceElements> all = hidden;
  all.insert(all.end(), visible.begin(), visible.end());
  probe->wall = create_set(dev, {kWall});
  probe->all = create_set(dev, all);
  probe->visible = create_set(dev, visible);
  probe->hidden = create_set(dev, hidden);
  bool sets = true;
  for (const InstanceSet *set :
       {&probe->wall, &probe->all, &probe->visible, &probe->hidden}) {
    sets = sets && (set->words != r::kInvalidDeviceStorageBuffer) &&
           (set->arguments != r::kInvalidDeviceStorageBuffer) &&
           r::record_instance_list_clear(&dev, probe->cull, set->words, kViews);
  }
  return sets;
}

bool create_probe(const r::RenderDevice &dev, Probe *probe) {
  const bool culls = r::init_instance_cull(probe->cull, &dev) &&
                     probe->cull.occlusion.available;
  const bool reduces =
      r::init_depth_pyramid_program(probe->reduce, &dev) &&
      r::ensure_depth_pyramid(probe->pyramid, &dev, kSize, kSize);
  probe->depth = create_depth_target(dev);
  probe->draw = link_draw(dev);
  probe->viewProjection = dev.shader_param(probe->draw, "u_viewProjection");
  probe->color = dev.shader_param(probe->draw, "u_color");
  probe->list = dev.shader_param(probe->draw, "u_instanceList");
  probe->cube = create_cube(dev, probe);
  const bool sets = culls && create_sets(dev, probe);
  if (!culls || !reduces || !sets ||
      (probe->depth.target == r::kBackBufferTarget) ||
      (probe->draw == r::kInvalidDeviceProgram) ||
      !probe->viewProjection.valid() || !probe->color.valid() ||
      !probe->list.valid() || (probe->cube == r::kInvalidDeviceGeometry)) {
    std::fprintf(stderr, "FAIL: a probe resource was refused\n");
    return false;
  }
  return true;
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

/// Draws `set`'s list of `view` white through `camera` into the bound
/// target.
void draw_list(const r::RenderDevice &dev, const Probe &probe,
               const InstanceSet &set, const m::Mat4 &camera,
               std::uint32_t view = kFirstView) noexcept {
  dev.set_viewport(0, 0, kSize, kSize);
  dev.clear(r::ClearFlags::ColorDepth, 0.0F, 0.0F, 0.0F, 1.0F);
  dev.apply_render_state(r::RenderState{
      r::DepthTest::Less, true, r::BlendMode::Disabled, r::CullMode::None});
  dev.bind_program(probe.draw);
  dev.set_param_mat4(probe.viewProjection, &camera.columns[0].x);
  const float white[4] = {1.0F, 1.0F, 1.0F, 1.0F};
  dev.set_param_vec4(probe.color, white);
  r::draw_listed_instances(&dev, probe.cube, set.draw(view), probe.list);
  dev.bind_program(r::kInvalidDeviceProgram);
}

/// Reduces the depth target, cleared and with the wall drawn into it when
/// `wall`, into the pyramid.
void record_depth(const r::RenderDevice &dev, const Probe &probe,
                  const View &camera, bool wall) noexcept {
  dev.bind_render_target(probe.depth.target);
  if (wall) {
    draw_list(dev, probe, probe.wall, camera.viewProjection);
  } else {
    dev.set_viewport(0, 0, kSize, kSize);
    dev.clear(r::ClearFlags::ColorDepth, 0.0F, 0.0F, 0.0F, 1.0F);
  }
  static_cast<void>(r::record_depth_pyramid(&dev, probe.reduce, probe.pyramid,
                                            probe.depth.depth));
}

/// Draws the wall into the depth target and reduces its depth into the
/// pyramid; the occlusion a cull through `camera` then tests.
r::InstanceOcclusion record_wall(const r::RenderDevice &dev, const Probe &probe,
                                 const View &camera) noexcept {
  static_cast<void>(r::record_instance_cull(&dev, probe.cull, probe.wall.draw(),
                                            keep_everything()));
  record_depth(dev, probe, camera, true);
  r::InstanceOcclusion occlusion{};
  occlusion.pyramid = probe.pyramid.texture;
  occlusion.occludedView = kOccludedView;
  occlusion.levels = probe.pyramid.levels;
  occlusion.width = probe.pyramid.width;
  occlusion.height = probe.pyramid.height;
  occlusion.viewProjection = camera.viewProjection;
  occlusion.depthZeroToOne = dev.caps.depthZeroToOne;
  occlusion.originBottomLeft = dev.caps.textureOriginBottomLeft;
  return occlusion;
}

/// Presents frames until the screenshot requested this frame arrives.
bool read_back(CapturedFrame *out) noexcept {
  constexpr const char *kPath = "instance_occlusion.tga";
  std::error_code ec{};
  std::filesystem::remove(kPath, ec);
  if (!r::render_device_bgfx_request_screenshot(kPath)) {
    return false;
  }
  // Counted in presents, never in time: the pixels arrive a frame or two
  // after the one they were requested on.
  for (int frame = 0; frame < 16; ++frame) {
    r::present_render_device();
    if (std::filesystem::exists(kPath, ec) &&
        engine::tests::load_captured_tga(kPath, out)) {
      return true;
    }
  }
  return false;
}

/// Culls `set` through `camera`, against the wall's pyramid when
/// `occluded`, draws what it kept onto the back buffer and reads it back.
bool render(const r::RenderDevice &dev, const Probe &probe,
            const InstanceSet &set, const View &camera, bool occluded,
            CapturedFrame *out) noexcept {
  const r::InstanceOcclusion occlusion = record_wall(dev, probe, camera);
  static_cast<void>(r::record_instance_cull(&dev, probe.cull, set.draw(),
                                            camera.frustum,
                                            occluded ? &occlusion : nullptr));
  dev.bind_render_target(r::kBackBufferTarget);
  draw_list(dev, probe, set, camera.viewProjection);
  // What the cull set aside is not carried into the next frame.
  static_cast<void>(
      r::record_instance_list_clear(&dev, probe.cull, set.words, kViews));
  return read_back(out);
}

/// Culls every cube against the wall's pyramid, then rebuilds the pyramid
/// with the wall still drawn when `wall`, else without it, tests what the
/// first phase set aside against it, draws what that second phase
/// revealed onto the back buffer and reads it back.
bool render_revealed(const r::RenderDevice &dev, const Probe &probe,
                     const View &camera, bool wall,
                     CapturedFrame *out) noexcept {
  const r::InstanceOcclusion occlusion = record_wall(dev, probe, camera);
  static_cast<void>(r::record_instance_cull(&dev, probe.cull, probe.all.draw(),
                                            camera.frustum, &occlusion));
  record_depth(dev, probe, camera, wall);
  static_cast<void>(r::record_instance_reveal(
      &dev, probe.cull, probe.all.draw(kRevealedView), occlusion));
  dev.bind_render_target(r::kBackBufferTarget);
  draw_list(dev, probe, probe.all, camera.viewProjection, kRevealedView);
  return read_back(out);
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

/// The second phase draws what the first set aside where the rebuilt
/// depth no longer hides it, and nothing where it still does.
int check_reveal(const r::RenderDevice &dev, const Probe &probe,
                 const View &camera) noexcept {
  CapturedFrame revealed{};
  CapturedFrame hidden{};
  CapturedFrame stillHidden{};
  if (!render_revealed(dev, probe, camera, false, &revealed) ||
      !render(dev, probe, probe.hidden, camera, false, &hidden) ||
      !render_revealed(dev, probe, camera, true, &stillHidden)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return -1;
  }
  const Comparison same = compare(revealed, hidden);
  const Comparison none = compare(stillHidden, hidden);
  std::printf("instance_occlusion_gpu_test: revealed, %d pixels lit, %d "
              "differ from the hidden cubes; still hidden, %d lit\n",
              same.lit, same.differing, none.lit);
  if ((same.lit == 0) || (same.differing != 0)) {
    std::fprintf(stderr, "FAIL: the second phase did not draw exactly the "
                         "cubes the wall no longer hides\n");
    return 23;
  }
  if (none.lit != 0) {
    std::fprintf(stderr, "FAIL: the second phase drew cubes the wall still "
                         "hides\n");
    return 24;
  }
  return 0;
}

int check_images(const r::RenderDevice &dev, const Probe &probe,
                 const View &camera) noexcept {
  CapturedFrame occluded{};
  CapturedFrame visible{};
  CapturedFrame frustumOnly{};
  if (!render(dev, probe, probe.all, camera, true, &occluded) ||
      !render(dev, probe, probe.visible, camera, false, &visible) ||
      !render(dev, probe, probe.all, camera, false, &frustumOnly)) {
    std::printf("SKIPPED: the device returned no back-buffer readback\n");
    return -1;
  }
  const Comparison same = compare(occluded, visible);
  const Comparison more = compare(frustumOnly, visible);
  std::printf("instance_occlusion_gpu_test: occlusion-culled, %d pixels lit, "
              "%d differ from the unhidden cubes; frustum-culled, %d lit, %d "
              "differ\n",
              same.lit, same.differing, more.lit, more.differing);
  if ((same.lit == 0) || (same.differing != 0)) {
    std::fprintf(stderr, "FAIL: the occlusion cull did not keep exactly the "
                         "cubes the wall leaves in view\n");
    return 21;
  }
  if (more.differing == 0) {
    std::fprintf(stderr, "FAIL: the frustum alone dropped the hidden cubes, "
                         "so the occlusion test proved nothing\n");
    return 22;
  }
  return check_reveal(dev, probe, camera);
}

/// The pyramid's level 0 is the depth rounded down to powers of two, and
/// its levels halve from there to 1 x 1, the device's own mip chain.
int check_levels() noexcept {
  const bool levels = (r::depth_pyramid_base(0) == 0) &&
                      (r::depth_pyramid_base(1) == 1) &&
                      (r::depth_pyramid_base(3) == 2) &&
                      (r::depth_pyramid_base(1080) == 1024) &&
                      (r::depth_pyramid_base(1024) == 1024) &&
                      (r::depth_pyramid_levels(0, 4) == 0) &&
                      (r::depth_pyramid_levels(1, 1) == 1) &&
                      (r::depth_pyramid_levels(3, 1) == 2) &&
                      (r::depth_pyramid_levels(128, 128) == 8) &&
                      (r::depth_pyramid_levels(kSize, kSize) == 7) &&
                      (r::depth_pyramid_levels(1280, 720) == 11);
  if (!levels) {
    std::fprintf(stderr, "FAIL: depth_pyramid_levels miscounts\n");
    return 12;
  }
  return 0;
}

int run(engine::EnginePipeline &pipeline, engine::runtime::World &) noexcept {
  if (const int levels = check_levels(); levels != 0) {
    return levels;
  }
  if (!engine::tests::settle_frames(pipeline, 2)) {
    return 10;
  }
  const r::RenderDevice *dev = r::render_device();
  if (!dev->caps.drawIndirect || !dev->caps.compute) {
    std::printf("SKIPPED: %s reports no indirect draws or compute\n",
                dev->name);
    return 0;
  }
  Probe probe{};
  if (!create_probe(*dev, &probe)) {
    probe.destroy(*dev);
    return 11;
  }
  const int result =
      check_images(*dev, probe, camera_view(dev->caps.depthZeroToOne));
  probe.destroy(*dev);
  return (result < 0) ? 0 : result;
}

} // namespace

/// Runs this executable or test program.
int main() {
  return engine::tests::run_gpu_scene_test("instance_occlusion_gpu_test", &run);
}
