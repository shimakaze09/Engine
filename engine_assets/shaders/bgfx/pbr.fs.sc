$input v_worldpos, v_normal, v_texcoord0, v_texcoord1, v_color0

// PBR forward fragment stage: Cook-Torrance direct lighting over the
// flat light-array vocabulary, the
// five material texture slots (baked stages 0-4 matching the flush's
// unit assignment), alpha modes, and distance/height fog. The PBR_FULL
// variant adds cascade/spot/point shadow sampling and split-sum IBL on
// the shared unit map, which tops out at register 15, so any 16-unit
// device (incl.
// WebGL2's floor) selects it. Scalar and integer GL uniforms become
// vec4 read through .x.

#include <bgfx_shader.sh>
#include "material_uv.sh"

#define MAX_DIR_LIGHTS 4
#define MAX_POINT_LIGHTS 8
#define MAX_SPOT_LIGHTS 8

// The material's samplers hold units 0 to 4. Units 5 and 6 are an
// authored surface's own textures (renderer kAuthoredSurfaceTextureUnits).
SAMPLER2D(u_albedoMap, 0);
SAMPLER2D(u_metallicRoughnessMap, 1);
SAMPLER2D(u_emissiveMap, 2);
SAMPLER2D(u_occlusionMap, 3);
SAMPLER2D(u_opacityMap, 4);

uniform vec4 u_albedo;             // .xyz
uniform vec4 u_emissive;           // .xyz
uniform vec4 u_roughness;          // .x
uniform vec4 u_metallic;           // .x
uniform vec4 u_opacity;            // .x
uniform vec4 u_cameraPos;          // .xyz
uniform vec4 u_cameraForwardOrtho; // xyz forward, w 1 when orthographic
uniform vec4 u_hasAlbedoTexture;   // .x
uniform vec4 u_hasMetallicRoughnessTexture;
uniform vec4 u_hasEmissiveTexture;
uniform vec4 u_hasOcclusionTexture;
uniform vec4 u_hasOpacityTexture;
uniform vec4 u_alphaMode;          // .x: 0 opaque, 1 mask, 2 blend
uniform vec4 u_alphaCutoff;        // .x
uniform vec4 u_uvTiling;           // .xy
uniform vec4 u_uvOffset;           // .xy
uniform vec4 u_textureUvSets;      // .x: the slots on the second UV set

uniform vec4 uFogMode;             // .x
uniform vec4 uFogStart;            // .x
uniform vec4 uFogEnd;              // .x
uniform vec4 uFogDensity;          // .x
uniform vec4 uFogColor;            // .xyz
uniform vec4 uHeightFogEnabled;    // .x
uniform vec4 uHeightFogBaseHeight; // .x
uniform vec4 uHeightFogDensity;    // .x
uniform vec4 uHeightFogFalloff;    // .x
uniform vec4 uHeightFogStepCount;  // .x

uniform vec4 u_dirLightCount;      // .x
// xyz direction, w 1 when the light's culling mask reaches the draw's
// render layers, else 0 (the CPU tests the masks per draw).
uniform vec4 u_dirLightDirection[MAX_DIR_LIGHTS];
uniform vec4 u_dirLightColorIntensity[MAX_DIR_LIGHTS];
uniform vec4 u_pointLightCount;    // .x
uniform vec4 u_pointLightPosRadius[MAX_POINT_LIGHTS];
uniform vec4 u_pointLightColorIntensity[MAX_POINT_LIGHTS];
uniform vec4 u_spotLightCount;     // .x
uniform vec4 u_spotLightPosRadius[MAX_SPOT_LIGHTS];
uniform vec4 u_spotLightDirInner[MAX_SPOT_LIGHTS];
uniform vec4 u_spotLightColorIntensity[MAX_SPOT_LIGHTS];
uniform vec4 u_spotLightParams[MAX_SPOT_LIGHTS];

#if PBR_FULL
// Units 7 to 12 are the shadow maps'. The whole map tops out at register
// 15 and fits DXBC's 16-sampler cap and WebGL2's 16-unit floor.
#include "shadow_lookup.sh"

