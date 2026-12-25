$input a_position, a_normal, a_texcoord0, a_texcoord1, a_color0, a_indices, a_weight
$output v_worldpos, v_normal, v_texcoord0, v_texcoord1, v_color0

// SKINNED G-buffer vertex stage: posed from the uBones palette
// (skinning.sh), then the shared non-instanced path incl. foliage wind.
// Cooked as gbuffer.vert's SKINNED variant; shaderc cannot guard $input
// lines, hence the separate source.

#include <bgfx_shader.sh>
#include "foliage_sway.sh"
#include "skinning.sh"

uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProjection;
uniform mat3 uNormalMatrix;
uniform vec4 uTime;                 // .x: seconds
uniform vec4 uFoliageWindStrength;  // .x
uniform vec4 uFoliageWindFrequency; // .x
uniform vec4 uFoliagePhase;         // .x
uniform mat4 uBones[SKIN_PALETTE_JOINTS];
uniform vec4 uMeshStreams; // .x: the mesh carries vertex colours,
                            // .y: a second UV set

void main() {
    mat4 skin = SKIN_MATRIX(uBones);
    vec3 localPosition = skinned(skin, a_weight, vec4(a_position, 1.0));
    vec3 localNormal = skinned(skin, a_weight, vec4(a_normal, 0.0));
    vec4 worldPos = mul(uModel, vec4(localPosition, 1.0));
    worldPos = foliage_sway(worldPos, a_position.y, uFoliageWindStrength.x,
                            uFoliageWindFrequency.x, uTime.x + uFoliagePhase.x);
    v_worldpos = worldPos.xyz;
    v_normal = normalize(mul(uNormalMatrix, localNormal));
    v_texcoord0 = a_texcoord0;
    // A mesh with one UV set has no stream behind a_texcoord1, so a
    // texture asking for the second samples the first.
    v_texcoord1 = (uMeshStreams.y != 0.0) ? a_texcoord1 : a_texcoord0;
    // A mesh without colours has no stream behind a_color0, so the
    // backend reads other vertex data there; it multiplies as white.
    v_color0 = (uMeshStreams.x != 0.0) ? a_color0 : vec4_splat(1.0);
    gl_Position = mul(uProjection, mul(uView, worldPos));
}
