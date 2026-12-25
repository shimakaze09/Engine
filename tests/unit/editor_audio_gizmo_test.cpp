// Verifies the Scene view's Audio Source gizmo. A spatial source's radii
// are its Min Distance and where the mixer's model has it at a tenth of
// full gain (8 m at rolloff 1: 8 + (80 - 8) / 1 = 80 m, exact in float); no
// rolloff draws no outer sphere. Drawn, a spatial source queues both
// spheres about its entity's composed world position, a parented one
// included; a flat source queues one marker; an entity with no source
// queues nothing.

#include "editor_audio_gizmo.h"

#include "engine/core/debug_draw.h"
#include "engine/runtime/world.h"

#include "../test_harness.h"

#include <array>
#include <memory>
#include <new>

namespace {

using engine::editor::AudioSourceGizmoRadii;
using engine::math::Vec3;
using engine::runtime::AudioSourceComponent;

void check_radii(engine::tests::TestContext &t) noexcept {
  AudioSourceComponent source{};
  const AudioSourceGizmoRadii radii =
      engine::editor::audio_source_gizmo_radii(source);
  t.check((radii.fullVolume == 8.0F) && (radii.falloff == 80.0F),
          "the default source reaches a tenth of its gain at 80 m");
  source.minDistance = 2.0F;
  source.rolloff = 0.5F;
  // 2 + (20 - 2) / 0.5 = 38.
  t.check(engine::editor::audio_source_gizmo_radii(source).falloff == 38.0F,
          "a gentler rolloff fades farther out");
  source.rolloff = 0.0F;
  t.check(engine::editor::audio_source_gizmo_radii(source).falloff == 0.0F,
          "a source with no rolloff has no falloff sphere");
}

/// The spheres queued since the last tick.
std::size_t queued_spheres(std::array<engine::core::DebugSphere, 8> &out) {
  return engine::core::debug_draw_get_spheres(out.data(), out.size());
}

void check_draw(engine::tests::TestContext &t,
                engine::runtime::World &world) noexcept {
  engine::runtime::Transform parentTransform{};
  parentTransform.position = Vec3(10.0F, 0.0F, 0.0F);
  const engine::runtime::Entity parent =
      world.create_scene_object(parentTransform);
  engine::runtime::Transform childTransform{};
  childTransform.position = Vec3(1.0F, 2.0F, 3.0F);
  childTransform.parentId = world.persistent_id(parent);
  const engine::runtime::Entity spatial =
      world.create_scene_object(childTransform);
  const engine::runtime::Entity flat = world.create_scene_object();
  AudioSourceComponent flatSource{};
  flatSource.spatial = false;
  t.check(world.add_audio_source(spatial, AudioSourceComponent{}) &&
              world.add_audio_source(flat, flatSource),
          "add the sources");
  // One step's phases, as the frame runs them, compose the child's world
  // pose under its parent.
  world.begin_update_phase();
  static_cast<void>(world.update_transforms_range(0U, world.transform_count()));
  world.commit_update_phase();
  world.end_update_phase();

  std::array<engine::core::DebugSphere, 8> spheres{};
  engine::core::debug_draw_tick();
  engine::editor::draw_audio_source_gizmo(world, spatial, 1.0F);
  t.check((queued_spheres(spheres) == 2U) && (spheres[0].radius == 8.0F) &&
              (spheres[1].radius == 80.0F) &&
              (spheres[0].center.x == 11.0F) &&
              (spheres[0].center.y == 2.0F) &&
              (spheres[0].center.z == 3.0F) &&
              (spheres[1].center.x == 11.0F),
          "a spatial source queues both spheres about its world position");
  engine::core::debug_draw_tick();
  engine::editor::draw_audio_source_gizmo(world, flat, 1.0F);
  t.check((queued_spheres(spheres) == 1U) && (spheres[0].radius == 0.2F),
          "a flat source queues a marker");
  engine::core::debug_draw_tick();
  engine::editor::draw_audio_source_gizmo(world, parent, 1.0F);
  t.check(queued_spheres(spheres) == 0U,
          "an entity with no source queues nothing");
}

} // namespace

int main() {
  engine::tests::TestContext t;
  check_radii(t);
  std::unique_ptr<engine::runtime::World> world(
      new (std::nothrow) engine::runtime::World());
  if ((world == nullptr) || !engine::core::initialize_debug_draw()) {
    return 98;
  }
  check_draw(t, *world);
  engine::core::shutdown_debug_draw();
  return t.finish("editor_audio_gizmo");
}
