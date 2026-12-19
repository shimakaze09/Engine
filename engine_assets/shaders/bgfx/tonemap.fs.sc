$input v_texcoord0

// Tonemap + bloom-composite fragment stage. Scalar and integer
// uniforms are vec4 (bgfx's uniform model) read through .x, and
// the baked sampler stages (scene 0, bloom 1, adapted exposure 2,
// grading LUT 3) must match the stages the flush assigns through
// set_param_i32. u_exposure is the manual exposure, or the compensation
// applied on top of the adapted one when u_autoExposure.x is set. The
// colour grade, when on, looks the display-encoded colour up in a LUT
// strip and blends it in by its strength. A second look (stage 4) maps
// and grades the same exposed colour its own way, and the two display
// colours are mixed by its blend.

#include <bgfx_shader.sh>
#include "display_encoding.sh"
#include "hdr_guard.sh"

SAMPLER2D(u_sceneColor, 0);
SAMPLER2D(u_bloomTexture, 1);
SAMPLER2D(u_exposureTexture, 2);
SAMPLER2D(u_gradingLut, 3);
SAMPLER2D(u_lookLut, 4);

uniform vec4 u_exposure;
uniform vec4 u_tonemapOperator; // .x: 0=Reinhard, 1=ACES, 2=Uncharted2,
                                //     3=Neutral
uniform vec4 u_grading; // .x strength (0 is off), .y slices per side
uniform vec4 u_look;    // the second look: .x its blend (0 is off), .y its
                        // operator, .z its grade's strength, .w its slices
uniform vec4 u_bloomIntensity;
uniform vec4 u_bloomEnabled;
uniform vec4 u_autoExposure;

vec3 tonemap_reinhard(vec3 hdr) {
    return hdr / (hdr + vec3_splat(1.0));
}

// ACES filmic approximation (Krzysztof Narkowicz).
vec3 tonemap_aces(vec3 x) {
    float a = 2.51;
    float b = 0.03;
    float c = 2.43;
    float d = 0.59;
    float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

// Uncharted 2 filmic (John Hable).
vec3 uncharted2_curve(vec3 x) {
    float A = 0.15;
    float B = 0.50;
    float C = 0.10;
    float D = 0.20;
    float E = 0.02;
    float F = 0.30;
    return ((x * (A * x + C * B) + D * E) / (x * (A * x + B) + D * F)) -
           E / F;
}

vec3 tonemap_uncharted2(vec3 hdr) {
    float W = 11.2;
    vec3 curr = uncharted2_curve(hdr);
    vec3 whiteScale = vec3_splat(1.0) / uncharted2_curve(vec3_splat(W));
    return curr * whiteScale;
}

// Khronos PBR Neutral (2024): the identity below 0.76 apart from a small
// offset that keeps blacks black, then a compression of the peak channel
// toward white with a little desaturation. Unlike the filmic curves it
// keeps an authored colour's hue and, where it can, its value, so a
// palette lands where it was placed.
vec3 tonemap_neutral(vec3 color) {
    float startCompression = 0.8 - 0.04;
    float desaturation = 0.15;
    float x = min(color.r, min(color.g, color.b));
    float offset = (x < 0.08) ? (x - 6.25 * x * x) : 0.04;
    color -= vec3_splat(offset);
    float peak = max(color.r, max(color.g, color.b));
    if (peak < startCompression) {
        return color;
    }
    float d = 1.0 - startCompression;
    float newPeak = 1.0 - d * d / (peak + d - startCompression);
    color *= newPeak / peak;
    float g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
    return mix(color, vec3_splat(newPeak), g);
}

// Where the colour grade reads `display` (in [0, 1], display-encoded) in
// a LUT strip of `slices` cells of `slices` x `slices` texels laid side
// by side, blue choosing the cell, red running across it and green down
// it from the top row: the texel centres in the two blue cells around the
// colour, and the blend between them. Texel centres are sampled, so
// bilinear filtering never reaches into the next cell.
vec3 grading_coords(vec3 display, float slices, out vec2 at0, out vec2 at1) {
    vec3 c = clamp(display, vec3_splat(0.0), vec3_splat(1.0));
    float last = slices - 1.0;
    float scaledBlue = c.b * last;
    float cell0 = floor(scaledBlue);
    float cell1 = min(cell0 + 1.0, last);
    vec2 inCell = vec2((c.r * last + 0.5) / (slices * slices),
                       (c.g * last + 0.5) / slices);
    at0 = inCell + vec2(cell0 / slices, 0.0);
    at1 = inCell + vec2(cell1 / slices, 0.0);
    return vec3_splat(scaledBlue - cell0);
}

vec3 apply_grading(vec3 display, float slices) {
    vec2 at0;
    vec2 at1;
    vec3 blend = grading_coords(display, slices, at0, at1);
    return mix(texture2DLod(u_gradingLut, at0, 0.0).rgb,
               texture2DLod(u_gradingLut, at1, 0.0).rgb, blend);
}

vec3 apply_look_grading(vec3 display, float slices) {
    vec2 at0;
    vec2 at1;
    vec3 blend = grading_coords(display, slices, at0, at1);
    return mix(texture2DLod(u_lookLut, at0, 0.0).rgb,
               texture2DLod(u_lookLut, at1, 0.0).rgb, blend);
}

// The display transform `op` (u_tonemapOperator's codes) of `hdr`.
vec3 tonemap_with(vec3 hdr, float op) {
    if (op >= 2.5) {
        return tonemap_neutral(hdr);
    } else if (op >= 1.5) {
        return tonemap_uncharted2(hdr);
    } else if (op >= 0.5) {
        return tonemap_aces(hdr);
    }
    return tonemap_reinhard(hdr);
}

void main() {
    vec3 hdr = finite_hdr(texture2D(u_sceneColor, v_texcoord0).rgb);
    if (u_bloomEnabled.x != 0.0) {
        hdr += texture2D(u_bloomTexture, v_texcoord0).rgb *
               u_bloomIntensity.x;
    }
    float exposure = u_exposure.x;
    if (u_autoExposure.x != 0.0) {
        exposure *= texture2D(u_exposureTexture, vec2(0.5, 0.5)).r;
    }
    hdr *= exposure;

    vec3 display = linear_to_srgb(tonemap_with(hdr, u_tonemapOperator.x));
    if (u_grading.x > 0.0) {
        display = mix(display, apply_grading(display, u_grading.y),
                      u_grading.x);
    }
    if (u_look.x > 0.0) {
        vec3 second = linear_to_srgb(tonemap_with(hdr, u_look.y));
        if (u_look.z > 0.0) {
            second = mix(second, apply_look_grading(second, u_look.w),
                         u_look.z);
        }
        display = mix(display, second, u_look.x);
    }
    gl_FragColor = vec4(display, 1.0);
}
