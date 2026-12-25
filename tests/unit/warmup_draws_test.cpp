// Pins the draw lists the pipeline warm-up gives its hidden view
// (warmup_draws.h): each kind goes in as one draw alone and two the
// renderer batches into one instanced draw, fitted before the camera and
// moving, a mirrored kind as the mirror image, in the order the flush wants
// them, with overlays in a list of their own, and a kind too many is refused.

#include "../test_harness.h"
#include "engine/math/aabb.h"
#include "engine/math/transform.h"
#include "engine/math/vec3.h"
#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/material.h"
#include "engine/renderer/mesh_loader.h"
#include "warmup_draws.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace {

using engine::math::Vec3;
using engine::renderer::CommandBufferView;
using engine::renderer::DrawCommand;
using engine::renderer::GpuMesh;
using engine::renderer::MeshHandle;
using engine::renderer::ShadingModel;
using engine::runtime::DrawKindSample;
using engine::runtime::WarmupDraws;
using engine::tests::TestContext;

/// A mesh 8 m wide, 2 m high and 4 m deep, whose box stands off its origin.
GpuMesh wide_mesh() noexcept {
  GpuMesh mesh{};
  mesh.vertexCount = 24U;
  mesh.indexCount = 36U;
  mesh.boundsCenter = Vec3(10.0F, 0.0F, -6.0F);
  mesh.boundsHalfExtents = Vec3(4.0F, 1.0F, 2.0F);
  return mesh;
}

DrawKindSample sample_of(std::uint32_t mesh, ShadingModel shading,
                         float opacity) noexcept {
  DrawKindSample sample{};
  sample.mesh = MeshHandle{mesh};
  sample.material.shadingModel = shading;
  sample.material.opacity = opacity;
  return sample;
}

/// How many draws each of the renderer's batches in `view` holds.
std::vector<std::uint32_t> batch_sizes(const CommandBufferView &view) {
  std::array<engine::renderer::StaticMeshBatch, 16U> batches{};
  const std::size_t count = engine::renderer::build_static_mesh_batches(
      view, 0U, view.count, batches.data(), batches.size());
  std::vector<std::uint32_t> sizes;
  sizes.reserve(count);
  for (std::size_t i = 0U; i < count; ++i) {
    sizes.push_back(batches[i].count);
  }
  return sizes;
}

/// The meshes of the draws of `view`, one entry for each kind.
std::vector<std::uint32_t> kinds_in_order(const CommandBufferView &view) {
  std::vector<std::uint32_t> meshes;
  for (std::uint32_t i = 0U; i < view.count; i += WarmupDraws::kDrawsPerKind) {
    meshes.push_back(view.data[i].mesh.id);
  }
  return meshes;
}

void check_one_kind(TestContext &test) {
  WarmupDraws draws{};
  test.check((draws.kinds() == 0U) && (draws.scene().count == 0U) &&
                 (draws.overlay().count == 0U),
             "a new pair of lists is empty");
  DrawKindSample sample = sample_of(7U, ShadingModel::Toon, 1.0F);
  sample.section = 2U;
  test.check(draws.add(sample, wide_mesh()) && (draws.kinds() == 1U),
             "a kind is added");
  const CommandBufferView scene = draws.scene();
  test.check((scene.count == 3U) && (draws.overlay().count == 0U),
             "as three draws of the scene passes");
  test.check(batch_sizes(scene) == std::vector<std::uint32_t>({1U, 2U}),
             "one the renderer draws alone and two it batches");
  for (std::uint32_t i = 0U; i < scene.count; ++i) {
    const DrawCommand &draw = scene.data[i];
    test.check((draw.mesh.id == 7U) && (draw.section == 2U) &&
                   (draw.material.shadingModel == ShadingModel::Toon) &&
                   (draw.skinPalette == engine::renderer::kInvalidSkinPalette),
               "each is of the sample's mesh, section and material, unposed");
    test.check(draw.passMask == (engine::renderer::kPassCamera |
                                 engine::renderer::kPassVelocity),
               "each is the camera's and has moved");
  }
  draws.clear();
  test.check((draws.kinds() == 0U) && (draws.scene().count == 0U),
             "clearing empties the lists");
}

/// The view's camera stands three metres off, so a draw must fill about a
/// metre at the origin, wherever and however large its mesh is.
void check_fit(TestContext &test) {
  WarmupDraws draws{};
  const GpuMesh mesh = wide_mesh();
  static_cast<void>(draws.add(sample_of(1U, ShadingModel::Pbr, 1.0F), mesh));
  const DrawCommand &draw = draws.scene().data[0];
  Vec3 center{};
  Vec3 half{};
  Vec3 before{};
  engine::math::transform_aabb(draw.modelMatrix, mesh.boundsCenter,
                               mesh.boundsHalfExtents, &center, &half);
  engine::math::transform_aabb(draw.previousModelMatrix, mesh.boundsCenter,
                               mesh.boundsHalfExtents, &before, &half);
  // The box's centre and size take a multiply and an add each, of numbers up
  // to ten: a few units in the last place of that.
  constexpr float kRounding = 1e-5F;
  test.check((std::fabs(center.x) < kRounding) &&
                 (std::fabs(center.y) < kRounding) &&
                 (std::fabs(center.z) < kRounding),
             "the mesh's box is centred on the origin");
  test.check((std::fabs(half.x - 0.5F) < kRounding) &&
                 (std::fabs(half.z - 0.25F) < kRounding),
             "and a metre across its longest side");
  test.check(std::fabs(before.x - center.x) > 1e-3F,
             "it stood elsewhere the frame before");
  WarmupDraws points{};
  static_cast<void>(
      points.add(sample_of(1U, ShadingModel::Pbr, 1.0F), GpuMesh{}));
  test.check(std::isfinite(points.scene().data[0].modelMatrix.columns[0].x),
             "a mesh without an extent keeps its size");
}

