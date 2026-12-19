$input v_texcoord0

// Depth-of-field composite, at full resolution: each pixel takes the
// gathered bokeh as far as its own circle of confusion blurs it, past
// half a pixel and fully at a pixel and a half, and as far as a nearer
// blurred object covers it. Samplers: image 0, depth 1, bokeh 2.

#include <bgfx_shader.sh>
#include "hdr_guard.sh"
#include "dof_common.sh"

SAMPLER2D(u_dofSource, 0);
SAMPLER2D(u_dofDepth, 1);
SAMPLER2D(u_dofBokeh, 2);

void main() {
    vec2 uv = v_texcoord0;
    vec3 sharp = finite_hdr(texture2DLod(u_dofSource, uv, 0.0).rgb);
    vec4 bokeh = texture2DLod(u_dofBokeh, uv, 0.0);
    float coc = circle_of_confusion(uv, texture2DLod(u_dofDepth, uv, 0.0).r);
    float blur = max(smoothstep(0.5, 1.5, abs(coc)), bokeh.a);
    gl_FragColor = vec4(mix(sharp, bokeh.rgb, blur), 1.0);
}