SAMPLERCUBE(uIrradianceMap, 13);
SAMPLERCUBE(uPrefilteredMap, 14);
SAMPLER2D(uBrdfLut, 15);

uniform mat4 u_viewMatrix; // cascade selection needs the view depth
uniform vec4 u_receiveShadows;        // .x: 0 when no shadow falls on the draw
uniform vec4 uIblEnabled;             // .x
uniform vec4 uPrefilteredMips;        // .x
uniform vec4 uProbeBoxMin;             // xyz box min, w 1 when box-projected
uniform vec4 uProbeBoxMax;             // xyz box max, w intensity
uniform vec4 uProbeCenter;             // xyz capture position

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

// Split-sum IBL ambient: irradiance-lit diffuse plus prefiltered
// specular weighted by the BRDF integration LUT, both scaled by the
// environment's intensity.
vec3 ibl_ambient(vec3 worldPos, vec3 N, vec3 V, vec3 albedo, float metallic,
                 float roughness) {
    vec3 F0 = mix(vec3_splat(0.04), albedo, metallic);
    float NdotV = max(dot(N, V), 0.0);
    vec3 F = fresnel_schlick_roughness(NdotV, F0, roughness);
    vec3 kD = (vec3_splat(1.0) - F) * (1.0 - metallic);
    vec3 diffuse = textureCube(uIrradianceMap, N).rgb * albedo;
    vec3 R = probe_reflection_dir(worldPos, reflect(-V, N));
    vec3 prefiltered =
        textureCubeLod(uPrefilteredMap, R,
                       roughness * max(uPrefilteredMips.x - 1.0, 0.0)).rgb;
    vec2 brdf = texture2D(uBrdfLut, vec2(NdotV, roughness)).rg;
    return (kD * diffuse + prefiltered * (F * brdf.x + brdf.y)) *
           uProbeBoxMax.w;
}
#endif // PBR_FULL

