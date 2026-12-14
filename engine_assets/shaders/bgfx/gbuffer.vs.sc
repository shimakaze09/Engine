$input a_position, a_normal, a_texcoord0, a_texcoord1, a_color0
$output v_worldpos, v_normal, v_texcoord0, v_texcoord1, v_color0

// G-buffer vertex stage: the
// non-instanced, non-skinned path incl. foliage wind. Instanced and
// SKINNED variants land with the instancing and skinning units (the
// flush gates both on this backend until then). Scalar GL uniforms
// become vec4 read through .x.

#include <bgfx_shader.sh>

uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProjection;
uniform mat3 uNormalMatrix;
uniform vec4 uTime;                 // .x: seconds
uniform vec4 uFoliageWindStrength;  // .x
uniform vec4 uFoliageWindFrequency; // .x
uniform vec4 uFoliagePhase;         // .x
uniform vec4 uMeshStreams; // .x: the mesh carries vertex colours,
                            // .y: a second UV set

void main() {
    vec4 worldPos = mul(uModel, vec4(a_position, 1.0));
    float windStrength = uFoliageWindStrength.x;
    if (windStrength > 0.0) {
        float heightFactor = clamp(a_position.y * 2.0, 0.0, 1.0);
        float bend = heightFactor * heightFactor;
        float waveArg = ((worldPos.x + worldPos.z) *
                         uFoliageWindFrequency.x) +
                        uTime.x + uFoliagePhase.x;
        float sway = sin(waveArg) * windStrength * bend;
        worldPos.x += sway;
        worldPos.z += cos(waveArg * 0.73) * windStrength * 0.35 * bend;
    }
    v_worldpos = worldPos.xyz;
    v_normal = normalize(mul(uNormalMatrix, a_normal));
    v_texcoord0 = a_texcoord0;
    // A mesh with one UV set has no stream behind a_texcoord1, so a
    // texture asking for the second samples the first.
    v_texcoord1 = (uMeshStreams.y != 0.0) ? a_texcoord1 : a_texcoord0;
    // A mesh without colours has no stream behind a_color0, so the
    // backend reads other vertex data there; it multiplies as white.
    v_color0 = (uMeshStreams.x != 0.0) ? a_color0 : vec4_splat(1.0);
    gl_Position = mul(uProjection, mul(uView, worldPos));
}
