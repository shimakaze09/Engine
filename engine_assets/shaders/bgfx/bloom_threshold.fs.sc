$input v_texcoord0

// Bloom threshold stage: the bright part of the view's image, written into
// the top level of the bloom chain, which is 2 to 4 times smaller than the
// image per side. Four bilinear taps, a quarter of an output texel from its
// centre, average the drawable pixels each texel covers, so a highlight
// adds the same light whatever the ratio. Each tap is thresholded before
// the average, so a small highlight is not diluted below the threshold by
// the dark pixels beside it.

#include <bgfx_shader.sh>
#include "hdr_guard.sh"

SAMPLER2D(u_sceneColor, 0);

uniform vec4 u_threshold; // .x the threshold, .zw the output's texel size in UV

vec3 bright_part(vec2 uv) {
    vec3 c = finite_hdr(texture2D(u_sceneColor, uv).rgb);
    float brightness = dot(c, vec3(0.2126, 0.7152, 0.0722));
    float contribution = max(brightness - u_threshold.x, 0.0);
    return c * contribution / max(brightness, 0.001);
}

void main() {
    vec2 q = u_threshold.zw * 0.25;
    vec3 sum = bright_part(v_texcoord0 + vec2(-q.x, -q.y));
    sum += bright_part(v_texcoord0 + vec2( q.x, -q.y));
    sum += bright_part(v_texcoord0 + vec2(-q.x,  q.y));
    sum += bright_part(v_texcoord0 + vec2( q.x,  q.y));
    gl_FragColor = vec4(sum * 0.25, 1.0);
}
