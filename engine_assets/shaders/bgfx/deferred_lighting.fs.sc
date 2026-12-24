$input v_texcoord0

// Deferred lighting fragment stage: Cook-Torrance shading of the
// G-buffer with tile-culled point/
// spot lights fetched from the R32F light table (texelFetch; the
// per-light rows, then the tile table, as LightTableLayout in
// light_culling.h lays them). Sampler stages are baked to the flush's
// unit assignment (G-buffer 0-3, light table 4, SSAO 5, the G-buffer's
// render layers 6, cascade atlas 7, spot atlas 8, point cubes 9-12, IBL
// irradiance 13, prefiltered 14, BRDF table 15 — max register 15, inside
// DXBC's 16-sampler cap) with full CSM/spot/point shadow sampling and,
// when an environment is set, split-sum image-based ambient.
// Scalar and integer GL uniforms become vec4 read through .x.

#include <bgfx_shader.sh>
#include "render_layers.sh"
#include "gbuffer_normal.sh"

// Clip-depth convention: the GLSL-family profiles (glsl/essl) run on GL
// APIs with NDC z in [-1, 1]; every other profile (spirv/metal) runs a
// zero-to-one API. The CPU builds matching projection matrices
// (DeviceCaps::depthZeroToOne), so depth<->NDC mapping keys off the
// shader language.
#if BGFX_SHADER_LANGUAGE_GLSL
#define ENGINE_DEPTH_TO_NDC(d) ((d) * 2.0 - 1.0)
#define ENGINE_CLIP_Z_TO_DEPTH(z) ((z) * 0.5 + 0.5)
#define ENGINE_NDC_XY_TO_UV(xy) ((xy) * 0.5 + 0.5)
#define ENGINE_UV_TO_NDC_XY(uv) ((uv) * 2.0 - 1.0)
#else
#define ENGINE_DEPTH_TO_NDC(d) (d)
#define ENGINE_CLIP_Z_TO_DEPTH(z) (z)
// y-down APIs store a direct render's ndc.y = +1 at texture row v = 0,
// so ndc<->uv conversions flip v (fullscreen.vs.sc explains the parity
// rule). NDC_XY_TO_UV addresses the shadow maps; UV_TO_NDC_XY undoes
// the fullscreen stage's already-flipped v_texcoord0 before position
// reconstruction — without it worldPos mirrors about the view center
// and the shadow term zeroes whole bands (ambient-only scene).
#define ENGINE_NDC_XY_TO_UV(xy) (vec2(0.5, -0.5) * (xy) + 0.5)
#define ENGINE_UV_TO_NDC_XY(uv) (vec2(2.0, -2.0) * (uv) + vec2(-1.0, 1.0))
#endif


#define TILE_MAX_POINT_LIGHTS 32
#define TILE_MAX_SPOT_LIGHTS 16
// Texels per tile in the 2-D tile table; mirrors kTileDataWidth
// (1 + point cap + 1 + spot cap) in light_culling.h.
#define TILE_DATA_WIDTH (1 + TILE_MAX_POINT_LIGHTS + 1 + TILE_MAX_SPOT_LIGHTS)
#define LIGHT_DATA_SPOT_ROW 128
// Column of a light row's culling mask, low half; the high half follows.
// Mirrors kLightDataLayersColumn.
#define LIGHT_DATA_LAYERS_COLUMN 13
// First tile row of the light table; mirrors kLightTableTileRow (the
// per-light rows, 128 point + 64 spot, come first).
#define LIGHT_TABLE_TILE_ROW 192