float distribution_ggx(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;
    float denom = NdotH2 * (a2 - 1.0) + 1.0;
    denom = 3.14159265359 * denom * denom;
    return a2 / max(denom, 0.0001);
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

vec3 cook_torrance(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo,
                   float metallic, float roughness, vec3 F0) {
    vec3 H = normalize(V + L);
    float D = distribution_ggx(N, H, roughness);
    float G = geometry_smith(N, V, L, roughness);
    vec3 F = fresnel_schlick(max(dot(H, V), 0.0), F0);
    vec3 numerator = D * G * F;
    float denominator = 4.0 * max(dot(N, V), 0.0) * max(dot(N, L), 0.0);
    vec3 specular = numerator / max(denominator, 0.001);
    vec3 kD = (vec3_splat(1.0) - F) * (1.0 - metallic);
    float NdotL = max(dot(N, L), 0.0);
    return (kD * albedo / 3.14159265359 + specular) * radiance * NdotL;
}

// The surface: how this program's surface answers a light, and what it
// shows where no light reaches it. Each shading program is a surface
// fragment wrapped by this pass (surface.sh holds the contract); the
// light loops, the shadow multiply, the image-based ambient, the fog and
// the alpha modes below are the pass's, written once for every surface.
// An authored surface (a .surface asset) is cooked with
// ENGINE_SHADING_AUTHORED and its fragment as authored_surface.sh on the
// include path, after surface.sh's parameter declarations and the units
// the cook gave its textures (authored_surface_units.sh): 5 and 6, which
// no sampler of this pass holds.
#if ENGINE_SHADING_TOON
#include "surface_toon.sh"
#elif ENGINE_SHADING_UNLIT
#include "surface_unlit.sh"
#elif ENGINE_SHADING_AUTHORED
#include "surface.sh"
#include "authored_surface_units.sh"
#include "authored_surface.sh"
#else
#include "surface_pbr.sh"
#endif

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

void main() {
    vec2 uv0 = v_texcoord0 * u_uvTiling.xy + u_uvOffset.xy;
    vec2 uv1 = v_texcoord1 * u_uvTiling.xy + u_uvOffset.xy;
    float uvSets = u_textureUvSets.x;
    vec3 N = normalize(v_normal);
#if PBR_FULL
    vec3 face = shadow_face(v_worldpos, N); // ahead of the mask's discard
#endif
    vec3 V = mix(normalize(u_cameraPos.xyz - v_worldpos),
                 -u_cameraForwardOrtho.xyz, u_cameraForwardOrtho.w);

    // glTF's COLOR_0 multiplies the base colour, alpha included.
    vec3 albedo = u_albedo.xyz * v_color0.rgb;
    if (u_hasAlbedoTexture.x != 0.0) {
        albedo *= texture2D(u_albedoMap,
                             material_slot_uv(uvSets, 1.0, uv0, uv1)).rgb;
    }

    float roughnessFactor = u_roughness.x;
    float metallicFactor = u_metallic.x;
    if (u_hasMetallicRoughnessTexture.x != 0.0) {
        vec3 mr = texture2D(u_metallicRoughnessMap,
                            material_slot_uv(uvSets, 2.0, uv0, uv1)).rgb;
        roughnessFactor *= mr.g;
        metallicFactor *= mr.b;
    }
    float roughness = clamp(roughnessFactor, 0.04, 1.0);
    float metallic = clamp(metallicFactor, 0.0, 1.0);

    float ao = 1.0;
    if (u_hasOcclusionTexture.x != 0.0) {
        ao = texture2D(u_occlusionMap,
                       material_slot_uv(uvSets, 8.0, uv0, uv1)).r;
    }

    vec3 emissive = u_emissive.xyz;
    if (u_hasEmissiveTexture.x != 0.0) {
        emissive *= texture2D(u_emissiveMap,
                               material_slot_uv(uvSets, 4.0, uv0, uv1)).rgb;
    }

    float maskAlpha = v_color0.a;
    if (u_hasOpacityTexture.x != 0.0) {
        maskAlpha *= texture2D(u_opacityMap,
                                material_slot_uv(uvSets, 16.0, uv0, uv1)).r;
    }
    if ((int(u_alphaMode.x) == 1) && (maskAlpha < u_alphaCutoff.x)) {
        discard;
    }
    float opacity = clamp(u_opacity.x, 0.0, 1.0);
    // Blend fades with the opacity texture, as glTF's BLEND does with
    // base-colour alpha; Mask only cuts out, above.
    if (int(u_alphaMode.x) == 2) {
        opacity *= maskAlpha;
    }

#if SURFACE_UNLIT
    // An unlit surface answers no light: no loops, no ambient, no
    // image-based term, and no fog either, since fog is the scene acting
    // on a surface and this surface does not answer the scene. Alpha
    // modes still apply, because those are the material's own.
    //
    // What leaves here is the authored value as scene radiance, not as a
    // display colour: the post stack's exposure and tonemap still act on
    // it, as they act on every pixel, so an authored 1.0 lands wherever
    // the output transform puts it and not at white. A surface that must
    // show one exact colour on screen — a UI plane, a mask — goes on one
    // of its camera's overlay layers, which the overlay pass
    // (overlay.fs.sc) draws over the finished image instead.
    gl_FragColor = vec4(albedo + emissive, opacity);
#else
    vec3 F0 = mix(vec3_splat(0.04), albedo, metallic);
    vec3 Lo = vec3_splat(0.0);
#if PBR_FULL
    bool receives = u_receiveShadows.x != 0.0;
    float viewDepth = -(mul(u_viewMatrix, vec4(v_worldpos, 1.0))).z;
#endif

    int dirCount = int(u_dirLightCount.x);
    for (int i = 0; i < MAX_DIR_LIGHTS; ++i) {
        if (i >= dirCount) {
            break;
        }
        if (u_dirLightDirection[i].w == 0.0) {
            continue;
        }
        vec3 L = normalize(-u_dirLightDirection[i].xyz);
        vec3 radiance = u_dirLightColorIntensity[i].rgb *
                        u_dirLightColorIntensity[i].w;
        float shadow = 1.0;
#if PBR_FULL
        // Only the primary directional light casts cascades, matching
        // the GL pbr.frag contract.
        if ((i == 0) && receives) {
            shadow = compute_directional_shadow(v_worldpos, N, face, L,
                                                viewDepth);
        }
#endif
        Lo += surface_light(N, V, L, radiance, albedo, metallic,
                            roughness, F0) * shadow;
    }

    int pointCount = int(u_pointLightCount.x);
    for (int i = 0; i < MAX_POINT_LIGHTS; ++i) {
        if (i >= pointCount) {
            break;
        }
        vec3 lightVec = u_pointLightPosRadius[i].xyz - v_worldpos;
        float dist = length(lightVec);
        float radius = max(u_pointLightPosRadius[i].w, 0.001);
        if (dist > radius) {
            continue;
        }
        vec3 L = lightVec / max(dist, 0.0001);
        float atten =
            clamp(1.0 - (dist * dist) / (radius * radius), 0.0, 1.0);
        atten *= atten;
        vec3 radiance = u_pointLightColorIntensity[i].rgb *
                        u_pointLightColorIntensity[i].w * atten;
        float shadow = 1.0;
#if PBR_FULL
        shadow = receives
                     ? compute_point_shadow(v_worldpos, N, face, L, i)
                     : 1.0;
#endif
        Lo += surface_light(N, V, L, radiance, albedo, metallic,
                            roughness, F0) * shadow;
    }

    int spotCount = int(u_spotLightCount.x);
    for (int i = 0; i < MAX_SPOT_LIGHTS; ++i) {
        if (i >= spotCount) {
            break;
        }
        vec3 lightVec = u_spotLightPosRadius[i].xyz - v_worldpos;
        float dist = length(lightVec);
        float radius = max(u_spotLightPosRadius[i].w, 0.001);
        if (dist > radius) {
            continue;
        }
        vec3 L = lightVec / max(dist, 0.0001);
        float atten =
            clamp(1.0 - (dist * dist) / (radius * radius), 0.0, 1.0);
        atten *= atten;
        vec3 spotDir = normalize(u_spotLightDirInner[i].xyz);
        float theta = dot(L, -spotDir);
        float innerCone = u_spotLightDirInner[i].w;
        float outerCone = u_spotLightParams[i].x;
        float epsilon = innerCone - outerCone;
        float spotFactor =
            clamp((theta - outerCone) / max(epsilon, 0.0001), 0.0, 1.0);
        vec3 radiance = u_spotLightColorIntensity[i].rgb *
                        u_spotLightColorIntensity[i].w * atten * spotFactor;
        float shadow = 1.0;
#if PBR_FULL
        shadow = receives
                     ? compute_spot_shadow(v_worldpos, N, face, L, spotDir, i)
                     : 1.0;
#endif
        Lo += surface_light(N, V, L, radiance, albedo, metallic,
                            roughness, F0) * shadow;
    }

    // Outside the light loops, so it is the surface's own and not a
    // per-light floor, and outside the shadow multiply, so a shadow map
    // cannot draw its boundary across it.
    vec3 ambient = surface_ambient(N, V, albedo, metallic, roughness, ao);
#if PBR_FULL && SURFACE_IMAGE_BASED_AMBIENT
    // Image-based ambient is a physically-based term, taken only by a
    // surface that asks for it: it would wash a banded response back into
    // a gradient.
    if (uIblEnabled.x != 0.0) {
        ambient = ibl_ambient(v_worldpos, N, V, albedo, metallic, roughness) * ao;
    }
#endif
    vec3 color = ambient + Lo + emissive;
    float distanceFog =
        compute_distance_fog_factor(length(u_cameraPos.xyz - v_worldpos));
    float heightFog = compute_height_fog_factor(u_cameraPos.xyz, v_worldpos);
    float fogFactor =
        clamp(1.0 - ((1.0 - distanceFog) * (1.0 - heightFog)), 0.0, 1.0);
    gl_FragColor = vec4(mix(color, uFogColor.xyz, fogFactor), opacity);
#endif
}
