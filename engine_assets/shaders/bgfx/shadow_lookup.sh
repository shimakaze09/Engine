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
uniform vec4 uSpotShadowEnabled;      // .x
uniform mat4 uSpotShadowMatrix[MAX_SPOT_SHADOW_LIGHTS];
uniform vec4 uSpotShadowLightIdxVec;  // light index per slot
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
    return ((depth - 0.002) > stored) ? 0.0 : 1.0;
}

float spot_tap(vec2 uv, float depth, int slot) {
    float stored =
        texture2DLod(uSpotShadowAtlas,
                     shadow_atlas_uv(uv, slot, SPOT_SHADOW_TEXEL), 0.0)
            .r;
    return ((depth - 0.002) > stored) ? 0.0 : 1.0;
}

// The share of 3x3 taps around `place` that see the light. `place` is a clip
// position in the light's projection; outside the map there is no shadow.
float shadow_pcf(vec4 place, int map, bool spot) {
    vec3 at = place.xyz / place.w;
    at.xy = ENGINE_NDC_XY_TO_UV(at.xy);
    at.z = ENGINE_CLIP_Z_TO_DEPTH(at.z);
    if (at.z > 1.0 || at.x < 0.0 || at.x > 1.0 || at.y < 0.0 || at.y > 1.0) {
        return 1.0;
    }
    float texel = spot ? SPOT_SHADOW_TEXEL : CASCADE_SHADOW_TEXEL;
    float lit = 0.0;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            vec2 uv = at.xy + vec2(float(x), float(y)) * texel;
            lit += spot ? spot_tap(uv, at.z, map) : cascade_tap(uv, at.z, map);
        }
    }
    return lit / 9.0;
}

// The sun's light at `worldPos`, by its cascades. `viewDepth` is the
// distance along the camera's forward axis, which picks the cascade; the last
// tenth of one blends into the next.
float compute_directional_shadow(vec3 worldPos, float viewDepth) {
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
    vec4 world = vec4(worldPos, 1.0);
    float lit = shadow_pcf(mul(uShadowMatrix[cascade], world), cascade, false);
    float blendRange = uCascadeSplits[cascade] * 0.1;
    float into = viewDepth - (uCascadeSplits[cascade] - blendRange);
    if (cascade < SHADOW_CASCADE_COUNT - 1 && into > 0.0) {
        float next = shadow_pcf(mul(uShadowMatrix[cascade + 1], world),
                                cascade + 1, false);
        lit = mix(lit, next, clamp(into / blendRange, 0.0, 1.0));
    }
    return lit;
}

// Spot light `lightIdx`'s light at `worldPos`: all of it when the light has
// no map.
float compute_spot_shadow(vec3 worldPos, int lightIdx) {
    if (uSpotShadowEnabled.x == 0.0) {
        return 1.0;
    }
    for (int slot = 0; slot < MAX_SPOT_SHADOW_LIGHTS; ++slot) {
        if (int(round(uSpotShadowLightIdxVec[slot])) == lightIdx) {
            return shadow_pcf(
                mul(uSpotShadowMatrix[slot], vec4(worldPos, 1.0)), slot, true);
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

// Metres from the place looked up to the taps around it, along each axis.
#define POINT_TAP_STEP 0.02

// Point light `lightIdx`'s light at `worldPos`: all of it when the light has
// no map, else the share of twenty taps that see it, at the corners of a
// small cube around the place and half way along its edges.
float compute_point_shadow(vec3 worldPos, int lightIdx) {
    if (uPointShadowEnabled.x == 0.0) {
        return 1.0;
    }
    for (int slot = 0; slot < MAX_POINT_SHADOW_LIGHTS; ++slot) {
        if (int(round(uPointShadowLightIdxVec[slot])) != lightIdx) {
            continue;
        }
        vec3 fromLight = worldPos - uPointShadowPosFar[slot].xyz;
        float depth = length(fromLight) / uPointShadowPosFar[slot].w;
        float lit = 0.0;
        for (int i = 0; i < 27; ++i) {
            int row = i / 3;
            vec3 step = vec3(float(i - 3 * row), float(row - 3 * (row / 3)),
                             float(row / 3)) - vec3_splat(1.0);
            // Neither the middle of the cube nor a face's.
            if (dot(step, step) > 1.5) {
                float stored =
                    point_depth(slot, fromLight + step * POINT_TAP_STEP);
                lit += (depth - 0.005 > stored) ? 0.0 : 1.0;
            }
        }
        return lit / 20.0;
    }
    return 1.0;
}

#endif // ENGINE_SHADOW_LOOKUP_SH
