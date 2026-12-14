// Pins render prep to a mesh's sections: through the production
// pipeline, an entity whose mesh has three sections submits one draw for
// each, naming sections 0, 1 and 2 under one model matrix, and an entity
// whose mesh has one section, as every v1 to v3 mesh does, submits one.
// With material slots, each section draws with its slot's material: slot
// 0 the mesh component's own, slot 1 the material its slot names, and
// slot 2, whose slot names nothing, slot 0's again.

#include "../render_prep_harness.h"
#include "engine/core/job_system.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/mesh_loader.h"
#include "engine/runtime/render_prep_pipeline.h"
#include "engine/runtime/world.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

namespace {

using engine::math::Vec3;
using engine::runtime::Entity;

/// Registers a unit mesh of `sectionCount` equal sections of three
/// indices each under `path`.
engine::content::AssetId
register_sectioned_mesh(engine::renderer::AssetDatabase *database,
                        engine::renderer::GpuMeshRegistry *registry,
                        const char *path, std::uint32_t sectionCount) noexcept {
  engine::renderer::GpuMesh mesh{};
  mesh.vertexCount = 3U;
  mesh.indexCount = 3U * sectionCount;
  for (std::uint32_t s = 0U; s < sectionCount; ++s) {
    mesh.sections[s] = engine::core::MeshAssetSection{3U * s, 3U, s};
  }
  mesh.sectionCount = sectionCount;
  mesh.boundsHalfExtents = Vec3(0.5F, 0.5F, 0.5F);
  const engine::renderer::MeshHandle handle =
      engine::renderer::register_gpu_mesh(registry, mesh);
  const engine::content::AssetId id =
      engine::content::make_asset_id_from_path(path);
  if ((handle == engine::renderer::kInvalidMeshHandle) ||
      !engine::renderer::register_mesh_asset(database, id, path, handle)) {
    return engine::content::kInvalidAssetId;
  }
  return id;
}

Entity add_mesh_entity(engine::runtime::World &world,
                       engine::content::AssetId mesh, float x) noexcept {
  engine::runtime::Transform transform{};
  transform.position = Vec3(x, 0.0F, 0.0F);
  const Entity entity = world.create_scene_object(transform);
  engine::runtime::MeshComponent component{};
  component.meshAssetId = mesh;
  if ((entity == engine::runtime::kInvalidEntity) ||
      !world.add_mesh_component(entity, component)) {
    return engine::runtime::kInvalidEntity;
  }
  return entity;
}

/// The albedo red of `entity`'s draw of `section`, or -1 when it has none.
float drawn_red(const engine::renderer::CommandBufferView &view, Entity entity,
                std::uint8_t section) noexcept {
  for (std::uint32_t i = 0U; i < view.count; ++i) {
    if ((view.data[i].entity == entity.index) &&
        (view.data[i].section == section)) {
      return view.data[i].material.albedo.x;
    }
  }
  return -1.0F;
}

/// The sections of `entity`'s draws, in submission order, and whether
/// they all share one model matrix.
std::vector<std::uint8_t>
drawn_sections(const engine::renderer::CommandBufferView &view, Entity entity,
               bool *oneMatrix) noexcept {
  std::vector<std::uint8_t> sections;
  const engine::renderer::DrawCommand *first = nullptr;
  *oneMatrix = true;
  for (std::uint32_t i = 0U; i < view.count; ++i) {
    const engine::renderer::DrawCommand &command = view.data[i];
    if (command.entity != entity.index) {
      continue;
    }
    sections.push_back(command.section);
    if (first == nullptr) {
      first = &command;
    } else if (std::memcmp(&first->modelMatrix, &command.modelMatrix,
                           sizeof(command.modelMatrix)) != 0) {
      *oneMatrix = false;
    }
  }
  return sections;
}

} // namespace

