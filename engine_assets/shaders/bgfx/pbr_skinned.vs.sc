$input a_position, a_normal, a_texcoord0, a_texcoord1, a_color0, a_indices, a_weight
$output v_worldpos, v_normal, v_texcoord0, v_texcoord1, v_color0

// SKINNED forward vertex stage: posed from the u_bones palette (skinning.sh),
// then pbr.vs.sc's non-instanced path incl. foliage wind. Cooked as pbr.vert's
// SKINNED variant and linked to every shading model's fragment, so a Toon,
// Unlit or transparent skinned surface is posed as the G-buffer and shadow
// passes pose it; shaderc cannot guard $input lines, hence the separate
// source. The palette has its own name rather than the G-buffer's uBones so
// the two passes' upload caches never describe each other's value.

#include <bgfx_shader.sh>
#include "foliage_sway.sh"
#include "skinning.sh"

uniform mat4 u_modelMatrix;
uniform mat4 u_mvp;
uniform mat4 u_viewProjection;
uniform mat3 u_normalMatrix;
uniform vec4 u_time;                 // .x: seconds
uniform vec4 uFoliageWindStrength;   // .x
uniform vec4 uFoliageWindFrequency;  // .x
uniform vec4 uFoliagePhase;          // .x
uniform mat4 u_bones[SKIN_PALETTE_JOINTS];
uniform vec4 uMeshStreams; // .x: the mesh carries vertex colours,
                            // .y: a second UV set

void main() {
    mat4 skin = SKIN_MATRIX(u_bones);
    vec3 localPosition = skinned(skin, a_weight, vec4(a_position, 1.0));
    vec3 localNormal = skinned(skin, a_weight, vec4(a_normal, 0.0));
    vec4 worldPos = mul(u_modelMatrix, vec4(localPosition, 1.0));
    worldPos = foliage_sway(worldPos, a_position.y, uFoliageWindStrength.x,
                            uFoliageWindFrequency.x, u_time.x + uFoliagePhase.x);
    v_worldpos = worldPos.xyz;
    v_normal = normalize(mul(u_normalMatrix, localNormal));
    v_texcoord0 = a_texcoord0;
    // A mesh with one UV set has no stream behind a_texcoord1, so a
    // texture asking for the second samples the first.
    v_texcoord1 = (uMeshStreams.y != 0.0) ? a_texcoord1 : a_texcoord0;
    // A mesh without colours has no stream behind a_color0, so the
    // backend reads other vertex data there; it multiplies as white.
    v_color0 = (uMeshStreams.x != 0.0) ? a_color0 : vec4_splat(1.0);
    gl_Position = (uFoliageWindStrength.x > 0.0)
        ? mul(u_viewProjection, worldPos)
        : mul(u_mvp, vec4(localPosition, 1.0));
}
