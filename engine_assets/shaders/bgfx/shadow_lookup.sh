// How much of a light reaches a place, by the light's shadow map: from 0 in
// shadow to 1. The one copy of these lookups, with the samplers and the
// parameters they read, for the two programs that light a surface
// (deferred_lighting.fs.sc, and pbr.fs.sc's PBR_FULL variant); the flush
// sets them through shadow_lookup_params.h.
//
// The sun's cascades and the spot lights' maps are one atlas each, one
// register each, so that a program's whole unit map tops out at register 15:
// it fits DXBC's 16-sampler cap and WebGL2's 16-unit floor.
//
// Every tap names LOD 0. The maps have one level, so the texel is the same,
// and the dx11 profile's fxc rejects a gradient sample inside the light loops
// that take these lookups (its unrolling explodes, X3511).

#ifndef ENGINE_SHADOW_LOOKUP_SH
#define ENGINE_SHADOW_LOOKUP_SH

#include "depth_convention.sh"

#define SHADOW_CASCADE_COUNT 4
#define MAX_SPOT_SHADOW_LIGHTS 4
#define MAX_POINT_SHADOW_LIGHTS 4

SAMPLER2D(uShadowAtlas, 7);
SAMPLER2D(uSpotShadowAtlas, 8);
SAMPLERCUBE(uPointShadowMap0, 9);
SAMPLERCUBE(uPointShadowMap1, 10);
SAMPLERCUBE(uPointShadowMap2, 11);
SAMPLERCUBE(uPointShadowMap3, 12);

uniform vec4 uShadowEnabled;          // .x
uniform mat4 uShadowMatrix[SHADOW_CASCADE_COUNT];
uniform vec4 uCascadeSplits;          // split distance per cascade
uniform vec4 uShadowTexel;            // metres across a texel per cascade
uniform vec4 uSpotShadowEnabled;      // .x
uniform mat4 uSpotShadowMatrix[MAX_SPOT_SHADOW_LIGHTS];
uniform vec4 uSpotShadowLightIdxVec;  // light index per slot
uniform vec4 uSpotShadowTexel;        // metres across a texel per slot, at a
                                      // metre along the light's axis
uniform vec4 uPointShadowEnabled;     // .x
uniform vec4 uPointShadowPosFar[MAX_POINT_SHADOW_LIGHTS]; // xyz pos, w far
uniform vec4 uPointShadowLightIdxVec; // light index per slot

// A texel's share of a map's side: kShadowMapResolution and
// kSpotShadowMapResolution, written out because shaderc has no textureSize
// for its HLSL profiles.
#define CASCADE_SHADOW_TEXEL (1.0 / 2048.0)
#define SPOT_SHADOW_TEXEL (1.0 / 1024.0)

// Map i of an atlas is tile (i % 2, i / 2) of a 2x2 grid counted from the
// top-left of the render target, as shadow_atlas_tile lays it; the GL
// family's render-target v runs bottom-up, so its row index flips.
#if BGFX_SHADER_LANGUAGE_GLSL
#define ENGINE_ATLAS_ROW(_row) (1.0 - (_row))
#else
#define ENGINE_ATLAS_ROW(_row) (_row)
#endif

// How a surface is kept from shading itself. A texel holds the depth of one
// point, and a filter reads texels up to `reach` metres across the light's rays
// from the place looked up, so that parts of the surface itself, and of what
// it stands against, are nearer the light than the place is.
//
// Every tap is compared with the depth the surface has at that texel, not with
// the place's own (surface_lift). A lookup knows the surface by two directions:
// `N`, which it is lit with, and `face`, which the flat face under the pixel
// turns to. The map holds the flat face, and a smoothed normal leans away from
// it.

// How far `_place` moves from this pixel to the next: the pixel's own step
// where the language has it. A plain derivative may be taken once for a block
// of 2x2 pixels, and gives one beside an edge the face on the other side.
#if BGFX_SHADER_LANGUAGE_GLSL
#define SHADOW_PIXEL_STEP_X(_place) dFdx(_place)
#define SHADOW_PIXEL_STEP_Y(_place) dFdy(_place)
#else
#define SHADOW_PIXEL_STEP_X(_place) dFdxFine(_place)
#define SHADOW_PIXEL_STEP_Y(_place) dFdyFine(_place)
#endif