SAMPLER2D(uGBufferAlbedo, 0);
SAMPLER2D(uGBufferNormal, 1);
SAMPLER2D(uGBufferEmissive, 2);
SAMPLER2D(uGBufferDepth, 3);
SAMPLER2D(uLightTable, 4);
SAMPLER2D(uSsaoTexture, 5);
// Unit map: the cascade and spot sets are one atlas each (one
// register each), and the light table holds both lookups in one, so the
// map, the render layers at 6 included, fits DXBC's 16-sampler cap and
// WebGL2's 16-unit floor.
SAMPLER2D(uGBufferLayers, 6);
SAMPLER2D(uShadowAtlas, 7);
SAMPLER2D(uSpotShadowAtlas, 8);
SAMPLERCUBE(uPointShadowMap0, 9);
SAMPLERCUBE(uPointShadowMap1, 10);
SAMPLERCUBE(uPointShadowMap2, 11);
SAMPLERCUBE(uPointShadowMap3, 12);
SAMPLERCUBE(uIrradianceMap, 13);
SAMPLERCUBE(uPrefilteredMap, 14);
SAMPLER2D(uBrdfLut, 15);

uniform vec4 uSsaoEnabled;        // .x
uniform vec4 uSsaoDirect;         // .x share of the occlusion direct light takes
uniform vec4 uIblEnabled;         // .x
uniform vec4 uPrefilteredMips;    // .x
uniform vec4 uProbeBoxMin;        // xyz box min, w 1 when box-projected
uniform vec4 uProbeBoxMax;        // xyz box max, w intensity
uniform vec4 uProbeCenter;        // xyz capture position
uniform mat4 uInvProjection;
uniform mat4 uInvView;
// The directional lights, as many as the forward program holds, so a
// surface lit deferred and one lit forward see the same suns. The colour
// carries the intensity premultiplied; only the first casts the cascades.
#define MAX_DIR_LIGHTS 4
uniform vec4 uDirLightCount;                    // .x
uniform vec4 uDirLightDirection[MAX_DIR_LIGHTS]; // .xyz, w mask low half
uniform vec4 uDirLightColor[MAX_DIR_LIGHTS];     // .rgb, w mask high half
uniform vec4 uCameraPos;          // .xyz
uniform vec4 uCameraForwardOrtho; // xyz forward, w 1 when orthographic
uniform vec4 uTileCountX;         // .x
uniform vec4 uTileTableRowTiles;  // .x tiles per row of the tile table
uniform vec4 uScreenSize;         // .xy (tile row flip on y-down APIs)
uniform vec4 uPointLightCount;    // .x
uniform vec4 uSpotLightCount;     // .x

uniform vec4 uFogMode;            // .x
uniform vec4 uFogStart;           // .x
uniform vec4 uFogEnd;             // .x
uniform vec4 uFogDensity;         // .x
uniform vec4 uFogColor;           // .xyz
uniform vec4 uHeightFogEnabled;   // .x
uniform vec4 uHeightFogBaseHeight;
uniform vec4 uHeightFogDensity;
uniform vec4 uHeightFogFalloff;
uniform vec4 uHeightFogStepCount;

#define MAX_SPOT_SHADOW_LIGHTS 4
#define MAX_POINT_SHADOW_LIGHTS 4

// One tap from a shadow atlas at explicit LOD 0 (single-mip maps; fxc
// also rejects gradient samples in the dynamic light loops). Map _tile
// is tile (_tile % 2, _tile / 2) of a 2x2 atlas counted from the top-left
// of the render target, mirroring shadow_atlas_tile; the GL family's
// render-target v runs bottom-up, so its row index flips. The tap is
// clamped half a tile texel inside its tile, the way a separate map's
// clamp-to-edge would stop it, so a border PCF tap never reads the
// neighbouring map.
#if BGFX_SHADER_LANGUAGE_GLSL
#define ENGINE_ATLAS_ROW(_row) (1.0 - (_row))
#else
#define ENGINE_ATLAS_ROW(_row) (_row)
#endif
vec2 engine_shadow_atlas_uv(vec2 uv, float tile, float tileTexel) {
    vec2 local = clamp(uv, vec2_splat(0.5 * tileTexel),
                       vec2_splat(1.0 - 0.5 * tileTexel));
    float row = floor(tile * 0.5);
    float column = tile - 2.0 * row;
    return (local + vec2(column, ENGINE_ATLAS_ROW(row))) * 0.5;
}
#define ENGINE_SHADOW_ATLAS_TAP(_s, _uv, _tile, _tileTexel) \
    texture2DLod(_s, engine_shadow_atlas_uv(_uv, _tile, _tileTexel), 0.0).r
