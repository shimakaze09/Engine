// Implements the reflection probe's instance-set culls declared in
// offscreen_instance_sets.h, apart from the capture's so the offscreen
// draw links without the instance-set pass's uploads. The flush hands it
// to the probe bake as OffscreenSceneInputs::recordProbeSets.

#include "offscreen_instance_sets.h"

#include "command_buffer_flush_internal.h"
#include "forward_programs.h"
#include "instance_set_pass.h"

#include "engine/math/frustum.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/instance_set.h"

namespace engine::renderer {

namespace {

/// The six inward planes of the axis-aligned cube of half-size `reach`
/// around `center`, in the frustum's left, right, bottom, top, near, far
/// order; a plane keeps the points p with dot(normal, p) + d >= 0.
math::Frustum cube_frustum(const math::Vec3 &center, float reach) noexcept {
  math::Frustum frustum{};
  const float coordinates[3] = {center.x, center.y, center.z};
  for (int axis = 0; axis < 3; ++axis) {
    math::Vec3 normal(0.0F, 0.0F, 0.0F);
    (axis == 0 ? normal.x : (axis == 1 ? normal.y : normal.z)) = 1.0F;
    math::Plane &low = frustum.planes[axis * 2];
    math::Plane &high = frustum.planes[(axis * 2) + 1];
    low.normal = normal;
    low.d = reach - coordinates[axis];
    high.normal = math::Vec3(-normal.x, -normal.y, -normal.z);
    high.d = reach + coordinates[axis];
  }
  return frustum;
}

} // namespace

std::uint32_t record_probe_instance_sets(const OffscreenSceneInputs &inputs,
                                         const math::Vec3 &center, float reach,
                                         std::uint32_t layers) noexcept {
  return ((inputs.sets != nullptr) && (inputs.setList != nullptr) &&
          record_instance_set_probe_view(inputs.dev, inputs.registry,
                                         *inputs.sets, *inputs.setList, layers,
                                         cube_frustum(center, reach)))
             ? kInstanceSetProbeView
             : 0U;
}

void attach_probe_draws(BackendState &backend, const RenderViewDesc &view,
                        OffscreenSceneInputs *inputs) noexcept {
  inputs->programs = engine_forward_programs(backend);
  if (renderer_draws_instance_sets()) {
    inputs->sets = engine_instance_sets(backend);
    inputs->setList = view.instanceSets;
    inputs->recordProbeSets = &record_probe_instance_sets;
  }
}

} // namespace engine::renderer