// The `face` of a surface that shows this pixel at `worldPos`. On an edge,
// where the next pixel shows another surface, it turns some way of its own,
// and the pixel gets the room that `N` asks for, or more. A derivative needs
// all four pixels of a block: call it ahead of any return or discard.
vec3 shadow_face(vec3 worldPos, vec3 N) {
    vec3 across = cross(SHADOW_PIXEL_STEP_X(worldPos),
                        SHADOW_PIXEL_STEP_Y(worldPos));
    vec3 face = across / max(length(across), 1.0e-12);
    return (dot(face, N) < 0.0) ? -face : face;
}

// How much nearer the light than at the place looked up the surface is, `off`
// metres from there across the light's rays, by whichever of its two planes
// comes nearer. Both are measured by how much `N` faces the light, which is
// above 0 wherever light falls; shadow_offset makes up for a face that sees
// less of it.
float surface_lift(vec3 off, vec3 N, vec3 face, vec3 L) {
    float nearer = max(-dot(off, N), -dot(off, face));
    return max(nearer, 0.0) / max(dot(N, L), 0.02);
}

// How far from the surface to look it up, in shares of `reach`.
//
// y is a step towards the light, which clears what stands square on the
// surface, as the floor does at the foot of a lit wall: that slants as much as
// the surface faces the light. It is never shorter than half the reach, for
// the foot of a wall that the light passes along, and never longer than one
// and a half, since anything thinner than the step casts its shadow that much
// too late. `axis` is the direction towards the light that the map measures
// its depths along.
//
// x is a step along `N`, off the surface. In full it clears any surface near
// the place, whatever its shape, but moves the shadows that fall there by as
// much, so it is taken only as far as the surface's planes fail: where the face
// turns away from a light that `N` still sees, the map holds the edge the light
// last touched, ahead of the place.
vec2 shadow_offset(vec3 N, vec3 face, vec3 L, vec3 axis) {
    float facing = dot(N, axis);
    float slant = sqrt(max(1.0 - facing * facing, 1.0e-4));
    float turned = 1.0 - dot(face, L) / max(dot(N, L), 0.02);
    return vec2(clamp(turned, 0.0, 1.0), clamp(facing / slant, 0.5, 1.5));
}

// Where `uv` of map `tile` lies in its atlas. A tap is kept half a texel
// inside its tile, the way a separate map's clamp-to-edge would stop it, so
// that one at a map's border never reads the neighbouring map.
vec2 shadow_atlas_uv(vec2 uv, int tile, float texel) {
    vec2 local = clamp(uv, vec2_splat(0.5 * texel),
                       vec2_splat(1.0 - 0.5 * texel));
    float row = floor(float(tile) * 0.5);
    float column = float(tile) - 2.0 * row;
    return (local + vec2(column, ENGINE_ATLAS_ROW(row))) * 0.5;
}

// 1 when a tap at `uv` of a map finds nothing nearer the light than `depth`.
float cascade_tap(vec2 uv, float depth, int cascade) {
    float stored =
        texture2DLod(uShadowAtlas,
                     shadow_atlas_uv(uv, cascade, CASCADE_SHADOW_TEXEL), 0.0)
            .r;
    return (depth > stored) ? 0.0 : 1.0;
}

float spot_tap(vec2 uv, float depth, int slot) {
    float stored =
        texture2DLod(uSpotShadowAtlas,
                     shadow_atlas_uv(uv, slot, SPOT_SHADOW_TEXEL), 0.0)
            .r;
    return (depth > stored) ? 0.0 : 1.0;
}

// How far from the place looked up the farthest texel is that a 3x3 filter
// reads, in texels: one and a half each way.
#define PCF_REACH (1.5 * 1.4142136)

// What a texel whose middle lies `off` texels from the place looked up counts
// for: as much of it as a square two texels wide around the place covers. A
// shadow's edge so fades evenly over two texels; nine texels counted alike
// would draw it in three steps, with the texels' own outline.
float texel_share(vec2 off) {
    vec2 covered = clamp(vec2_splat(1.5) - abs(off), 0.0, 1.0);
    return covered.x * covered.y;
}