uniform vec4 uShadowEnabled;          // .x
uniform mat4 uShadowMatrix[4];
uniform vec4 uCascadeSplits;          // split distance per cascade
uniform vec4 uSpotShadowEnabled;      // .x
uniform mat4 uSpotShadowMatrix[MAX_SPOT_SHADOW_LIGHTS];
uniform vec4 uSpotShadowLightIdxVec;  // light index per slot
uniform vec4 uPointShadowEnabled;     // .x
uniform vec4 uPointShadowPosFar[MAX_POINT_SHADOW_LIGHTS]; // xyz pos, w far
uniform vec4 uPointShadowLightIdxVec; // light index per slot

float light_data(int x, int row) {
    return texelFetch(uLightTable, ivec2(x, row), 0).r;
}

vec3 light_data3(int x, int row) {
    return vec3(light_data(x, row), light_data(x + 1, row),
                light_data(x + 2, row));
}

// The culling mask of the light in `row`.
uint light_layers(int row) {
    return render_layers_from_halves(
        vec2(light_data(LIGHT_DATA_LAYERS_COLUMN, row),
             light_data(LIGHT_DATA_LAYERS_COLUMN + 1, row)));
}

float distribution_ggx(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;
    float denom = NdotH2 * (a2 - 1.0) + 1.0;
    denom = max(denom, 0.0001);
    return a2 / (3.14159265359 * denom * denom);
}

float geometry_schlick_ggx(float NdotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / (NdotV * (1.0 - k) + k);
}

float geometry_smith(vec3 N, vec3 V, vec3 L, float roughness) {
    float NdotV = max(dot(N, V), 0.0);
    float NdotL = max(dot(N, L), 0.0);
    return geometry_schlick_ggx(NdotV, roughness) *
           geometry_schlick_ggx(NdotL, roughness);
}

