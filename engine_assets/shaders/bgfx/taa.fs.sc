$input v_texcoord0

// Temporal anti-aliasing resolve. Each frame the scene is drawn with the
// projection shifted by a sub-pixel jitter from a Halton sequence, so a
// pixel sees a different point of its footprint every frame; this pass
// blends the frame into the resolve of the frames before it, which
// converges to the pixel's coverage. The previous resolve is found
// through the velocity of the nearest surface in the pixel's 3x3
// neighbourhood where the velocity pass wrote one (a draw that moved
// since the last frame), and elsewhere by reprojecting the pixel's depth
// through the camera's motion, and read through a Catmull-Rom filter, so
// an edge moving by a fraction of a pixel stays as sharp as the filter
// allows. Every read between texels still softens the history a little,
// so where the motion is a fraction of a pixel the current frame takes a
// larger share, which caps how many soft reads a pixel carries. Taking
// the nearest surface's velocity
// (Karis 2014) is what lets background just uncovered behind a moving
// object follow that object's motion back to where it was uncovered from,
// rather than read the object from its own place. So that what moved on
// screen does not leave a trail, the history is then clipped toward
// the range the current frame's 3x3 neighbourhood spans (variance
// clipping in YCoCg). Colours are blended in a luminance-compressed space,
// so one very bright sample cannot dominate an average (Karis 2014).
//
// Samplers: current frame 0, previous resolve 1, depth 2, velocity 3.
// Scalar uniforms are vec4s read through their components.

#include <bgfx_shader.sh>

// Clip-depth and uv conventions, as deferred_lighting.fs.sc explains them.
#if BGFX_SHADER_LANGUAGE_GLSL
#define ENGINE_DEPTH_TO_NDC(d) ((d) * 2.0 - 1.0)
#define ENGINE_NDC_XY_TO_UV(xy) ((xy) * 0.5 + 0.5)
#define ENGINE_UV_TO_NDC_XY(uv) ((uv) * 2.0 - 1.0)
#else
#define ENGINE_DEPTH_TO_NDC(d) (d)
#define ENGINE_NDC_XY_TO_UV(xy) (vec2(0.5, -0.5) * (xy) + 0.5)
#define ENGINE_UV_TO_NDC_XY(uv) (vec2(2.0, -2.0) * (uv) + vec2(-1.0, 1.0))
#endif

SAMPLER2D(u_taaCurrent, 0);
SAMPLER2D(u_taaHistory, 1);
SAMPLER2D(u_taaDepth, 2);
SAMPLER2D(u_taaVelocity, 3);

// .x the weight of the current frame, .y 1 while the previous resolve is
// usable, .z the clipping box's half-width in standard deviations, .w 1
// while the velocity sampler holds this frame's velocity.
uniform vec4 u_taaParams;
// .xy one texel in uv; .z the current frame's weight where the motion is
// half a pixel past a whole one, the most a read between texels softens.
uniform vec4 u_taaTexel;
// The current frame's unjittered clip space to the previous frame's.
uniform mat4 u_taaReproject;

vec3 rgb_to_ycocg(vec3 c) {
    return vec3(0.25 * c.r + 0.5 * c.g + 0.25 * c.b,
                0.5 * c.r - 0.5 * c.b,
                -0.25 * c.r + 0.5 * c.g - 0.25 * c.b);
}