// How much of the light the 3x3 texels around `worldPos` see in map `map` of
// the spot lights' atlas or the sun's; outside the map there is no shadow.
// `light` is the map's projection, and a texel is `width` metres across at
// `worldPos`.
float map_light(mat4 light, vec3 worldPos, vec3 N, vec3 face, vec3 L,
                vec3 axis, float width, int map, bool spot) {
    vec2 offset = shadow_offset(N, face, L, axis) * (PCF_REACH * width);
    vec4 place = mul(light, vec4(worldPos + N * offset.x, 1.0));
    vec3 at = place.xyz / place.w;
    at.xy = ENGINE_NDC_XY_TO_UV(at.xy);
    at.z = ENGINE_CLIP_Z_TO_DEPTH(at.z);
    if (at.z > 1.0 || at.x < 0.0 || at.x > 1.0 || at.y < 0.0 || at.y > 1.0) {
        return 1.0;
    }
    // What a metre towards the light adds to `place`, and the steps in the
    // world from one texel to the next along u and v.
    vec4 nearer = mul(light, vec4(L, 0.0));
    vec2 uv_sign = 2.0 * ENGINE_NDC_XY_TO_UV(vec2_splat(1.0)) - 1.0;
    vec3 alongU =
        width * normalize(mul(vec4(uv_sign.x, 0.0, 0.0, 0.0), light).xyz);
    vec3 alongV =
        width * normalize(mul(vec4(0.0, uv_sign.y, 0.0, 0.0), light).xyz);
    float texel = spot ? SPOT_SHADOW_TEXEL : CASCADE_SHADOW_TEXEL;
    vec2 here = at.xy / texel;
    vec2 middle = floor(here) + 0.5;
    float lit = 0.0;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            vec2 tap = middle + vec2(float(x), float(y));
            vec3 off = alongU * (tap.x - here.x) + alongV * (tap.y - here.y);
            float lift = offset.y + surface_lift(off, N, face, L);
            vec4 surface = place + nearer * lift;
            float depth = ENGINE_CLIP_Z_TO_DEPTH(surface.z / surface.w);
            lit += texel_share(tap - here) *
                   (spot ? spot_tap(tap * texel, depth, map)
                         : cascade_tap(tap * texel, depth, map));
        }
    }
    return lit / 4.0; // the texels a square two wide covers
}

// The sun's light in cascade `cascade`.
float cascade_light(vec3 worldPos, vec3 N, vec3 face, vec3 L, int cascade) {
    return map_light(uShadowMatrix[cascade], worldPos, N, face, L, L,
                     uShadowTexel[cascade], cascade, false);
}

// The sun's light at `worldPos` of a surface lit by `N` with the flat face
// `face` (shadow_face), by its cascades; `L` points to the sun. `viewDepth` is
// the distance along the camera's forward axis, which picks the cascade; the
// last tenth of one blends into the next.
float compute_directional_shadow(vec3 worldPos, vec3 N, vec3 face, vec3 L,
                                 float viewDepth) {
    if (uShadowEnabled.x == 0.0) {
        return 1.0;
    }
    int cascade = SHADOW_CASCADE_COUNT - 1;
    for (int i = 0; i < SHADOW_CASCADE_COUNT; ++i) {
        if (viewDepth < uCascadeSplits[i]) {
            cascade = i;
            break;
        }
    }
    float lit = cascade_light(worldPos, N, face, L, cascade);
    float blendRange = uCascadeSplits[cascade] * 0.1;
    float into = viewDepth - (uCascadeSplits[cascade] - blendRange);
    if (cascade < SHADOW_CASCADE_COUNT - 1 && into > 0.0) {
        float next = cascade_light(worldPos, N, face, L, cascade + 1);
        lit = mix(lit, next, clamp(into / blendRange, 0.0, 1.0));
    }
    return lit;
}

