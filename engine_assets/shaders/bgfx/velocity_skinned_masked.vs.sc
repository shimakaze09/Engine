$input a_position, a_texcoord0, a_indices, a_weight
$output v_velocityCurrent, v_velocityPrevious, v_texcoord0

// SKINNED MASKED velocity vertex stage: velocity_skinned.vs.sc, plus the
// texture coordinate the fragment stage tests the opacity mask at. As
// that stage: velocity.vs.sc after four-joint
// linear-blend skinning from this frame's palette, which the previous
// position takes too, so a posed mesh carries the motion of its model
// matrix and not yet its pose's. Separate source because shaderc cannot
// guard $input lines.

#include <bgfx_shader.sh>

uniform mat4 uModel;
uniform mat4 uView;
uniform mat4 uProjection;
uniform mat4 u_velocityCurrent;
uniform mat4 u_velocityPrevious;
uniform mat4 u_velocityBones[128];

void main() {
    vec4 local = vec4(a_position, 1.0);
    float weightSum = dot(a_weight, vec4_splat(1.0));
    if (weightSum > 0.0) {
        mat4 skin = a_weight.x * u_velocityBones[int(a_indices.x)] +
                    a_weight.y * u_velocityBones[int(a_indices.y)] +
                    a_weight.z * u_velocityBones[int(a_indices.z)] +
                    a_weight.w * u_velocityBones[int(a_indices.w)];
        local = vec4(mul(skin, local).xyz, 1.0);
    }
    gl_Position = mul(uProjection, mul(uView, mul(uModel, local)));
    v_velocityCurrent = mul(u_velocityCurrent, local);
    v_velocityPrevious = mul(u_velocityPrevious, local);
    v_texcoord0 = a_texcoord0;
}
