// Verifies the world-transform history behind fixed-step render
// interpolation: begin_update_phase snapshots the composed world matrix
// exactly, a turned child's under a stretched parent included, entries
// invalidate on clear and re-snapshot, and entities without a current-epoch
// snapshot report none.

#include <cstdio>
#include <memory>
#include <new>

#include "engine/math/transform.h"
#include "engine/runtime/world.h"

namespace {

using engine::math::Mat4;
using engine::math::Quat;
using engine::math::Vec3;
using engine::runtime::Transform;
using engine::runtime::World;

/// Runs one propagation pass so composed world transforms are current.
void propagate(World &world) {
  world.begin_render_prep_phase();
  world.end_frame_phase();
}

/// Whether two matrices hold the same values, element for element.
bool same_matrix(const Mat4 &lhs, const Mat4 &rhs) {
  for (int column = 0; column < 4; ++column) {
    const engine::math::Vec4 &a = lhs.columns[column];
    const engine::math::Vec4 &b = rhs.columns[column];
    if ((a.x != b.x) || (a.y != b.y) || (a.z != b.z) || (a.w != b.w)) {
      return false;
    }
  }
  return true;
}

/// EXPECTATION: after moving an entity from P1 to P2 across one snapshot,
/// the history returns exactly the matrix of P1 (position, rotation, and
/// scale) while the composed world transform holds P2.
int check_snapshot_captures_previous_step() {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 1;
  }
  world->end_frame_phase();

  const auto entity = world->create_scene_object();
  Transform t{};
  t.position = Vec3(1.0F, 2.0F, 3.0F);
  t.rotation = Quat(0.0F, 0.70710678F, 0.0F, 0.70710678F);
  t.scale = Vec3(2.0F, 2.0F, 2.0F);
  if (!world->add_transform(entity, t)) {
    std::puts("add_transform P1 failed");
    return 1;
  }
  propagate(*world);
  const Mat4 first = engine::math::compose_trs(t.position, t.rotation, t.scale);

  world->begin_update_phase();
  world->end_frame_phase();

  t.position = Vec3(4.0F, 5.0F, 6.0F);
  if (!world->add_transform(entity, t)) {
    std::puts("add_transform P2 failed");
    return 1;
  }
  propagate(*world);

  const Mat4 *previous = world->get_previous_world_matrix(entity);
  if (previous == nullptr) {
    std::puts("previous matrix missing after snapshot");
    return 1;
  }
  if (!same_matrix(*previous, first)) {
    std::puts("previous position, rotation or scale mismatch");
    return 1;
  }

  const engine::runtime::WorldTransform *current =
      world->get_world_transform_read_ptr(entity);
  if ((current == nullptr) || (current->position.x != 4.0F)) {
    std::puts("current world transform mismatch");
    return 1;
  }
  return 0;
}

/// EXPECTATION: the history of a child turned under a stretched parent is the
/// matrix the scene composed for it, which no position, rotation and scale
/// make up.
int check_snapshot_keeps_a_sheared_child() {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 1;
  }
  world->end_frame_phase();

  const auto parent = world->create_scene_object();
  Transform stretched{};
  stretched.scale = Vec3(3.0F, 1.0F, 1.0F);
  const auto child = world->create_scene_object();
  Transform turned{};
  turned.rotation = Quat(0.0F, 0.38268343F, 0.0F, 0.92387953F);
  turned.parentId = world->persistent_id(parent);
  if (!world->add_transform(parent, stretched) ||
      !world->add_transform(child, turned)) {
    std::puts("adding the parent and its child failed");
    return 1;
  }
  propagate(*world);
  const engine::runtime::WorldTransform *composed =
      world->get_world_transform_read_ptr(child);
  if (composed == nullptr) {
    return 1;
  }
  const Mat4 before = composed->matrix;
  if (same_matrix(before, engine::math::compose_trs(composed->position,
                                                    composed->rotation,
                                                    composed->scale))) {
    std::puts("the child is not sheared, so it proves nothing");
    return 1;
  }

  world->begin_update_phase();
  world->end_frame_phase();
  turned.position = Vec3(0.0F, 5.0F, 0.0F);
  if (!world->add_transform(child, turned)) {
    return 1;
  }
  propagate(*world);

  const Mat4 *previous = world->get_previous_world_matrix(child);
  if ((previous == nullptr) || !same_matrix(*previous, before)) {
    std::puts("a sheared child's previous matrix mismatch");
    return 1;
  }
  return 0;
}

/// EXPECTATION: before any snapshot the history reports none; a clear
/// invalidates existing entries; the next snapshot revalidates with the
/// newer pose.
int check_history_validity_lifecycle() {
  std::unique_ptr<World> world(new (std::nothrow) World());
  if (world == nullptr) {
    return 1;
  }
  world->end_frame_phase();

  const auto entity = world->create_scene_object();
  Transform t{};
  t.position = Vec3(1.0F, 0.0F, 0.0F);
  if (!world->add_transform(entity, t)) {
    return 1;
  }
  propagate(*world);

  if (world->get_previous_world_matrix(entity) != nullptr) {
    std::puts("history valid before any snapshot");
    return 1;
  }

  world->begin_update_phase();
  world->end_frame_phase();
  if (world->get_previous_world_matrix(entity) == nullptr) {
    std::puts("history missing after snapshot");
    return 1;
  }

  world->clear_world_transform_history();
  if (world->get_previous_world_matrix(entity) != nullptr) {
    std::puts("history survived a clear");
    return 1;
  }

  t.position = Vec3(9.0F, 0.0F, 0.0F);
  if (!world->add_transform(entity, t)) {
    return 1;
  }
  propagate(*world);
  world->begin_update_phase();
  world->end_frame_phase();
  const Mat4 *renewed = world->get_previous_world_matrix(entity);
  if ((renewed == nullptr) || (renewed->columns[3].x != 9.0F)) {
    std::puts("re-snapshot did not capture the newer pose");
    return 1;
  }
  return 0;
}

} // namespace

/// Runs this executable or test program.
int main() {
  int result = check_snapshot_captures_previous_step();
  if (result != 0) {
    return result;
  }
  result = check_snapshot_keeps_a_sheared_child();
  if (result != 0) {
    return result;
  }
  return check_history_validity_lifecycle();
}
