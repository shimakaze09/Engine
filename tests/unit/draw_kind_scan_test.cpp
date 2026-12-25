// Pins how the pipeline warm-up finds what a scene draws with
// (draw_kind.h, draw_kind_scan.h): which properties make another kind of a
// draw and which leave it alone; a sample of every kind whichever drawing
// component gives it; and the round the scan makes through a World a few
// entities at a time, past meshes that are not loaded yet, a list that is
// full and a World whose contents are replaced, without losing a kind.

#include "../test_harness.h"
#include "draw_kind.h"
#include "draw_kind_scan.h"
#include "draw_kind_stage.h"
#include "engine/content/asset_metadata.h"
#include "engine/math/world_component_types.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/material.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/runtime/world.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace {

using engine::content::AssetId;
using engine::renderer::AlphaMode;
using engine::renderer::GpuMesh;
using engine::renderer::Material;
using engine::renderer::MeshHandle;
using engine::renderer::ShadingModel;
using engine::renderer::TextureHandle;
using engine::runtime::DrawKind;
using engine::runtime::DrawKindSample;
using engine::runtime::DrawKindScan;
using engine::runtime::DrawUse;
using engine::runtime::Entity;
using engine::runtime::MeshComponent;
using engine::runtime::World;
using engine::tests::DrawKindStage;
using engine::tests::kStageOverlayLayer;
using engine::tests::plain_mesh;
using engine::tests::TestContext;

/// All that decides a draw's kind.
struct Draw final {
  Material material{};
  GpuMesh mesh{};
  DrawUse use{};
};

DrawKind kind_of(const Draw &draw) noexcept {
  return engine::runtime::draw_kind(draw.material, draw.mesh, draw.use);
}

/// An opaque draw of an indexed mesh with one UV set.
Draw plain_draw() noexcept {
  Draw draw{};
  draw.mesh = plain_mesh();
  return draw;
}

void check_same_kind(TestContext &test) {
  const DrawKind plain = kind_of(plain_draw());
  Draw draw = plain_draw();
  draw.material.albedo = engine::math::Vec3(0.1F, 0.2F, 0.3F);
  draw.material.roughness = 0.9F;
  draw.material.albedoTexture = TextureHandle{7U};
  draw.mesh.vertexCount = 4000U;
  draw.mesh.indexCount = 12000U;
  test.check(kind_of(draw) == plain,
             "colour, textures and size leave a draw its kind");
  draw = plain_draw();
  draw.material.opacityTexture = TextureHandle{7U};
  test.check(kind_of(draw) == plain,
             "an opacity texture cuts nothing out of an opaque material");
  draw = plain_draw();
  draw.material.alphaMode = AlphaMode::Mask;
  test.check(kind_of(draw) == plain,
             "a mask without a texture cuts nothing out either");
  draw = plain_draw();
  draw.use.posed = true;
  test.check(kind_of(draw) == plain, "a mesh without a skin is never posed");
}

/// Each property on its own makes a kind no other one does.
void check_other_kinds(TestContext &test) {
  std::vector<DrawKind> kinds{kind_of(plain_draw())};
  const auto check_new = [&](const char *what, const Draw &draw) {
    const DrawKind kind = kind_of(draw);
    test.check(std::find(kinds.begin(), kinds.end(), kind) == kinds.end(),
               what);
    kinds.push_back(kind);
  };
  Draw draw = plain_draw();
  draw.material.shadingModel = ShadingModel::Toon;
  check_new("a toon surface is a kind of its own", draw);
  draw = plain_draw();
  draw.material.authoredProgram =
      static_cast<std::uint8_t>(engine::renderer::kMaxShadingPrograms - 1U);
  check_new("the last authored program is a kind of its own", draw);
  draw = plain_draw();
  draw.material.opacity = 0.5F;
  check_new("a see-through surface is a kind of its own", draw);
  draw = plain_draw();
  draw.material.alphaMode = AlphaMode::Mask;
  draw.material.opacityTexture = TextureHandle{7U};
  check_new("a cut-out surface is a kind of its own", draw);
  draw = plain_draw();
  draw.mesh.hasUV1 = true;
  check_new("a second UV set is a kind of its own", draw);
  draw = plain_draw();
  draw.mesh.hasColor = true;
  check_new("vertex colours are a kind of its own", draw);
  draw = plain_draw();
  draw.mesh.indexCount = 0U;
  check_new("a mesh without indices is a kind of its own", draw);
  draw = plain_draw();
  draw.mesh.hasSkin = true;
  check_new("a skinned mesh at rest is a kind of its own", draw);
  draw.use.posed = true;
  check_new("a posed one is another", draw);
  draw = plain_draw();
  draw.use.overlay = true;
  check_new("an overlay is a kind of its own", draw);
  draw = plain_draw();
  draw.use.mirrored = true;
  check_new("a mirrored draw is a kind of its own", draw);
}

