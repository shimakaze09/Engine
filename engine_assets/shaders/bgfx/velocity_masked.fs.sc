$input v_velocityCurrent, v_velocityPrevious, v_texcoord0

// MASKED velocity pass fragment stage: velocity.fs.sc for an alpha-mask
// surface, which first discards where the material's opacity mask is
// under its cutoff, as the shadow casters' MASKED stage does, so a
// cut-out keeps the velocity of what is seen through it.
//
// Samplers: the scene depth 0 (velocity.sh), the opacity mask 1.

#include <bgfx_shader.sh>
#include "velocity.sh"

SAMPLER2D(s_velocityMask, 1);
uniform vec4 u_alphaCutoff; // .x
uniform vec4 u_uvTiling;    // .xy
uniform vec4 u_uvOffset;    // .xy

void main() {
    vec2 uv = v_texcoord0 * u_uvTiling.xy + u_uvOffset.xy;
    if (texture2D(s_velocityMask, uv).r < u_alphaCutoff.x) {
        discard;
    }
    gl_FragColor = velocity_of(gl_FragCoord, v_velocityCurrent,
                               v_velocityPrevious);
}