// Spot light `lightIdx`'s light at `worldPos` of a surface lit by `N` with the
// flat face `face`: all of it when the light has no map. `L` points to the
// light, which shines along `spotDir`.
float compute_spot_shadow(vec3 worldPos, vec3 N, vec3 face, vec3 L,
                          vec3 spotDir, int lightIdx) {
    if (uSpotShadowEnabled.x == 0.0) {
        return 1.0;
    }
    for (int slot = 0; slot < MAX_SPOT_SHADOW_LIGHTS; ++slot) {
        if (int(round(uSpotShadowLightIdxVec[slot])) == lightIdx) {
            // The projection's w is the distance along the light's axis, and
            // the map's texels widen with it.
            float along = mul(uSpotShadowMatrix[slot], vec4(worldPos, 1.0)).w;
            return map_light(uSpotShadowMatrix[slot], worldPos, N, face, L,
                             -spotDir, uSpotShadowTexel[slot] * along, slot,
                             true);
        }
    }
    return 1.0;
}

// The depth point light map `slot` holds in `direction`: the distance from
// the light, as a share of how far the map reaches.
float point_depth(int slot, vec3 direction) {
    if (slot == 0) {
        return textureCubeLod(uPointShadowMap0, direction, 0.0).r;
    }
    if (slot == 1) {
        return textureCubeLod(uPointShadowMap1, direction, 0.0).r;
    }
    if (slot == 2) {
        return textureCubeLod(uPointShadowMap2, direction, 0.0).r;
    }
    return textureCubeLod(uPointShadowMap3, direction, 0.0).r;
}

// Metres across a texel of a cube's face, at a metre from the light along the
// face's axis: a face spans 90 degrees over kPointShadowMapResolution texels.
#define POINT_SHADOW_TEXEL (2.0 / 1024.0)

// The direction to the middle of the cube map texel that `direction` meets.
vec3 cube_texel_middle(vec3 direction) {
    vec3 size = abs(direction);
    float major = max(size.x, max(size.y, size.z));
    vec3 at = direction / major;
    vec3 middle = (floor(at / POINT_SHADOW_TEXEL) + 0.5) * POINT_SHADOW_TEXEL;
    // The axis of the face it meets stays 1 or -1.
    return mix(middle, at, step(vec3_splat(major), size));
}

// The same by the cube map of point light `slot`. The texels are those of the
// cube's face that the place is seen through, laid in the plane through the
// place that is parallel to it. Past the face's edge they are the next face's,
// which lie closer together or farther apart in that plane, so that the shares
// do not add up to four there.
float cube_light(int slot, vec3 worldPos, vec3 N, vec3 face, vec3 L) {
    vec3 at = worldPos - uPointShadowPosFar[slot].xyz;
    vec3 size = abs(at);
    float major = max(size.x, max(size.y, size.z));
    vec3 axis = (size.x == major)   ? vec3(1.0, 0.0, 0.0)
                : (size.y == major) ? vec3(0.0, 1.0, 0.0)
                                    : vec3(0.0, 0.0, 1.0);
    float width = POINT_SHADOW_TEXEL * major;
    vec2 offset = shadow_offset(N, face, L, L) * (PCF_REACH * width);
    at += N * offset.x;
    float lit = 0.0;
    float whole = 0.0;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            vec3 aside = axis.yzx * float(x) + axis.zxy * float(y);
            vec3 ray = cube_texel_middle(at + aside * width);
            vec3 tap = ray * (dot(at, axis) / dot(ray, axis));
            vec3 off = tap - at;
            float lift = offset.y + surface_lift(off, N, face, L);
            float depth = (length(tap) - lift) / uPointShadowPosFar[slot].w;
            float share =
                texel_share(vec2(dot(off, axis.yzx), dot(off, axis.zxy)) /
                            width);
            lit += (depth > point_depth(slot, ray)) ? 0.0 : share;
            whole += share;
        }
    }
    return lit / whole;
}

// Point light `lightIdx`'s light at `worldPos` of a surface lit by `N` with
// the flat face `face`, `L` pointing to the light: all of it when the light
// has no map.
float compute_point_shadow(vec3 worldPos, vec3 N, vec3 face, vec3 L,
                           int lightIdx) {
    if (uPointShadowEnabled.x == 0.0) {
        return 1.0;
    }
    for (int slot = 0; slot < MAX_POINT_SHADOW_LIGHTS; ++slot) {
        if (int(round(uPointShadowLightIdxVec[slot])) == lightIdx) {
            return cube_light(slot, worldPos, N, face, L);
        }
    }
    return 1.0;
}

#endif // ENGINE_SHADOW_LOOKUP_SH
