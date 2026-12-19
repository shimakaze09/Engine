$input v_texcoord0

// Motion blur, last stage: the reconstruction filter (McGuire et al. 2012,
// in the sampling Guertin et al. 2014 refine and Unity's motion blur
// uses). Each pixel gathers pairs of samples either side of it along its
// neighbourhood's longest smear, every other pair along its own. A sample
// in front of the pixel counts as far as its own smear reaches; one
// behind or level counts as far as the longest smear met behind so far,
// which is what spreads a moving object over the background beside it
// and lets the background show through the object's own smear, while a
// still background never bleeds onto the object. A triangular window
// weights the nearer samples more. With no smear in reach the pixel is
// its own colour, untouched.
//
// Samplers: colour 0, depth 1 and velocity 2 (motion_blur_common.sh), the
// neighbourhood's smears 3.

#include <bgfx_shader.sh>
#include "hdr_guard.sh"
#include "motion_blur_common.sh"

SAMPLER2D(u_mbColor, 0);
SAMPLER2D(u_mbNeighbor, 3);

// The projection's inverse, from depth back to view distance.
uniform mat4 u_mbInverseProjection;

// Sample pairs along the smear.
#define kPairs 8
// How far in front of the pixel a sample must lie to count wholly as in
// front, as a share of the pixel's distance: one twentieth.
#define kFrontSoftness 20.0

float view_distance(vec2 uv) {
    float d = texture2DLod(u_mbDepth, uv, 0.0).r;
    vec4 view = mul(u_mbInverseProjection,
                    vec4(ENGINE_UV_TO_NDC_XY(uv), ENGINE_DEPTH_TO_NDC(d), 1.0));
    return abs(view.z / view.w);
}

// Interleaved gradient noise (Jimenez 2014): a per-pixel offset for the
// samples, so the gather's steps read as grain rather than bands.
float noise(vec2 pixel) {
    return fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
}

// Whether the `phase`th sample falls in the second half of each run of
// `run` samples.
bool second_half(float phase, float run) {
    return fract(phase / run) > 0.499;
}

void main() {
    vec2 uv = v_texcoord0;
    vec4 colour = texture2DLod(u_mbColor, uv, 0.0);
    colour.rgb = finite_hdr(colour.rgb);
    // Radii: half of each smear, which spreads either side of its pixel.
    vec2 longest = 0.5 * texture2DLod(u_mbNeighbor, tile_uv(uv), 0.0).xy;
    float reach = length(longest);
    if (reach < 0.5) {
        gl_FragColor = colour;
        return;
    }
    vec2 own = 0.5 * pixel_smear(uv);
    float ownReach = max(length(own), 0.5);
    float here = view_distance(uv);
    // The pixel's own direction, as long as the longest, unless it is too
    // short to have one.
    vec2 alternate = (ownReach * 2.0 > reach) ? own * (reach / ownReach)
                                              : longest;
    float dt = 1.0 / float(kPairs);
    float jitter = (noise(uv * u_mbTexel.zw) - 0.5) * dt;
    float backgroundReach = max(ownReach, 1.0);
    vec4 sum = vec4_splat(0.0);
    for (int i = 0; i < 2 * kPairs; ++i) {
        float phase = float(i);
        float t = 1.0 - 0.5 * dt - floor(phase * 0.5) * dt;
        vec2 direction = second_half(phase, 4.0) ? alternate : longest;
        float signedT = (second_half(phase, 2.0) ? -t : t) + jitter;
        float apart = reach * abs(signedT);
        vec2 at = uv + direction * signedT * u_mbTexel.xy;
        float thereReach = 0.5 * length(pixel_smear(at));
        float front = clamp((here - view_distance(at)) * kFrontSoftness / here,
                            0.0, 1.0);
        float spread = mix(backgroundReach, thereReach, front);
        float w = clamp(spread - apart, 0.0, 1.0) / max(spread, 0.5) *
                  (1.2 - t);
        sum += vec4(finite_hdr(texture2DLod(u_mbColor, at, 0.0).rgb), 1.0) * w;
        backgroundReach = max(backgroundReach, thereReach);
    }
    sum += vec4(colour.rgb, 1.0) *
           (1.2 / (backgroundReach * float(kPairs) * 2.0));
    gl_FragColor = vec4(sum.rgb / sum.a, colour.a);
}
