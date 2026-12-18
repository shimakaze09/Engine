$input a_position, a_normal, a_texcoord0, a_texcoord1, a_color0
$output v_worldpos, v_normal, v_texcoord0, v_texcoord1, v_color0

// Forward PBR vertex stage of a GPU instance set, for the views drawn
// forward (scene captures): each draw instance is
// the set instance the view's list names (instance_list_fetch.sh), its
// model columns and its foliage phase (parameters .x) read from the set.
// The normal matrix is the cofactor/determinant inverse-transpose, as in
// pbr_instanced.vs.sc. Shares pbr.fs.sc's INSTANCED variant; a separate
// source because shaderc cannot guard $input lines.

// bgfx_compute.sh, which includes bgfx_shader.sh, declares the buffer
// macros the list is read with.
#include <bgfx_compute.sh>
#define INSTANCE_LIST_FORWARD_UNITS
#include "instance_list_fetch.sh"
#include "foliage_sway.sh"

uniform mat4 u_viewProjection;
uniform vec4 u_time;                 // .x: seconds
uniform vec4 uFoliageWindStrength;   // .x
uniform vec4 uFoliageWindFrequency;  // .x
uniform vec4 uMeshStreams; // .x: the mesh carries vertex colours,
                            // .y: a second UV set

void main() {
    uint index = listed_instance(uint(gl_InstanceID));
    mat4 model = listed_instance_model(index);
    vec4 params = listed_instance_column(index, 4u);
    vec3 c0 = listed_instance_column(index, 0u).xyz;
    vec3 c1 = listed_instance_column(index, 1u).xyz;
    vec3 c2 = listed_instance_column(index, 2u).xyz;
    vec3 cof0 = cross(c1, c2);
    vec3 cof1 = cross(c2, c0);
    vec3 cof2 = cross(c0, c1);
    float det = dot(c0, cof0);
    float invDet = 1.0 / ((abs(det) > 1e-8) ? det : 1e-8);
    vec3 n = (a_normal.x * cof0 + a_normal.y * cof1 + a_normal.z * cof2) *
             invDet;

    vec4 worldPos = mul(model, vec4(a_position, 1.0));
    worldPos = foliage_sway(worldPos, a_position.y, uFoliageWindStrength.x,
                            uFoliageWindFrequency.x, u_time.x + params.x);
    v_worldpos = worldPos.xyz;
    v_normal = normalize(n);
    v_texcoord0 = a_texcoord0;
    // A mesh with one UV set has no stream behind a_texcoord1, so a
    // texture asking for the second samples the first.
    v_texcoord1 = (uMeshStreams.y != 0.0) ? a_texcoord1 : a_texcoord0;
    // A mesh without colours has no stream behind a_color0, so the
    // backend reads other vertex data there; it multiplies as white.
    v_color0 = (uMeshStreams.x != 0.0) ? a_color0 : vec4_splat(1.0);
    gl_Position = mul(u_viewProjection, worldPos);
}