vec3 fresnel_schlick(float cosTheta, vec3 F0) {
    return F0 + (vec3_splat(1.0) - F0) *
                    pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 fresnel_schlick_roughness(float cosTheta, vec3 F0, float roughness) {
    return F0 + (max(vec3_splat(1.0 - roughness), F0) - F0) *
                pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

// Where a reflection leaves the lighting probe's box, seen from the
// point the probe was captured at (box projection): nearby walls then
// reflect where they are rather than at infinity. Unprojected for the sky,
// and for a point outside the box, where the box's walls do not surround it.
vec3 probe_reflection_dir(vec3 worldPos, vec3 R) {
    vec3 boxMin = uProbeBoxMin.xyz;
    vec3 boxMax = uProbeBoxMax.xyz;
    bool inside = worldPos.x >= boxMin.x && worldPos.y >= boxMin.y &&
                  worldPos.z >= boxMin.z && worldPos.x <= boxMax.x &&
                  worldPos.y <= boxMax.y && worldPos.z <= boxMax.z;
    if (uProbeBoxMin.w == 0.0 || !inside) {
        return R;
    }
    // A zero component keeps a direction, so no plane distance divides
    // by zero.
    vec3 safeR = (step(vec3_splat(0.0), R) * 2.0 - 1.0) *
                 max(abs(R), vec3_splat(1.0e-5));
    vec3 toMax = (boxMax - worldPos) / safeR;
    vec3 toMin = (boxMin - worldPos) / safeR;
    vec3 exits = max(toMax, toMin);
    float exitDistance = min(min(exits.x, exits.y), exits.z);
    return (worldPos + R * exitDistance) - uProbeCenter.xyz;
}

// Split-sum image-based ambient, the forward pbr program's term: the
// irradiance map lights the diffuse lobe and the prefiltered map, weighted
// by the BRDF table, the specular one, both scaled by the environment's
// intensity.
vec3 ibl_ambient(vec3 worldPos, vec3 N, vec3 V, vec3 albedo, float metallic,
                 float roughness) {
    vec3 F0 = mix(vec3_splat(0.04), albedo, metallic);
    float NdotV = max(dot(N, V), 0.0);
    vec3 F = fresnel_schlick_roughness(NdotV, F0, roughness);
    vec3 kD = (vec3_splat(1.0) - F) * (1.0 - metallic);
    vec3 diffuse = textureCubeLod(uIrradianceMap, N, 0.0).rgb * albedo;
    vec3 R = probe_reflection_dir(worldPos, reflect(-V, N));
    vec3 prefiltered =
        textureCubeLod(uPrefilteredMap, R,
                       roughness * max(uPrefilteredMips.x - 1.0, 0.0)).rgb;
    vec2 brdf = texture2DLod(uBrdfLut, vec2(NdotV, roughness), 0.0).rg;
    return (kD * diffuse + prefiltered * (F * brdf.x + brdf.y)) *
           uProbeBoxMax.w;
}

vec3 cook_torrance(vec3 N, vec3 V, vec3 L, vec3 albedo, float metallic,
                   float roughness, vec3 lightColor, float lightIntensity) {
    vec3 H = normalize(V + L);
    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 0.0) {
        return vec3_splat(0.0);
    }
    vec3 F0 = mix(vec3_splat(0.04), albedo, metallic);
    float D = distribution_ggx(N, H, roughness);
    float G = geometry_smith(N, V, L, roughness);
    vec3 F = fresnel_schlick(max(dot(H, V), 0.0), F0);
    vec3 numerator = D * G * F;
    float denominator = 4.0 * max(dot(N, V), 0.0) * NdotL + 0.0001;
    vec3 specular = numerator / denominator;
    vec3 kD = (vec3_splat(1.0) - F) * (1.0 - metallic);
    return (kD * albedo / 3.14159265359 + specular) * lightColor *
           lightIntensity * NdotL;
}

vec3 reconstruct_world_pos(vec2 texCoord, float depth) {
    float z = ENGINE_DEPTH_TO_NDC(depth);
    vec4 clipPos = vec4(ENGINE_UV_TO_NDC_XY(texCoord), z, 1.0);
    vec4 viewPos = mul(uInvProjection, clipPos);
    viewPos /= viewPos.w;
    vec4 worldPos = mul(uInvView, viewPos);
    return worldPos.xyz;
}

float compute_distance_fog_factor(float distanceToCamera) {
    int mode = int(uFogMode.x);
    if (mode == 1) {
        float range = max(uFogEnd.x - uFogStart.x, 0.001);
        return clamp((distanceToCamera - uFogStart.x) / range, 0.0, 1.0);
    }
    if (mode == 2) {
        float densityDistance = max(uFogDensity.x, 0.0) * distanceToCamera;
        return clamp(1.0 - exp(-densityDistance), 0.0, 1.0);
    }
    if (mode == 3) {
        float densityDistance = max(uFogDensity.x, 0.0) * distanceToCamera;
        return clamp(1.0 - exp(-(densityDistance * densityDistance)), 0.0,
                     1.0);
    }
    return 0.0;
}

float compute_height_fog_density(vec3 worldPos) {
    float heightAboveBase = max(worldPos.y - uHeightFogBaseHeight.x, 0.0);
    float falloff = max(uHeightFogFalloff.x, 0.001);
    return max(uHeightFogDensity.x, 0.0) * exp(-heightAboveBase * falloff);
}

float compute_height_fog_factor(vec3 cameraPos, vec3 worldPos) {
    if ((uHeightFogEnabled.x == 0.0) || (uHeightFogDensity.x <= 0.0)) {
        return 0.0;
    }
    vec3 ray = worldPos - cameraPos;
    float rayLength = length(ray);
    if (rayLength <= 0.001) {
        return 0.0;
    }
    int stepCount = clamp(int(uHeightFogStepCount.x), 1, 64);
    vec3 stepVector = ray / float(stepCount);
    float stepLength = rayLength / float(stepCount);
    float opticalDepth = 0.0;
    for (int i = 0; i < 64; ++i) {
        if (i >= stepCount) {
            break;
        }
        vec3 samplePos = cameraPos + stepVector * (float(i) + 0.5);
        opticalDepth += compute_height_fog_density(samplePos) * stepLength;
    }
    return clamp(1.0 - exp(-opticalDepth), 0.0, 1.0);
}

float linearize_depth(float depth) {
    float z = ENGINE_DEPTH_TO_NDC(depth);
    vec4 clipPos = vec4(0.0, 0.0, z, 1.0);
    vec4 viewPos = mul(uInvProjection, clipPos);
    return -viewPos.z / viewPos.w;
}

// 3x3 PCF over one cascade/spot map; the texel steps mirror
// kShadowMapResolution (2048) and kSpotShadowMapResolution (1024) —
// constants here because HLSL-path shaderc lacks textureSize.
#define CASCADE_SHADOW_TEXEL (1.0 / 2048.0)
#define SPOT_SHADOW_TEXEL (1.0 / 1024.0)

// Shadow samples use explicit LOD 0: the maps are single-mip, so the
// texel fetched is identical, and the dx11 profile's fxc rejects
// gradient sampling inside the dynamic light loops that reach these
// helpers (X3511 unroll explosion otherwise).
float sample_shadow_pcf_at(vec2 uv, float compareDepth, int mapIdx) {
    float stored =
        ENGINE_SHADOW_ATLAS_TAP(uShadowAtlas, uv, float(mapIdx),
                                CASCADE_SHADOW_TEXEL);
    return ((compareDepth - 0.002) > stored) ? 0.0 : 1.0;
}

float sample_spot_shadow_at(vec2 uv, float compareDepth, int mapIdx) {
    float stored =
        ENGINE_SHADOW_ATLAS_TAP(uSpotShadowAtlas, uv, float(mapIdx),
                                SPOT_SHADOW_TEXEL);
    return ((compareDepth - 0.002) > stored) ? 0.0 : 1.0;
}

float shadow_pcf(vec3 projCoords, int mapIdx, bool spot) {
    if (projCoords.z > 1.0 || projCoords.x < 0.0 || projCoords.x > 1.0 ||
        projCoords.y < 0.0 || projCoords.y > 1.0) {
        return 1.0;
    }
    float shadow = 0.0;
    float texel = spot ? SPOT_SHADOW_TEXEL : CASCADE_SHADOW_TEXEL;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            vec2 uv = projCoords.xy +
                      vec2(float(x), float(y)) * texel;
            shadow += spot
                          ? sample_spot_shadow_at(uv, projCoords.z, mapIdx)
                          : sample_shadow_pcf_at(uv, projCoords.z, mapIdx);
        }
    }
    return shadow / 9.0;
}

