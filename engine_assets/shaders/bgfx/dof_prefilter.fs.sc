$input v_texcoord0

// Depth-of-field prefilter: the image at half resolution. Each texel takes
// the circle of confusion that most strongly blurs the four
// full-resolution pixels under it (in full-resolution pixels, signed, in
// alpha), a near circle winning a tie so a foreground edge keeps its
// spread, and the average of those of the four whose circles are close to
// it. Samplers: image 0, depth 1.

#include <bgfx_shader.sh>
#include "dof_common.sh"

SAMPLER2D(u_dofSource, 0);
SAMPLER2D(u_dofDepth, 1);

// .xy one full-resolution texel in uv.
uniform vec4 u_dofTexel;

void main() {
    vec3 colours[4];
    float cocs[4];
    float nearest = 0.0;
    float farthest = 0.0;
    for (int i = 0; i < 4; ++i) {
        vec2 offset = vec2((i == 0 || i == 2) ? -0.5 : 0.5,
                           (i < 2) ? -0.5 : 0.5) * u_dofTexel.xy;
        vec2 uv = v_texcoord0 + offset;
        colours[i] = max(texture2DLod(u_dofSource, uv, 0.0).rgb,
                         vec3_splat(0.0));
        cocs[i] = circle_of_confusion(uv, texture2DLod(u_dofDepth, uv, 0.0).r);
        nearest = min(nearest, cocs[i]);
        farthest = max(farthest, cocs[i]);
    }
    float coc = (-nearest >= farthest) ? nearest : farthest;
    // Only the pixels whose circles are close to the texel's own enter its
    // colour, so an edge in focus never lends its colour to the blurred
    // background beside it (a bilateral downsample).
    vec3 sum = vec3_splat(0.0);
    float weight = 0.0;
    for (int j = 0; j < 4; ++j) {
        float w = clamp(1.0 - abs(cocs[j] - coc) * 0.5, 0.0, 1.0);
        sum += colours[j] * w;
        weight += w;
    }
    gl_FragColor = vec4(sum / max(weight, 1.0e-4), coc);
}