/// One frame's look at `entities` of the World's entities, in the phase the
/// frame's job runs in.
void look(const DrawKindStage &stage, DrawKindScan &scan,
          std::size_t entities) noexcept {
  stage.world->begin_render_prep_phase();
  scan.look(stage.sources(), entities);
  stage.world->end_frame_phase();
}

/// The kinds waiting in `scan`, sorted.
std::vector<DrawKind> waiting(const DrawKindScan &scan) {
  std::vector<DrawKind> kinds;
  for (const DrawKindSample &sample : scan.samples()) {
    kinds.push_back(sample.kind);
  }
  std::sort(kinds.begin(), kinds.end());
  return kinds;
}

bool all_differ(const std::vector<DrawKind> &sorted) {
  return std::adjacent_find(sorted.begin(), sorted.end()) == sorted.end();
}

void check_empty_world(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for the empty World");
    return;
  }
  DrawKindScan scan{};
  test.check(!scan.complete(), "a scan that never looked is not complete");
  look(stage, scan, 8U);
  test.check(scan.complete() && scan.samples().empty(),
             "an empty World holds no kind");
}

/// Two entities a look, five in all, of three kinds.
void check_round(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for the round");
    return;
  }
  const std::vector<AssetId> meshes = stage.add_variants(3U);
  for (const std::size_t mesh : {0U, 0U, 1U, 2U, 1U}) {
    static_cast<void>(stage.add_object(meshes[mesh]));
  }
  DrawKindScan scan{};
  look(stage, scan, 2U);
  test.check(waiting(scan).size() == 1U, "two entities alike give one sample");
  look(stage, scan, 2U);
  test.check((waiting(scan).size() == 3U) && all_differ(waiting(scan)),
             "the next look goes on where the last one stopped");
  // The fourth entity was the last to give a new kind; the fifth and the
  // four after it give none.
  look(stage, scan, 2U);
  look(stage, scan, 2U);
  test.check(!scan.complete(), "four entities without a kind are no round");
  look(stage, scan, 2U);
  test.check(scan.complete(), "as many as the World has are");
  scan.take(2U);
  test.check(scan.samples().size() == 1U, "taken samples are gone");
  look(stage, scan, 100U);
  test.check((scan.samples().size() == 1U) && scan.complete(),
             "a kind that was taken is not found again");
  const DrawKind left = scan.samples()[0].kind;
  scan.take(5U);
  scan.forget(left);
  look(stage, scan, 100U);
  test.check(waiting(scan) == std::vector<DrawKind>{left},
             "one that was forgotten is");
  scan.forget_all();
  test.check(scan.samples().empty() && !scan.complete(),
             "forgetting all drops what waits and starts over");
  look(stage, scan, 100U);
  test.check(waiting(scan).size() == 3U, "and finds every kind again");
}