float sample_point_shadow_depth(int shadowIdx, vec3 sampleVector) {
    if (shadowIdx == 0) {
        return textureCubeLod(uPointShadowMap0, sampleVector, 0.0).r;
    }
    if (shadowIdx == 1) {
        return textureCubeLod(uPointShadowMap1, sampleVector, 0.0).r;
    }
    if (shadowIdx == 2) {
        return textureCubeLod(uPointShadowMap2, sampleVector, 0.0).r;
    }
    return textureCubeLod(uPointShadowMap3, sampleVector, 0.0).r;
}

float compute_shadow(vec3 worldPos, float depth) {
    if (uShadowEnabled.x == 0.0) {
        return 1.0;
    }
    float viewDepth = linearize_depth(depth);
    int cascadeIdx = 3;
    for (int i = 0; i < 4; ++i) {
        if (viewDepth < uCascadeSplits[i]) {
            cascadeIdx = i;
            break;
        }
    }
    vec4 shadowCoord = mul(uShadowMatrix[cascadeIdx], vec4(worldPos, 1.0));
    vec3 projCoords = shadowCoord.xyz / shadowCoord.w;
    projCoords.xy = ENGINE_NDC_XY_TO_UV(projCoords.xy);
    projCoords.z = ENGINE_CLIP_Z_TO_DEPTH(projCoords.z);
    float shadow = shadow_pcf(projCoords, cascadeIdx, false);

    float blendRange = uCascadeSplits[cascadeIdx] * 0.1;
    if (cascadeIdx < 3 &&
        viewDepth > uCascadeSplits[cascadeIdx] - blendRange) {
        vec4 nextShadowCoord =
            mul(uShadowMatrix[cascadeIdx + 1], vec4(worldPos, 1.0));
        vec3 nextProjCoords = nextShadowCoord.xyz / nextShadowCoord.w;
        nextProjCoords.xy = ENGINE_NDC_XY_TO_UV(nextProjCoords.xy);
        nextProjCoords.z = ENGINE_CLIP_Z_TO_DEPTH(nextProjCoords.z);
        float nextShadow = shadow_pcf(nextProjCoords, cascadeIdx + 1, false);
        float blendFactor =
            (viewDepth - (uCascadeSplits[cascadeIdx] - blendRange)) /
            blendRange;
        shadow = mix(shadow, nextShadow, clamp(blendFactor, 0.0, 1.0));
    }
    return shadow;
}

