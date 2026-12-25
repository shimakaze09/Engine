// Where a shadow caster's vertex lies in the world, shared by every shadow
// stage that draws one caster a draw (shadow_depth.vs.sc,
// shadow_depth_point.vs.sc and their SKINNED and MASKED siblings). It takes
// the wind the lit passes give the caster, so that a plant's shadow sways with
// the plant.

#ifndef ENGINE_SHADOW_VERTEX_SH
#define ENGINE_SHADOW_VERTEX_SH

#include "foliage_sway.sh"

uniform mat4 u_lightViewProjection;
uniform mat4 u_modelMatrix; // not u_model, which bgfx reserves
// .x the wind's strength (0 for anything but a swaying plant), .y its
// frequency, .z the time in seconds with the plant's phase added.
uniform vec4 u_casterWind;

// `local`, a place of the caster as it is posed, in the world. `restY` is the
// vertex's height in the rest pose, which the wind bends it by.
vec4 caster_world(vec3 local, float restY) {
    return foliage_sway(mul(u_modelMatrix, vec4(local, 1.0)), restY,
                        u_casterWind.x, u_casterWind.y, u_casterWind.z);
}

#endif // ENGINE_SHADOW_VERTEX_SH