/// What a sample says is enough to draw another draw of its kind.
void check_sections(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for the sections");
    return;
  }
  GpuMesh mesh = plain_mesh();
  mesh.indexCount = 6U;
  mesh.sectionCount = 2U;
  mesh.sections[0] = {0U, 3U, 0U};
  mesh.sections[1] = {3U, 3U, 2U};
  const AssetId id = stage.add_mesh("unit://sections", mesh);
  Material glass{};
  glass.opacity = 0.5F;
  const Entity entity = stage.add_object(id);
  engine::runtime::MaterialSlotsComponent slots{};
  slots.materialAssetIds[1] = stage.add_material("unit://glass", glass);
  DrawKindScan scan{};
  bool built = stage.world->add_material_slots(entity, slots);
  look(stage, scan, 8U);
  built = built && (scan.samples().size() == 2U);
  test.check(built, "each section gives the kind of its slot's material");
  if (!built) {
    return;
  }
  const DrawKindSample &first = scan.samples()[0];
  const DrawKindSample &second = scan.samples()[1];
  const MeshHandle handle =
      engine::renderer::peek_mesh_asset(stage.database.get(), id);
  test.check((first.mesh == handle) && (first.section == 0U) &&
                 (first.material.opacity == 1.0F) && !first.use.overlay &&
                 !first.use.posed,
             "the first is of section 0 in the component's own material");
  test.check((second.mesh == handle) && (second.section == 1U) &&
                 (second.material.opacity == 0.5F),
             "the second of section 1 in the slot's");
  test.check(first.kind ==
                 engine::runtime::draw_kind(first.material, mesh, first.use),
             "a sample's kind is that of the draw it names");
}

/// A character draws in its bind pose until its animation's first step.
void check_poses(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for the poses");
    return;
  }
  GpuMesh skinned = plain_mesh();
  skinned.hasSkin = true;
  const AssetId body = stage.add_mesh("unit://body", skinned);
  const Entity statue = stage.add_object(body);
  DrawKindScan scan{};
  look(stage, scan, 8U);
  test.check((statue != engine::runtime::kInvalidEntity) &&
                 (scan.samples().size() == 1U) && !scan.samples()[0].use.posed,
             "a skinned mesh nothing animates draws at rest");
  const Entity walker = stage.add_object(body);
  test.check(stage.world->add_animation_component(
                 walker, engine::runtime::AnimationComponent{}),
             "an animated character is added");
  look(stage, scan, 8U);
  test.check((scan.samples().size() == 2U) && scan.samples()[1].use.posed,
             "an animated one gives the posed kind as well");
  scan.forget_all();
  test.check(stage.world->destroy_entity(statue), "the statue is gone");
  look(stage, scan, 8U);
  test.check((scan.samples().size() == 2U) && !scan.samples()[0].use.posed &&
                 scan.samples()[1].use.posed,
             "and the one at rest, with nothing else of that mesh about");
}

/// Scatters, foliage and overlay layers.
void check_other_components(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for the other components");
    return;
  }
  const std::vector<AssetId> meshes = stage.add_variants(4U);
  engine::runtime::MeshScatterComponent scatter{};
  scatter.meshAssetId = meshes[0];
  scatter.layers = kStageOverlayLayer;
  engine::runtime::FoliagePatchComponent foliage{};
  foliage.meshAssetIds[0] = meshes[1];
  foliage.meshAssetIds[1] = meshes[2];
  foliage.instanceCount = 1U;
  foliage.opacity = 0.5F;
  MeshComponent overlay{};
  overlay.meshAssetId = meshes[3];
  overlay.layers = kStageOverlayLayer | engine::math::kRenderLayerDefault;
  World &world = *stage.world;
  test.check(world.add_mesh_scatter(world.create_scene_object(), scatter) &&
                 world.add_foliage_patch_component(world.create_scene_object(),
                                                   foliage) &&
                 world.add_mesh_component(world.create_scene_object(), overlay),
             "the components are added");
  DrawKindScan scan{};
  look(stage, scan, 8U);
  if (scan.samples().size() != 4U) {
    test.fail("a scatter, two levels of foliage and an overlay are four kinds");
    return;
  }
  const auto samples = scan.samples();
  test.check(samples[0].use.overlay && (samples[0].material.opacity == 1.0F),
             "a scatter on an overlay layer draws as an overlay");
  test.check(!samples[1].use.overlay && !samples[2].use.overlay &&
                 (samples[1].mesh != samples[2].mesh) &&
                 (samples[2].material.opacity == 0.5F),
             "every level of a foliage patch draws in the patch's material");
  test.check(samples[3].use.overlay, "a mesh on an overlay layer is one");
}