float compute_spot_shadow(vec3 worldPos, int lightIdx) {
    if (uSpotShadowEnabled.x == 0.0) {
        return 1.0;
    }
    for (int s = 0; s < MAX_SPOT_SHADOW_LIGHTS; ++s) {
        if (int(round(uSpotShadowLightIdxVec[s])) != lightIdx) {
            continue;
        }
        vec4 shadowCoord = mul(uSpotShadowMatrix[s], vec4(worldPos, 1.0));
        vec3 projCoords = shadowCoord.xyz / shadowCoord.w;
        projCoords.xy = ENGINE_NDC_XY_TO_UV(projCoords.xy);
    projCoords.z = ENGINE_CLIP_Z_TO_DEPTH(projCoords.z);
        return shadow_pcf(projCoords, s, true);
    }
    return 1.0;
}

float compute_point_shadow(vec3 worldPos, int lightIdx) {
    if (uPointShadowEnabled.x == 0.0) {
        return 1.0;
    }
    for (int s = 0; s < MAX_POINT_SHADOW_LIGHTS; ++s) {
        if (int(round(uPointShadowLightIdxVec[s])) != lightIdx) {
            continue;
        }
        vec3 fragToLight = worldPos - uPointShadowPosFar[s].xyz;
        float currentDist = length(fragToLight);
        float normalizedDist = currentDist / uPointShadowPosFar[s].w;
        float shadow = 0.0;
        float diskRadius = 0.02;
        for (int i = 0; i < 20; ++i) {
            vec3 offsets[20];
            offsets[0] = vec3(1, 1, 1);   offsets[1] = vec3(1, -1, 1);
            offsets[2] = vec3(-1, -1, 1); offsets[3] = vec3(-1, 1, 1);
            offsets[4] = vec3(1, 1, -1);  offsets[5] = vec3(1, -1, -1);
            offsets[6] = vec3(-1, -1, -1); offsets[7] = vec3(-1, 1, -1);
            offsets[8] = vec3(1, 1, 0);   offsets[9] = vec3(1, -1, 0);
            offsets[10] = vec3(-1, -1, 0); offsets[11] = vec3(-1, 1, 0);
            offsets[12] = vec3(1, 0, 1);  offsets[13] = vec3(-1, 0, 1);
            offsets[14] = vec3(1, 0, -1); offsets[15] = vec3(-1, 0, -1);
            offsets[16] = vec3(0, 1, 1);  offsets[17] = vec3(0, -1, 1);
            offsets[18] = vec3(0, -1, -1); offsets[19] = vec3(0, 1, -1);
            float closestDepth = sample_point_shadow_depth(
                s, fragToLight + offsets[i] * diskRadius);
            shadow += (normalizedDist - 0.005 > closestDepth) ? 0.0 : 1.0;
        }
        return shadow / 20.0;
    }
    return 1.0;
}

