// The velocity pass's vertex work, shared by its four vertex stages
// (velocity.vs.sc and its SKINNED and MASKED siblings): where a draw's
// vertex lies in the world this frame and the previous one. Each frame
// takes its own model matrix and, for foliage, the wind sway at its own
// time, so a swaying instance carries the sway's motion as a moved one
// carries its model matrix's.

#include "foliage_sway.sh"

uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProjection;
// The model matrix the view drew the draw with a frame before.
uniform mat4 u_velocityPreviousModel;
// This frame's and the previous frame's unjittered view-projection.
uniform mat4 u_velocityViewProjection;
uniform mat4 u_velocityPreviousViewProjection;
// .x the wind strength (0 for anything but swaying foliage), .y its
// frequency, .z the instance's phase.
uniform vec4 u_velocityFoliage;
// .x this frame's time, .y the previous frame's, in seconds.
uniform vec4 u_velocityTime;

// The vertex `local`, whose object-space height is `localY`, in the world
// under `model` at `time`.
vec4 velocity_world(mat4 model, vec4 local, float localY, float time) {
    return foliage_sway(mul(model, local), localY, u_velocityFoliage.x,
                        u_velocityFoliage.y, time + u_velocityFoliage.z);
}