/// Adds one mesh, one scatter and one level of foliage to an entity turned
/// about under `parent`, or under none, with `scale`; false when one does
/// not fit.
bool add_drawing_child(const DrawKindStage &stage, Entity parent,
                       const engine::math::Vec3 &scale,
                       const std::vector<AssetId> &meshes) {
  World &world = *stage.world;
  engine::runtime::Transform transform{};
  transform.rotation = engine::math::Quat(0.0F, 0.38268343F, 0.0F, 0.92387953F);
  transform.scale = scale;
  transform.parentId = world.persistent_id(parent);
  const Entity entity = world.create_scene_object(transform);
  MeshComponent mesh{};
  mesh.meshAssetId = meshes[0];
  engine::runtime::MeshScatterComponent scatter{};
  scatter.meshAssetId = meshes[1];
  engine::runtime::FoliagePatchComponent foliage{};
  foliage.meshAssetIds[0] = meshes[2];
  foliage.instanceCount = 1U;
  return world.add_mesh_component(entity, mesh) &&
         world.add_mesh_scatter(entity, scatter) &&
         world.add_foliage_patch_component(entity, foliage);
}

/// The matrix the scene composes for an entity says whether what it draws is
/// mirrored: its own scale does it, and so does a parent's, and one of each
/// undo each other.
void check_mirrored(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for the mirrored entities");
    return;
  }
  const std::vector<AssetId> meshes = stage.add_variants(3U);
  const engine::math::Vec3 plain(1.0F, 1.0F, 1.0F);
  const engine::math::Vec3 mirroring(1.0F, 1.0F, -2.0F);
  engine::runtime::Transform mirror{};
  mirror.scale = mirroring;
  const Entity parent = stage.world->create_scene_object(mirror);
  DrawKindScan scan{};
  bool built = (parent != engine::runtime::kInvalidEntity) &&
               add_drawing_child(stage, parent, mirroring, meshes);
  look(stage, scan, 8U);
  const auto count_mirrored = [&scan]() {
    const auto samples = scan.samples();
    return std::count_if(
        samples.begin(), samples.end(),
        [](const DrawKindSample &sample) { return sample.use.mirrored; });
  };
  test.check(built && (scan.samples().size() == 3U) && (count_mirrored() == 0),
             "a mirrored child of a mirrored parent draws as it was made");
  built = add_drawing_child(stage, parent, plain, meshes);
  look(stage, scan, 8U);
  test.check(built && (scan.samples().size() == 6U) && (count_mirrored() == 3),
             "a plain child's mesh, scatter and foliage draw mirrored");
  scan.forget_all();
  stage.world->reset_all_entities();
  built = add_drawing_child(stage, engine::runtime::kInvalidEntity, mirroring,
                            meshes);
  look(stage, scan, 8U);
  test.check(built && (scan.samples().size() == 3U) && (count_mirrored() == 3),
             "and so do a mirrored entity's without a parent");
}

void check_loading_mesh(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for the loading mesh");
    return;
  }
  const char *path = "unit://late";
  const AssetId late = engine::content::make_asset_id_from_path(path);
  test.check(engine::renderer::request_mesh_asset_streaming_load(
                 stage.database.get(), late, path),
             "a mesh starts to load");
  static_cast<void>(stage.add_object(late));
  DrawKindScan scan{};
  look(stage, scan, 8U);
  test.check(scan.samples().empty() && scan.complete(),
             "a mesh that is still loading gives nothing");
  test.check(stage.add_mesh(path, plain_mesh()) == late, "it has loaded");
  look(stage, scan, 8U);
  test.check((scan.samples().size() == 1U) && !scan.complete(),
             "the next round finds it");
}

