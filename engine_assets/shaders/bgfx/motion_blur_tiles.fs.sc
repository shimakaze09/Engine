$input v_texcoord0

// Motion blur, first stage: each tile of the image (u_mbParams.z pixels
// square) takes the longest smear of any pixel in it (McGuire et al.
// 2012, "A Reconstruction Filter for Plausible Motion Blur"). Written as
// .xy the smear in pixels and .z its length.
//
// Samplers: depth 1, velocity 2 (motion_blur_common.sh).

#include <bgfx_shader.sh>
#include "motion_blur_common.sh"

// The tile size the loop covers: u_mbTileTexel.z holds the same value,
// and motion_blur_pass.h's kMotionBlurTilePixels.
#define kTile 16

void main() {
    // The tile this texel stands for, and the centre of its first pixel;
    // the last tiles of an image not a whole number of tiles across reach
    // past its edge, where the samples clamp to it.
    vec2 tile = floor(v_texcoord0 / u_mbTileTexel.xy);
    vec2 first = tile * float(kTile) + 0.5;
    vec2 longest = vec2_splat(0.0);
    float longest2 = 0.0;
    for (int y = 0; y < kTile; ++y) {
        for (int x = 0; x < kTile; ++x) {
            vec2 uv = (first + vec2(float(x), float(y))) * u_mbTexel.xy;
            vec2 smear = pixel_smear(clamp(uv, vec2_splat(0.0),
                                           vec2_splat(1.0)));
            float length2 = dot(smear, smear);
            if (length2 > longest2) {
                longest = smear;
                longest2 = length2;
            }
        }
    }
    gl_FragColor = vec4(longest, sqrt(longest2), 1.0);
}
