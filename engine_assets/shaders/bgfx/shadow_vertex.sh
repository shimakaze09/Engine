// Where a shadow caster's vertex lies in the world, shared by every shadow
// stage that draws one caster a draw (shadow_depth.vs.sc,
// shadow_depth_point.vs.sc and their SKINNED and MASKED siblings).

#ifndef ENGINE_SHADOW_VERTEX_SH
#define ENGINE_SHADOW_VERTEX_SH

uniform mat4 u_lightViewProjection;
uniform mat4 u_modelMatrix; // not u_model, which bgfx reserves

// `local`, a place of the caster as it is posed, in the world.
vec4 caster_world(vec3 local) {
    return mul(u_modelMatrix, vec4(local, 1.0));
}

#endif // ENGINE_SHADOW_VERTEX_SH