void main() {
    vec4 albedoMetallic = texture2D(uGBufferAlbedo, v_texcoord0);
    vec4 normalRoughness = texture2D(uGBufferNormal, v_texcoord0);
    vec4 emissiveAO = texture2D(uGBufferEmissive, v_texcoord0);
    float depth = texture2D(uGBufferDepth, v_texcoord0).r;

    if (depth >= 1.0) {
        gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    vec3 albedo = albedoMetallic.rgb;
    float metallic = albedoMetallic.a;
    vec3 N = gbuffer_decode_normal(normalRoughness.rg);
    // A surface that receives no shadow takes every shadow term as 1.
    float receives =
        gbuffer_has_flag(normalRoughness.b, GBUFFER_FLAG_RECEIVES_SHADOWS)
            ? 1.0
            : 0.0;
    float roughness = normalRoughness.a;
    vec3 emissive = emissiveAO.rgb;
    float ao = emissiveAO.a;

    // The surface's render layers: a light whose culling mask shares no
    // bit with them adds nothing here.
    uint layers =
        render_layers_from_unorm8(texture2D(uGBufferLayers, v_texcoord0));

    vec3 worldPos = reconstruct_world_pos(v_texcoord0, depth);
    vec3 V = mix(normalize(uCameraPos.xyz - worldPos),
                 -uCameraForwardOrtho.xyz, uCameraForwardOrtho.w);

    vec3 Lo = vec3_splat(0.0);

    int dirCount = int(uDirLightCount.x);
    for (int i = 0; i < MAX_DIR_LIGHTS; ++i) {
        if (i >= dirCount) {
            break;
        }
        uint sunMask = render_layers_from_halves(
            vec2(uDirLightDirection[i].w, uDirLightColor[i].w));
        if (!render_layers_share(layers, sunMask)) {
            continue;
        }
        vec3 L_dir = normalize(-uDirLightDirection[i].xyz);
        float shadowFactor = ((i == 0) && (receives != 0.0))
                                 ? compute_shadow(worldPos, depth)
                                 : 1.0;
        Lo += cook_torrance(N, V, L_dir, albedo, metallic, roughness,
                            uDirLightColor[i].xyz, 1.0) * shadowFactor;
    }

    // Clamped to the tile grid: edge fragments past the last whole tile
    // must not read a neighboring row of the 2-D tile table (the clamp
    // also keeps uTileCountX genuinely read — the deferred resolver
    // requires it, and compilers strip unreferenced uniforms).
    int tileX = min(int(gl_FragCoord.x) / 16, int(uTileCountX.x) - 1);
    // The CPU packs tile rows in GL window order (row 0 at the bottom);
    // y-down APIs flip the fragment row before the lookup.
#if BGFX_SHADER_LANGUAGE_GLSL
    int tileY = int(gl_FragCoord.y) / 16;
#else
    int tileY = int(uScreenSize.y - gl_FragCoord.y) / 16;
#endif
    // The tile table is the flat, row-major tile array cut into texture
    // rows of uTileTableRowTiles tiles (TileTextureLayout, CPU side). The
    // row length is not the screen's tile-column count: a table as wide
    // as the screen passes the 16384 texture dimension cap on a drawable
    // wider than about 5232 px. Whole-number division recovers the row,
    // counted from the first tile row under the per-light rows; the max()
    // keeps an unset uniform from dividing by zero.
    int tileFlat = tileY * int(uTileCountX.x) + tileX;
    int tileRowTiles = max(int(uTileTableRowTiles.x), 1);
    int tileIndexRow = tileFlat / tileRowTiles;
    int tileRow = LIGHT_TABLE_TILE_ROW + tileIndexRow;
    int tileBase = (tileFlat - tileIndexRow * tileRowTiles) * TILE_DATA_WIDTH;

    int pointLightCount = int(uPointLightCount.x);
    int tilePointCount =
        int(texelFetch(uLightTable, ivec2(tileBase, tileRow), 0).r);
    for (int i = 0; i < TILE_MAX_POINT_LIGHTS; ++i) {
        if (i >= tilePointCount) {
            break;
        }
        int lightIdx =
            int(texelFetch(uLightTable, ivec2(tileBase + 1 + i, tileRow), 0).r);
        if ((lightIdx < 0) || (lightIdx >= pointLightCount) ||
            !render_layers_share(layers, light_layers(lightIdx))) {
            continue;
        }
        vec3 Lpos = light_data3(0, lightIdx);
        vec3 toLight = Lpos - worldPos;
        float dist = length(toLight);
        float radius = light_data(7, lightIdx);
        if (dist > radius) {
            continue;
        }
        vec3 L = toLight / dist;
        float attenuation =
            clamp(1.0 - (dist * dist) / (radius * radius), 0.0, 1.0);
        attenuation *= attenuation;
        Lo += cook_torrance(N, V, L, albedo, metallic, roughness,
                            light_data3(3, lightIdx),
                            light_data(6, lightIdx) * attenuation) *
              ((receives != 0.0) ? compute_point_shadow(worldPos, lightIdx)
                                 : 1.0);
    }

    int spotLightCount = int(uSpotLightCount.x);
    int spotOffset = TILE_MAX_POINT_LIGHTS + 1;
    int tileSpotCount =
        int(texelFetch(uLightTable, ivec2(tileBase + spotOffset, tileRow), 0).r);
    for (int i = 0; i < 16; ++i) {
        if (i >= tileSpotCount) {
            break;
        }
        int lightIdx = int(
            texelFetch(uLightTable, ivec2(tileBase + spotOffset + 1 + i, tileRow), 0)
                .r);
        if ((lightIdx < 0) || (lightIdx >= spotLightCount)) {
            continue;
        }
        int row = LIGHT_DATA_SPOT_ROW + lightIdx;
        if (!render_layers_share(layers, light_layers(row))) {
            continue;
        }
        vec3 Lpos = light_data3(0, row);
        vec3 toLight = Lpos - worldPos;
        float dist = length(toLight);
        float radius = light_data(10, row);
        if (dist > radius) {
            continue;
        }
        vec3 L = toLight / dist;
        float attenuation =
            clamp(1.0 - (dist * dist) / (radius * radius), 0.0, 1.0);
        attenuation *= attenuation;
        vec3 spotDir = normalize(light_data3(3, row));
        float theta = dot(L, -spotDir);
        float innerCone = light_data(11, row);
        float outerCone = light_data(12, row);
        float epsilon = innerCone - outerCone;
        float spotFactor =
            clamp((theta - outerCone) / max(epsilon, 0.0001), 0.0, 1.0);
        Lo += cook_torrance(N, V, L, albedo, metallic, roughness,
                            light_data3(6, row),
                            light_data(9, row) * attenuation * spotFactor) *
              ((receives != 0.0) ? compute_spot_shadow(worldPos, lightIdx)
                                 : 1.0);
    }

    float ssaoFactor =
        (uSsaoEnabled.x != 0.0) ? texture2D(uSsaoTexture, v_texcoord0).r
                                : 1.0;
    vec3 ambient = (uIblEnabled.x != 0.0)
                       ? ibl_ambient(worldPos, N, V, albedo, metallic, roughness)
                       : (vec3_splat(0.03) * albedo);
    ambient *= ao * ssaoFactor;
    // Occlusion is a fact about light from all around, so it scales the
    // ambient term in full. Direct light takes a share of it: ambient light
    // is a small part of what a sunlit surface shows, and with none of the
    // rest darkened an object standing in the sun shows no contact with the
    // ground on the side its shadow falls away from.
    Lo *= mix(1.0, ssaoFactor, uSsaoDirect.x);
    vec3 color = ambient + Lo + emissive;
    float distanceFog =
        compute_distance_fog_factor(length(uCameraPos.xyz - worldPos));
    float heightFog = compute_height_fog_factor(uCameraPos.xyz, worldPos);
    float fogFactor =
        clamp(1.0 - ((1.0 - distanceFog) * (1.0 - heightFog)), 0.0, 1.0);
    gl_FragColor = vec4(mix(color, uFogColor.xyz, fogFactor), 1.0);
}
