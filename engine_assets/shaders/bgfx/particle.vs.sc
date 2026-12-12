$input a_position, i_data0, i_data1, i_data2
$output v_color0, v_texcoord0, v_particle

// Particle billboard vertex stage: each instance (the particle pass's
// ParticleInstance stream) is a camera-facing quad around its world
// position, i_data0.w wide, turned by i_data2.x radians in the view plane.
// The quad's corners are a_position.xy in [-0.5, 0.5]. v_texcoord0 picks
// the instance's cell (i_data2.y) of a sheet uParticleBatch.zw cells
// across and down, row-major from the top left; v_particle carries the
// corner (scaled to [-1, 1]) for the round default dot and the eye depth
// for soft particles.

#include <bgfx_shader.sh>

uniform mat4 uViewProjection;
uniform vec4 uParticleRight;   // .xyz camera right, world space
uniform vec4 uParticleUp;      // .xyz camera up
uniform vec4 uParticleEye;     // .xyz camera position
uniform vec4 uParticleForward; // .xyz camera forward
uniform vec4 uParticleBatch;   // .x softness, .y depth bound, .zw sheet

void main() {
    vec2 corner = a_position.xy;
    float c = cos(i_data2.x);
    float s = sin(i_data2.x);
    vec2 turned = vec2(corner.x * c - corner.y * s,
                       corner.x * s + corner.y * c) * i_data0.w;
    vec3 world = i_data0.xyz + uParticleRight.xyz * turned.x +
                 uParticleUp.xyz * turned.y;
    gl_Position = mul(uViewProjection, vec4(world, 1.0));

    float columns = max(uParticleBatch.z, 1.0);
    float rows = max(uParticleBatch.w, 1.0);
    float column = mod(i_data2.y, columns);
    float row = floor(i_data2.y / columns);
    vec2 cell = vec2(corner.x + 0.5, 0.5 - corner.y);
    v_texcoord0 = vec2((column + cell.x) / columns, (row + cell.y) / rows);
    v_color0 = i_data1;
    v_particle = vec4(corner * 2.0,
                      dot(world - uParticleEye.xyz, uParticleForward.xyz),
                      0.0);
}