vec3 ycocg_to_rgb(vec3 c) {
    return vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

// Luminance compression and its inverse: c / (1 + max(c)) keeps every
// sample's weight in an average at most one.
vec3 compress(vec3 c) {
    return c / (1.0 + max(c.r, max(c.g, c.b)));
}

vec3 expand(vec3 c) {
    return c / max(1.0 - max(c.r, max(c.g, c.b)), 1.0e-4);
}

vec3 current_at(vec2 uv) {
    return rgb_to_ycocg(compress(max(texture2DLod(u_taaCurrent, uv, 0.0).rgb,
                                     vec3_splat(0.0))));
}

// The previous resolve at `uv`, filtered by a Catmull-Rom spline through
// the 4 x 4 texels around it, in five bilinear taps with the corners'
// small weights left out (as Unreal's and Jimenez's resolves take it). A
// history read between texels through a bilinear tap alone blurs it a
// little every frame an edge moves by a fraction of a pixel, so a moving
// edge softens; the spline keeps it as sharp as at rest. Its negative
// lobes can overshoot, which the neighbourhood clip below removes.
vec3 history_at(vec2 uv, vec2 texel) {
    vec2 position = uv / texel;
    vec2 centre1 = floor(position - 0.5) + 0.5;
    vec2 f = position - centre1;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;
    vec2 at0 = (centre1 - 1.0) * texel;
    vec2 at3 = (centre1 + 2.0) * texel;
    vec2 at12 = (centre1 + w2 / w12) * texel;
    vec4 taps = vec4(w12.x * w0.y, w0.x * w12.y, w12.x * w12.y, w3.x * w12.y);
    float last = w12.x * w3.y;
    vec3 sum =
        texture2DLod(u_taaHistory, vec2(at12.x, at0.y), 0.0).rgb * taps.x +
        texture2DLod(u_taaHistory, vec2(at0.x, at12.y), 0.0).rgb * taps.y +
        texture2DLod(u_taaHistory, at12, 0.0).rgb * taps.z +
        texture2DLod(u_taaHistory, vec2(at3.x, at12.y), 0.0).rgb * taps.w +
        texture2DLod(u_taaHistory, vec2(at12.x, at3.y), 0.0).rgb * last;
    return sum / (taps.x + taps.y + taps.z + taps.w + last);
}

// Where the history point `h` leaves the box centred on `centre` with
// half-extent `extent`: the point itself when inside, else the box's
// surface on the line from the centre to it.
vec3 clip_to_box(vec3 h, vec3 centre, vec3 extent) {
    vec3 offset = h - centre;
    vec3 units = abs(offset / max(extent, vec3_splat(1.0e-5)));
    float largest = max(units.x, max(units.y, units.z));
    return (largest > 1.0) ? (centre + offset / largest) : h;
}

// The uv of the nearest surface in the 3x3 neighbourhood of `uv`: the
// least depth, the centre on a tie.
vec2 nearest_in_neighbourhood(vec2 uv, vec2 texel) {
    vec2 nearest = uv;
    float nearestDepth = texture2DLod(u_taaDepth, uv, 0.0).r;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 at = uv + vec2(float(x), float(y)) * texel;
            float depth = texture2DLod(u_taaDepth, at, 0.0).r;
            if (depth < nearestDepth) {
                nearest = at;
                nearestDepth = depth;
            }
        }
    }
    return nearest;
}

// The current frame's weight for a pixel that moved `motion` (in uv)
// since the last frame: u_taaParams.x at rest and for whole-pixel motion,
// where the history is read on its texels and keeps every detail, rising
// to u_taaTexel.z as the motion's fraction of a pixel nears one half.
// A read at fraction f past a texel spreads the history as a bilinear tap
// would by f(1 - f) of a pixel squared, a quarter at most, in each axis.
float current_weight(vec2 motion, vec2 texel) {
    vec2 pixels = motion / texel;
    vec2 f = abs(pixels - floor(pixels + 0.5));
    float spread = dot(f * (1.0 - f), vec2_splat(1.0));
    return mix(u_taaParams.x, u_taaTexel.z, clamp(4.0 * spread, 0.0, 1.0));
}

void main() {
    vec2 uv = v_texcoord0;
    vec2 texel = u_taaTexel.xy;
    vec3 centre = current_at(uv);
    vec3 m1 = centre;
    vec3 m2 = centre * centre;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            if ((x != 0) || (y != 0)) {
                vec3 c = current_at(uv + vec2(float(x), float(y)) * texel);
                m1 += c;
                m2 += c * c;
            }
        }
    }
    vec3 mean = m1 / 9.0;
    vec3 sigma = sqrt(max(m2 / 9.0 - mean * mean, vec3_splat(0.0)));

    // .z is 1 where the velocity pass wrote the surface's motion.
    vec3 velocity = (u_taaParams.w > 0.5)
        ? texture2DLod(u_taaVelocity, nearest_in_neighbourhood(uv, texel),
                       0.0).xyz
        : vec3_splat(0.0);
    vec2 previousUv = uv - velocity.xy;
    bool inFront = true;
    if (velocity.z < 0.5) {
        float depth = texture2DLod(u_taaDepth, uv, 0.0).r;
        vec4 clip = vec4(ENGINE_UV_TO_NDC_XY(uv), ENGINE_DEPTH_TO_NDC(depth),
                         1.0);
        vec4 previous = mul(u_taaReproject, clip);
        previousUv = ENGINE_NDC_XY_TO_UV(previous.xy / previous.w);
        inFront = previous.w > 0.0;
    }
    bool onScreen = inFront && all(greaterThanEqual(previousUv,
                                                    vec2_splat(0.0)))
                    && all(lessThanEqual(previousUv, vec2_splat(1.0)));

    vec3 result = centre;
    if ((u_taaParams.y > 0.5) && onScreen) {
        vec3 history = rgb_to_ycocg(compress(max(
            history_at(previousUv, texel), vec3_splat(0.0))));
        history = clip_to_box(history, mean, sigma * u_taaParams.z);
        result = mix(history, centre,
                     current_weight(uv - previousUv, texel));
    }
    gl_FragColor = vec4(expand(max(ycocg_to_rgb(result), vec3_splat(0.0))), 1.0);
}