/// Eight meshes in three materials, 24 kinds, on eight entities of three
/// sections: the list fills in the middle of the sixth.
void check_full_list(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for the full list");
    return;
  }
  Material toon{};
  toon.shadingModel = ShadingModel::Toon;
  Material unlit{};
  unlit.shadingModel = ShadingModel::Unlit;
  engine::runtime::MaterialSlotsComponent slots{};
  slots.materialAssetIds[0] = stage.add_material("unit://toon", toon);
  slots.materialAssetIds[1] = stage.add_material("unit://unlit", unlit);
  for (unsigned int i = 0U; i < 8U; ++i) {
    GpuMesh mesh = engine::tests::mesh_variant(i);
    mesh.indexCount = 9U;
    mesh.sectionCount = 3U;
    for (std::uint32_t s = 0U; s < 3U; ++s) {
      mesh.sections[s] = {3U * s, 3U, s};
    }
    const Entity entity =
        stage.add_object(stage.add_mesh("unit://s" + std::to_string(i), mesh));
    static_cast<void>(stage.world->add_material_slots(entity, slots));
  }
  DrawKindScan scan{};
  look(stage, scan, 100U);
  std::vector<DrawKind> found = waiting(scan);
  test.check((found.size() == DrawKindScan::kMaxSamples) && !scan.complete(),
             "a look stops once its list is full");
  look(stage, scan, 100U);
  test.check(waiting(scan) == found, "and stays there until some are taken");
  scan.take(DrawKindScan::kMaxSamples - 1U);
  look(stage, scan, 1U);
  test.check(scan.samples().size() == 3U,
             "then it goes on with the entity whose kinds did not all fit");
  look(stage, scan, 100U);
  const std::vector<DrawKind> rest = waiting(scan);
  test.check(rest.size() == 9U, "and finds the rest");
  // The one sample that was not taken is in both.
  found.insert(found.end(), rest.begin(), rest.end());
  std::sort(found.begin(), found.end());
  found.erase(std::unique(found.begin(), found.end()), found.end());
  test.check(found.size() == 24U, "and no kind is lost");
  look(stage, scan, 8U);
  test.check(scan.complete(), "a full round without a new kind ends it");
}

/// Gives the stage's World the contents of another scene, which draws
/// `meshes`.
void replace_scene(const DrawKindStage &stage,
                   const std::vector<AssetId> &meshes) {
  const std::uint32_t epoch = stage.world->content_epoch();
  stage.world->reset_all_entities();
  stage.world->mark_content_replaced(epoch);
  for (const AssetId mesh : meshes) {
    static_cast<void>(stage.add_object(mesh));
  }
}

void check_replaced_world(TestContext &test) {
  const DrawKindStage stage{};
  if (!stage.ready()) {
    test.fail("a stage for the replaced World");
    return;
  }
  const std::vector<AssetId> meshes = stage.add_variants(3U);
  static_cast<void>(stage.add_object(meshes[0]));
  static_cast<void>(stage.add_object(meshes[1]));
  DrawKindScan scan{};
  look(stage, scan, 2U);
  const DrawKind taken = scan.samples()[0].kind;
  scan.take(1U);
  const DrawKind dropped = scan.samples()[0].kind;
  replace_scene(stage, {meshes[0], meshes[2]});
  look(stage, scan, 2U);
  const std::vector<DrawKind> now = waiting(scan);
  test.check((now.size() == 1U) && (now[0] != taken) && (now[0] != dropped),
             "another scene's kinds are found without the old one's samples, "
             "and a kind already drawn is not drawn again");
  test.check(!scan.complete(), "a new scene starts a new round");
  look(stage, scan, 2U);
  test.check(scan.complete(), "which ends after it");
  scan.take(1U);
  replace_scene(stage, {meshes[1]});
  look(stage, scan, 1U);
  test.check(waiting(scan) == std::vector<DrawKind>{dropped},
             "a kind that was dropped before it was drawn is found again");
}

} // namespace

int main() {
  TestContext test{};
  check_same_kind(test);
  check_other_kinds(test);
  check_empty_world(test);
  check_round(test);
  check_sections(test);
  check_poses(test);
  check_other_components(test);
  check_mirrored(test);
  check_loading_mesh(test);
  check_full_list(test);
  check_replaced_world(test);
  return test.finish("draw_kind_scan");
}