/// A mirrored kind stands in the camera's view as the others do, though its
/// mesh is off to a side of its own origin, and says that it is mirrored.
void check_mirrored(TestContext &test) {
  WarmupDraws draws{};
  const GpuMesh mesh = wide_mesh();
  DrawKindSample mirrored = sample_of(1U, ShadingModel::Pbr, 1.0F);
  mirrored.use.mirrored = true;
  static_cast<void>(draws.add(mirrored, mesh));
  const CommandBufferView scene = draws.scene();
  bool turned = scene.count == 3U;
  for (std::uint32_t i = 0U; i < scene.count; ++i) {
    const DrawCommand &draw = scene.data[i];
    turned = turned && draw.mirrored &&
             engine::math::mirrors(draw.modelMatrix) &&
             engine::math::mirrors(draw.previousModelMatrix);
  }
  test.check(turned, "a mirrored kind's three draws are mirror images");
  test.check(batch_sizes(scene) == std::vector<std::uint32_t>({1U, 2U}),
             "one of them alone and two in a batch");
  Vec3 center{};
  Vec3 half{};
  engine::math::transform_aabb(scene.data[0].modelMatrix, mesh.boundsCenter,
                               mesh.boundsHalfExtents, &center, &half);
  constexpr float kRounding = 1e-5F;
  test.check((std::fabs(center.x) < kRounding) &&
                 (std::fabs(center.y) < kRounding) &&
                 (std::fabs(center.z) < kRounding) &&
                 (std::fabs(half.x - 0.5F) < kRounding),
             "before the camera, a metre across");
  draws.clear();
  static_cast<void>(draws.add(sample_of(1U, ShadingModel::Pbr, 1.0F), mesh));
  test.check(!draws.scene().data[0].mirrored &&
                 !engine::math::mirrors(draws.scene().data[0].modelMatrix),
             "a plain kind is no mirror image");
}

/// Kinds arrive in the scan's order; the flush takes opaque draws first and
/// binds one program for each run of them.
void check_order(TestContext &test) {
  WarmupDraws draws{};
  const GpuMesh mesh = wide_mesh();
  static_cast<void>(draws.add(sample_of(1U, ShadingModel::Pbr, 0.5F), mesh));
  static_cast<void>(draws.add(sample_of(2U, ShadingModel::Unlit, 1.0F), mesh));
  static_cast<void>(draws.add(sample_of(3U, ShadingModel::Pbr, 1.0F), mesh));
  static_cast<void>(draws.add(sample_of(4U, ShadingModel::Unlit, 1.0F), mesh));
  const CommandBufferView scene = draws.scene();
  test.check(kinds_in_order(scene) ==
                 std::vector<std::uint32_t>({3U, 2U, 4U, 1U}),
             "programs together, opaque before see-through");
  test.check(batch_sizes(scene) ==
                 std::vector<std::uint32_t>({1U, 2U, 1U, 2U, 1U, 2U, 1U, 2U}),
             "and every kind still has a draw alone and a pair");
  test.check(!draws.add(sample_of(5U, ShadingModel::Pbr, 1.0F), mesh) &&
                 (draws.kinds() == WarmupDraws::kMaxKinds) &&
                 (draws.scene().count == scene.count),
             "a kind past the last is refused and changes nothing");
}

void check_uses(TestContext &test) {
  WarmupDraws draws{};
  GpuMesh skinned = wide_mesh();
  skinned.hasSkin = true;
  DrawKindSample posed = sample_of(1U, ShadingModel::Pbr, 1.0F);
  posed.use.posed = true;
  DrawKindSample overlay = sample_of(2U, ShadingModel::Unlit, 1.0F);
  overlay.use.overlay = true;
  test.check(draws.add(posed, skinned) && draws.add(overlay, wide_mesh()) &&
                 (draws.kinds() == 2U),
             "a posed kind and an overlay are two kinds");
  test.check((draws.scene().count == 3U) &&
                 (draws.scene().data[0].skinPalette == 0U),
             "a posed kind draws with the first palette");
  test.check(
      (draws.overlay().count == 3U) &&
          (draws.overlay().data[0].mesh.id == 2U) &&
          (draws.overlay().data[0].passMask == engine::renderer::kPassOverlay),
      "an overlay is in its own list, for its own pass alone");
}

} // namespace

int main() {
  TestContext test{};
  check_one_kind(test);
  check_fit(test);
  check_mirrored(test);
  check_order(test);
  check_uses(test);
  return test.finish("warmup_draws");
}