/// Runs this executable or test program.
int main() {
  std::unique_ptr<engine::runtime::World> world(new (std::nothrow)
                                                    engine::runtime::World());
  std::unique_ptr<engine::renderer::AssetDatabase> assetDatabase(
      new (std::nothrow) engine::renderer::AssetDatabase());
  std::unique_ptr<engine::renderer::GpuMeshRegistry> meshRegistry(
      new (std::nothrow) engine::renderer::GpuMeshRegistry());
  std::unique_ptr<engine::renderer::CommandBufferBuilder> commandBuffer(
      new (std::nothrow) engine::renderer::CommandBufferBuilder());
  std::unique_ptr<engine::runtime::RenderPrepPipelineContext> prepContext(
      new (std::nothrow) engine::runtime::RenderPrepPipelineContext());
  if ((world == nullptr) || (assetDatabase == nullptr) ||
      (meshRegistry == nullptr) || (commandBuffer == nullptr) ||
      (prepContext == nullptr)) {
    return 1;
  }
  engine::renderer::clear_asset_database(assetDatabase.get());
  const engine::content::AssetId three =
      register_sectioned_mesh(assetDatabase.get(), meshRegistry.get(),
                              "integration://sections-three.mesh", 3U);
  const engine::content::AssetId one =
      register_sectioned_mesh(assetDatabase.get(), meshRegistry.get(),
                              "integration://sections-one.mesh", 1U);
  const Entity sectioned = add_mesh_entity(*world, three, -1.0F);
  const Entity single = add_mesh_entity(*world, one, 1.0F);
  // A second entity of the three-section mesh whose slot 1 names a red
  // material; its own albedo, slot 0's, is grey.
  const Entity slotted = add_mesh_entity(*world, three, 0.0F);
  engine::renderer::Material red{};
  red.albedo = Vec3(0.9F, 0.1F, 0.1F);
  const engine::content::AssetId redId =
      engine::content::make_asset_id_from_path("integration://red.mat");
  engine::runtime::MeshComponent grey{};
  engine::runtime::MaterialSlotsComponent slots{};
  slots.materialAssetIds[0] = redId;
  if (!engine::renderer::register_material_asset(
          assetDatabase.get(), redId, "integration://red.mat", red) ||
      !world->get_mesh_component(slotted, &grey) ||
      !world->add_material_slots(slotted, slots)) {
    return 2;
  }
  if ((three == engine::content::kInvalidAssetId) ||
      (one == engine::content::kInvalidAssetId) ||
      (sectioned == engine::runtime::kInvalidEntity) ||
      (single == engine::runtime::kInvalidEntity)) {
    return 2;
  }

  if (!engine::core::initialize_job_system(0U)) {
    return 3;
  }
  engine::renderer::CameraState camera{};
  camera.position = Vec3(0.0F, 0.0F, 10.0F);
  camera.target = Vec3(0.0F, 0.0F, 0.0F);
  const bool prepared = engine::tests::run_render_prep(
      world.get(), prepContext.get(), commandBuffer.get(), assetDatabase.get(),
      meshRegistry.get(), engine::runtime::make_render_prep_view(camera, 1.0F));
  engine::core::shutdown_job_system();
  if (!prepared) {
    return 4;
  }

  const engine::renderer::CommandBufferView view = commandBuffer->view();
  bool oneMatrix = false;
  const std::vector<std::uint8_t> sections =
      drawn_sections(view, sectioned, &oneMatrix);
  int result = 0;
  if ((sections != std::vector<std::uint8_t>{0U, 1U, 2U}) || !oneMatrix) {
    std::fprintf(stderr,
                 "FAIL: a mesh of three sections drew %zu draws, not one "
                 "per section under one matrix\n",
                 sections.size());
    result = 10;
  }
  const float own = grey.albedo.x;
  if ((drawn_red(view, slotted, 0U) != own) ||
      (drawn_red(view, slotted, 1U) != 0.9F) ||
      (drawn_red(view, slotted, 2U) != own)) {
    std::fprintf(stderr,
                 "FAIL: sections drew with red %.2f, %.2f, %.2f; slot 1 "
                 "names red 0.90 and the others draw with %.2f\n",
                 static_cast<double>(drawn_red(view, slotted, 0U)),
                 static_cast<double>(drawn_red(view, slotted, 1U)),
                 static_cast<double>(drawn_red(view, slotted, 2U)),
                 static_cast<double>(own));
    result = 12;
  }
  bool singleMatrix = false;
  if (drawn_sections(view, single, &singleMatrix) !=
      std::vector<std::uint8_t>{0U}) {
    std::fprintf(stderr, "FAIL: a mesh of one section did not draw once\n");
    result = 11;
  }
  return result;
}
