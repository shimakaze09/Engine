// Declares how Post Process Volumes finish a view: whether a volume is
// valid, the weight it gives a camera standing where it does, and how one
// view's finishing settings blend over another's. CameraPostProfiles runs
// these over the World's volumes each frame (camera_post_profiles.h).

#pragma once

#include "engine/math/mat4.h"
#include "engine/math/vec3.h"
#include "engine/renderer/view_post.h"
#include "engine/runtime/world_component_types.h"

namespace engine::runtime {

/// True when every extent and the blend distance are finite and at least
/// 0, the weight lies in [0, 1] and the priority is finite. NaN fails.
bool post_volume_is_valid(const PostVolumeComponent &volume) noexcept;

/// The weight `volume`, placed by the world matrix `placement` (its
/// columns the box's axes, scaled, and its centre), gives a camera at
/// `position`: its full weight inside the box or for a global volume;
/// past the box, its weight times one less the distance outside over the
/// blend distance, so it falls to none blendDistance metres out; none
/// further, and none past a hard edge. Distance is measured along the
/// box's own axes, so a rotated or scaled box blends as it is placed.
/// Cannot fail.
float post_volume_weight(const PostVolumeComponent &volume,
                         const math::Mat4 &placement,
                         const math::Vec3 &position) noexcept;

/// `over` applied over `under` by `weight` in [0, 1]: the exposure
/// blends in stops (its logarithm), the grade's strength and the depth of
/// field's and motion blur's settings linearly. A grade only one side has
/// fades in or out by its strength. What cannot blend in one pass takes
/// `over`'s from half its weight on: the display transform, an effect
/// only one side turns on, and a grade both sides have with different
/// LUTs. Cannot fail.
renderer::ViewPostSettings
blend_view_post(const renderer::ViewPostSettings &under,
                const renderer::ViewPostSettings &over, float weight) noexcept;

} // namespace engine::runtime
